#include "evaluator/evaluator.h"

#ifdef _WIN32
#include <windows.h>
#else
#include "platform/linux/posix.h"
#endif

#include <algorithm>
#include <limits>
#include <optional>
#include <string>

#include "evaluator/dag.h"
#include "evaluator/error.h"
#include "evaluator/gpu_store.h"
#include "evaluator/result_cache.h"
#include "uzp_core/types/host_share.h"

namespace uzp::evaluator {

namespace {

const core::TextureSet* FindSet(const core::Project& project, core::Id set) {
    for (const core::TextureSet& candidate : project.texture_sets) {
        if (candidate.id == set) return &candidate;
    }
    return nullptr;
}

render::Result<void> Admit(const core::Project& project, core::Id set, const AdmissionLimits& limits) {
    const core::TextureSet* found = FindSet(project, set);
    if (found == nullptr) {
        return EvalFail(EvalErrorKind::NotFound,
                        "texture set " + std::to_string(set) + " is not in the project");
    }
    return CheckTextureSet(limits, *found);
}

}  // namespace

render::Result<ChannelResult> EvaluateOn(const core::Project& project, const EvaluateRequest& request,
                                         const TemplateLibrary& templates, ITileStore& store,
                                         TileCache& cache) {
    render::Result<void> admitted = Admit(project, request.textureSet, cache.limits());
    if (!admitted) return render::Unexpected(admitted.error());
    render::Result<ChannelDag> dag = BuildDag(project, request.textureSet, request.stack,
                                              request.channel, templates, request.templateId, request.procedurals.get());
    if (!dag) return render::Unexpected(dag.error());
    if (!ProceduralInputsAvailable(*dag, request.procedurals.get()))
        return EvalFail(EvalErrorKind::MissingResource, "procedural snapshot is unavailable");
    // A read-out this tile cache holds (a later call of the process on the same stack) is read
    // there: it was stored when it was computed.
    render::DiskCache* persistent = cache.persistent();
    if (persistent != nullptr && cache.Contains(CacheKey{dag->root.owner, CacheKind::Readout, dag->readoutHash, 0, 0})) {
        persistent = nullptr;
    }
    if (persistent != nullptr) {
        if (std::optional<ChannelResult> stored =
                LoadReadout(*persistent, *dag, request.resources.get(), request.geometry.get(), request.procedurals.get())) {
            return std::move(*stored);
        }
    }
    EvalEnvironment env{store, cache, request.resources.get(), request.geometry.get()};
    env.procedurals = request.procedurals.get();
    render::Result<ChannelResult> result = EvaluateChannel(*dag, env);
    if (persistent != nullptr && result) StoreReadout(*persistent, *dag, *result);
    return result;
}

render::Result<ChannelResult> EvaluateBeforeReadoutOn(const core::Project& project, const EvaluateRequest& request,
                                                      const TemplateLibrary& templates, ITileStore& store,
                                                      TileCache& cache) {
    render::Result<void> admitted = Admit(project, request.textureSet, cache.limits());
    if (!admitted) return render::Unexpected(admitted.error());
    render::Result<ChannelDag> dag = BuildDag(project, request.textureSet, request.stack,
                                              request.channel, templates, request.templateId, request.procedurals.get());
    if (!dag) return render::Unexpected(dag.error());
    if (dag->tileFormat.encoding != render::TexelEncoding::Float32 || dag->tileFormat.alpha) {
        return EvalFail(EvalErrorKind::UnsupportedSource,
                        "the values before the read-out are those of a 32-bit float channel (decision 409)");
    }
    if (!ProceduralInputsAvailable(*dag, request.procedurals.get()))
        return EvalFail(EvalErrorKind::MissingResource, "procedural snapshot is unavailable");
    EvalEnvironment env{store, cache, request.resources.get(), request.geometry.get()};
    env.procedurals = request.procedurals.get();
    ChannelResult result;
    result.channel = dag->channel;
    result.format = dag->format;
    result.tileFormat = dag->tileFormat;
    result.width = dag->grid.width;
    result.height = dag->grid.height;
    const std::array<float, 3> zero{0.0f, 0.0f, 0.0f};
    for (uint32_t ty = 0; ty < dag->grid.TilesY(); ++ty) {
        for (uint32_t tx = 0; tx < dag->grid.TilesX(); ++tx) {
            TileResult tile;
            tile.x0 = tx * kTileSize;
            tile.y0 = ty * kTileSize;
            tile.width = dag->grid.TileWidth(tx);
            tile.height = dag->grid.TileHeight(ty);
            ++result.stats.tiles;
            render::Result<Operand> output = EvaluateFloat32Readout(*dag, env, tx, ty, zero, result.stats);
            if (!output) return render::Unexpected(output.error());
            if (output->kind == Operand::Kind::Constant) {
                // An empty stack: its read-out is the base.
                tile.constant = dag->readoutBase;
                ++result.stats.constantTiles;
            } else {
                render::Result<TileImage> image = store.Read(output->tile);
                cache.Unpin(output->tile);
                if (!image) return render::Unexpected(image.error());
                tile.texels = std::move(image->texels);
            }
            result.tiles.push_back(std::move(tile));
        }
    }
    return result;
}

// ── Evaluator (GPU, engine thread) ───────────────────────────────────────────

struct Evaluator::State {
    State(render::IDevice& device, AdmissionLimits limits) : store(device), cache(limits) {}
    GpuTileStore store;
    TileCache cache;
};

struct Evaluator::StateSlot {
    std::unique_ptr<State> state;
};

Evaluator::Evaluator(render::Engine& engine, std::shared_ptr<const TemplateLibrary> templates,
                     EvaluatorOptions options)
    : m_engine(engine), m_templates(std::move(templates)), m_options(std::move(options)) {}

Evaluator::~Evaluator() { Shutdown(); }

render::Result<AdmissionLimits> Evaluator::Limits() const {
    if (m_options.limits) return *m_options.limits;
    render::Result<render::CapabilityReport> report = m_engine.Capabilities();
    if (!report) return render::Unexpected(report.error());
    return LimitsOf(report->admission);
}

render::Result<void> Evaluator::AdmitTextureSet(const core::Project& project, core::Id set) const {
    render::Result<AdmissionLimits> limits = Limits();
    if (!limits) return render::Unexpected(limits.error());
    return Admit(project, set, *limits);
}

render::Result<Evaluator::State*> Evaluator::StateFor(render::EngineContext& context) {
    if (m_shutdown) return EvalFail(EvalErrorKind::Internal, "the evaluator is shut down");
    std::shared_ptr<StateSlot> slot = m_state.lock();
    if (!slot) {
        render::Result<AdmissionLimits> limits = Limits();
        if (!limits) return render::Unexpected(limits.error());
        slot = std::make_shared<StateSlot>();
        slot->state = std::make_unique<State>(context.Device(), *limits);
        // Register ownership while a valid context exists: a later fatal engine may refuse
        // Shutdown's cleanup request, and must still release the state before its device.
        context.DeferRelease(slot);
        m_state = slot;
    }
    return slot->state.get();
}

std::future<render::Result<ChannelResult>> Evaluator::Evaluate(core::Snapshot snapshot,
                                                               EvaluateRequest request) {
    return m_engine.Submit(
        snapshot.project,
        [this, request = std::move(request)](render::EngineContext& context,
                                             const core::Project& project)
            -> render::Result<ChannelResult> {
            render::Result<State*> state = StateFor(context);
            if (!state) return render::Unexpected(state.error());
            (*state)->store.BeginRequest(context);
            render::Result<ChannelResult> result =
                EvaluateOn(project, request, *m_templates, (*state)->store, (*state)->cache);
            // Nothing stays queued across requests; a failed evaluation leaves nothing pinned.
            render::Result<void> flushed = (*state)->store.Flush();
            (*state)->cache.UnpinAll();
            (*state)->store.EndRequest();
            if (result && !flushed) return render::Unexpected(flushed.error());
            return result;
        });
}

std::future<render::Result<VirtualNormalResult>> Evaluator::EvaluateNormal(core::Snapshot snapshot,
                                                                          VirtualNormalRequest request) {
    const std::int64_t revision = snapshot.revision;
    return m_engine.Submit(
        snapshot.project,
        [this, revision, request = std::move(request)](render::EngineContext& context,
                                                       const core::Project& project)
            -> render::Result<VirtualNormalResult> {
            render::Result<State*> state = StateFor(context);
            if (!state) return render::Unexpected(state.error());
            (*state)->store.BeginRequest(context);
            render::Result<VirtualNormalResult> result = EvaluateVirtualNormalOn(
                project, revision, request, *m_templates, (*state)->store, (*state)->cache);
            render::Result<void> flushed = (*state)->store.Flush();
            (*state)->cache.UnpinAll();
            (*state)->store.EndRequest();
            if (result && !flushed) return render::Unexpected(flushed.error());
            return result;
        });
}

std::future<render::Result<DiagnosticOutput>> Evaluator::Diagnose(core::Snapshot snapshot, DiagnosticSource source,
                                                                  DiagnosticRequest request) {
    const std::int64_t revision = snapshot.revision;
    return m_engine.Submit(
        snapshot.project,
        [this, revision, source, request = std::move(request)](render::EngineContext& context,
                                                               const core::Project& project)
            -> render::Result<DiagnosticOutput> {
            render::Result<State*> state = StateFor(context);
            if (!state) return render::Unexpected(state.error());
            (*state)->store.BeginRequest(context);
            render::Result<DiagnosticOutput> result = EvaluateDiagnosticOn(
                project, revision, source, request, *m_templates, (*state)->store, (*state)->cache);
            render::Result<void> flushed = (*state)->store.Flush();
            (*state)->cache.UnpinAll();
            (*state)->store.EndRequest();
            if (result && !flushed) return render::Unexpected(flushed.error());
            return result;
        });
}

std::future<render::Result<MaterialViews>> Evaluator::EvaluateMaterialViews(core::Snapshot snapshot,
                                                                            core::Id material,
                                                                            DiagnosticRequest request) {
    const std::int64_t revision = snapshot.revision;
    return m_engine.Submit(
        snapshot.project,
        [this, revision, material, request = std::move(request)](render::EngineContext& context,
                                                                 const core::Project& project)
            -> render::Result<MaterialViews> {
            render::Result<State*> state = StateFor(context);
            if (!state) return render::Unexpected(state.error());
            (*state)->store.BeginRequest(context);
            render::Result<MaterialViews> result = MaterialViewsOn(
                project, revision, material, request, *m_templates, (*state)->store, (*state)->cache);
            render::Result<void> flushed = (*state)->store.Flush();
            (*state)->cache.UnpinAll();
            (*state)->store.EndRequest();
            if (result && !flushed) return render::Unexpected(flushed.error());
            return result;
        });
}

std::future<render::Result<CacheStats>> Evaluator::Stats() {
    auto token = std::make_shared<const int>(0);
    return m_engine.Submit(token, [this](render::EngineContext& context, const int&)
                                      -> render::Result<CacheStats> {
        render::Result<State*> state = StateFor(context);
        if (!state) return render::Unexpected(state.error());
        return (*state)->cache.stats();
    });
}

void Evaluator::Shutdown() {
    if (m_shutdown) return;
    m_shutdown = true;
    auto token = std::make_shared<const int>(0);
    std::future<render::Result<void>> done =
        m_engine.Submit(token, [this](render::EngineContext&, const int&) -> render::Result<void> {
            if (const std::shared_ptr<StateSlot> slot = m_state.lock(); slot && slot->state) {
                slot->state->cache.UnpinAll();
                slot->state->cache.Clear(slot->state->store);
                slot->state.reset();
            }
            return {};
        });
    // A fatal or stopped engine may refuse cleanup. Its registered slot then owns the
    // state until safe teardown, or retains it with a device whose queue cannot drain.
    (void)done.get();
}

// ── CpuEvaluator ─────────────────────────────────────────────────────────────

AdmissionLimits HostLimits() {
    constexpr uint64_t kAnyTiles = std::numeric_limits<uint64_t>::max();
    if (const std::optional<uint64_t> given = core::HostMemory()) return {*given / 8, kAnyTiles, true};
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    const uint64_t available = GlobalMemoryStatusEx(&status) ? std::min(status.ullAvailPhys, status.ullAvailPageFile) : 0;
#else
    const uint64_t available = core::posix::AvailableMemory();
#endif
    return {std::max(available / 8, uint64_t{4} << 30), kAnyTiles};
}

CpuEvaluator::CpuEvaluator(std::shared_ptr<const TemplateLibrary> templates, AdmissionLimits limits)
    : m_templates(std::move(templates)), m_limits(limits), m_cache(limits) {
    m_cache.SetPersistent(PersistentResults());
}

render::Result<void> CpuEvaluator::AdmitTextureSet(const core::Project& project, core::Id set) const {
    return Admit(project, set, m_limits);
}

render::Result<ChannelResult> CpuEvaluator::Evaluate(const core::Project& project,
                                                     const EvaluateRequest& request) {
    render::Result<ChannelResult> result = EvaluateOn(project, request, *m_templates, m_store, m_cache);
    m_cache.UnpinAll();
    return result;
}

render::Result<VirtualNormalResult> CpuEvaluator::EvaluateNormal(const core::Project& project,
                                                                 std::int64_t revision,
                                                                 const VirtualNormalRequest& request) {
    render::Result<VirtualNormalResult> result =
        EvaluateVirtualNormalOn(project, revision, request, *m_templates, m_store, m_cache);
    m_cache.UnpinAll();
    return result;
}

render::Result<DiagnosticOutput> CpuEvaluator::Diagnose(const core::Project& project, std::int64_t revision,
                                                        const DiagnosticSource& source,
                                                        const DiagnosticRequest& request) {
    render::Result<DiagnosticOutput> result =
        EvaluateDiagnosticOn(project, revision, source, request, *m_templates, m_store, m_cache);
    m_cache.UnpinAll();
    return result;
}

render::Result<MaterialViews> CpuEvaluator::EvaluateMaterialViews(const core::Project& project, std::int64_t revision,
                                                                  core::Id material,
                                                                  const DiagnosticRequest& request) {
    render::Result<MaterialViews> result =
        MaterialViewsOn(project, revision, material, request, *m_templates, m_store, m_cache);
    m_cache.UnpinAll();
    return result;
}

}  // namespace uzp::evaluator
