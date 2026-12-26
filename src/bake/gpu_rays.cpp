#include "bake/gpu_rays.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "render/engine_thread.h"
#include "render/image_pass.h"
#include "render/ray_query.h"
#include "render/vulkan_qualification.h"
#include "vulkan_command_list.h"

namespace uzp::bake {

namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr char kBakeRaysHlsl[] = {
#embed "shaders/bake_rays.hlsl"
};
#pragma clang diagnostic pop

constexpr std::uint32_t kGroup = 64;  // the kernels' thread group
constexpr std::uint32_t kMost = 65535 * kGroup;  // one dispatch
constexpr std::uint32_t kMostRays = 1u << 25;    // of one dispatch: Windows resets a card that takes too long

static_assert(sizeof(PrimaryRay) == 32 && sizeof(RayMeeting) == 20 && sizeof(RayPoint) == 48 && sizeof(RaySums) == 24,
              "the records of bake_rays.hlsl");

render::KernelSource Kernel(const char* entry) {
    render::KernelSource source;
    source.name = std::string("bake_rays_") + entry;
    source.hlsl.assign(kBakeRaysHlsl, sizeof(kBakeRaysHlsl));
    source.entryPoint = entry;
    return source;
}

/// The buffers of one dispatch, destroyed with it unless the device failed while it ran.
class Buffers {
public:
    explicit Buffers(render::IDevice& device) : device_(device) {}
    ~Buffers() {
        for (const uz::RHIBufferHandle buffer : all_) device_.DestroyBuffer(buffer);
    }
    Buffers(const Buffers&) = delete;
    Buffers& operator=(const Buffers&) = delete;

    render::Result<uz::RHIBufferHandle> Make(std::uint64_t bytes, std::uint32_t stride, uz::RHIBufferUsage usage,
                                             uz::RHIMemoryType memory, const char* name) {
        uz::RHIBufferDesc desc;
        desc.sizeBytes = std::max<std::uint64_t>(bytes, 4);
        desc.stride = stride;
        desc.usage = usage;
        desc.memory = memory;
        desc.debugName = name;
        render::Result<uz::RHIBufferHandle> buffer = device_.CreateBuffer(desc);
        if (buffer) all_.push_back(*buffer);
        return buffer;
    }

    template <typename Record>
    render::Result<uz::RHIBufferHandle> Input(std::span<const Record> records, const char* name) {
        const render::Result<uz::RHIBufferHandle> buffer =
            Make(records.size_bytes(), sizeof(Record), uz::RHIBufferUsage::StructuredBuffer, uz::RHIMemoryType::Upload, name);
        if (!buffer) return buffer;
        void* mapped = device_.Rhi().MapBuffer(*buffer);
        if (!mapped) {
            return render::Fail(render::ErrorCode::ResourceCreationFailed, device_.GetBackend(),
                                std::string(name) + " is not mappable");
        }
        std::memcpy(mapped, records.data(), records.size_bytes());
        device_.Rhi().UnmapBuffer(*buffer);
        return buffer;
    }

    /// The device may still use them.
    void Abandon() { all_.clear(); }

private:
    render::IDevice& device_;
    std::vector<uz::RHIBufferHandle> all_;
};

/// Runs `entry` over `input`, one `Out` for each; `constants` follow the four every kernel takes.
template <typename Out, typename In>
render::Result<std::vector<Out>> Run(render::EngineContext& context, const render::RayScene& scene, const char* entry,
                                     std::span<const In> input, std::array<std::uint32_t, 12> constants,
                                     std::span<const std::uint32_t> table = {}) {
    render::IDevice& device = context.Device();
    const bool vulkan = device.GetBackend() == render::Backend::Vulkan;
    const render::Result<render::ComputeKernel> kernel =
        context.Kernel(vulkan ? render::image_pass_detail::VulkanEntryPoint(Kernel(entry)) : Kernel(entry));
    if (!kernel) return render::Unexpected(kernel.error());
    Buffers buffers(device);
    const auto in = buffers.Input(input, "bake_rays_in");
    if (!in) return render::Unexpected(in.error());
    std::optional<uz::RHIBufferHandle> ruleBuffer;
    if (!table.empty()) {
        const auto rules = buffers.Input(table, "bake_rays_table");
        if (!rules) return render::Unexpected(rules.error());
        ruleBuffer = *rules;
        constants[1] = device.Rhi().GetBufferSRVIndex(*rules);
    }
    const std::uint64_t bytes = input.size() * sizeof(Out);
    const auto out = buffers.Make(bytes, sizeof(Out),
                                  uz::RHIBufferUsage::UnorderedAccess | uz::RHIBufferUsage::StructuredBuffer | uz::RHIBufferUsage::CopySrc,
                                  uz::RHIMemoryType::Default, "bake_rays_out");
    if (!out) return render::Unexpected(out.error());
    const auto back = buffers.Make(bytes, 0, uz::RHIBufferUsage::CopyDst, uz::RHIMemoryType::Readback, "bake_rays_back");
    if (!back) return render::Unexpected(back.error());

    const auto count = static_cast<std::uint32_t>(input.size());
    std::array<std::uint32_t, 16> root{count, device.Rhi().GetBufferSRVIndex(*in), device.Rhi().GetBufferUAVIndex(*out),
                                       device.Rhi().GetTLASSRVIndex(scene.tlas)};
    std::copy(constants.begin(), constants.end(), root.begin() + 4);
    const render::Result<void> ran = context.SubmitAndWait([&](uz::IRHICommandList& cmd) {
        using State = uz::RHIResourceState;
        const uz::RHIBarrierDesc write{uz::RHITextureHandle::Invalid(), *out, State::Common, State::UnorderedAccess};
        cmd.ResourceBarrier(&write, 1);
        cmd.SetPipeline(kernel->pipeline);
        cmd.SetRootConstants(render::kRootConstantsParam, root.data(), static_cast<std::uint32_t>(root.size()));
        if (vulkan) {
            // The slots of bake_rays.hlsl, from binding 64.
            auto& bound = static_cast<uz::VulkanCommandList&>(cmd);
            const bool meet = std::string_view(entry) == "MeetMain";
            bound.SetComputeStorageBuffer(meet ? 0 : 3, *in);
            bound.SetComputeStorageBuffer(meet ? 1 : 4, *out);
            if (ruleBuffer) bound.SetComputeStorageBuffer(2, *ruleBuffer);
            bound.SetComputeAccelerationStructure(scene.tlas);
        }
        cmd.Dispatch((count + kGroup - 1) / kGroup, 1, 1);
        const uz::RHIBarrierDesc copy{uz::RHITextureHandle::Invalid(), *out, State::UnorderedAccess, State::CopySrc};
        cmd.ResourceBarrier(&copy, 1);
        cmd.CopyBuffer(*out, 0, *back, 0, bytes);
    });
    if (!ran) {
        buffers.Abandon();
        return render::Unexpected(ran.error());
    }
    const void* mapped = device.MapReadback(*back);
    if (!mapped) return render::Fail(render::ErrorCode::RequestFailed, device.GetBackend(), "the rays' results are not readable");
    std::vector<Out> result(input.size());
    std::memcpy(result.data(), mapped, bytes);
    return result;
}

class GpuCaster final : public RayCaster {
public:
    GpuCaster(std::shared_ptr<render::Engine> engine, std::shared_ptr<render::RayScene> scene, std::string device,
              const RayFilter& filter)
        : engine_(std::move(engine)), scene_(std::move(scene)), device_(std::move(device)), meshes_(filter.ignore_back.size()) {
        const auto all = [](const std::vector<std::uint8_t>& flags, std::uint8_t value) {
            return std::all_of(flags.begin(), flags.end(), [&](std::uint8_t flag) { return (flag != 0) == (value != 0); });
        };
        const bool every_mesh = std::all_of(filter.allowed.begin(), filter.allowed.end(), [&](const auto& row) { return all(row, 1); });
        if (every_mesh && all(filter.ignore_back, 0)) return;
        if (every_mesh && all(filter.ignore_back, 1)) {
            mode_ = 1;
            return;
        }
        mode_ = 2;
        for (const std::vector<std::uint8_t>& row : filter.allowed) {
            for (std::size_t m = 0; m < row.size(); ++m) {
                table_.push_back((row[m] ? 1u : 0u) | (filter.ignore_back[m] ? 2u : 0u));
            }
        }
    }

    /// Runs `work` on the engine's thread.
    template <typename Work>
    auto Ask(Work work) {
        return engine_->Submit(std::make_shared<const int>(0),
                               [work = std::move(work)](render::EngineContext& context, const int&) { return work(context); });
    }

    ~GpuCaster() override {
        const std::shared_ptr<render::RayScene> scene = scene_;
        Ask([scene](render::EngineContext& context) -> render::Result<int> {
            render::ReleaseRayScene(context.Device(), *scene);
            return 0;
        }).wait();
    }

    std::vector<RayMeeting> Meet(std::span<const PrimaryRay> rays) override {
        return Cast<RayMeeting>("MeetMain", rays, {mode_, 0, static_cast<std::uint32_t>(meshes_), 0}, table_, 1);
    }

    std::vector<RaySums> Gather(std::span<const RayPoint> points, const RayRules& rules) override {
        const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
        return Cast<RaySums>("GatherMain", points,
                             {rules.samples_per_texel, rules.ao_rays, bits(rules.ao_near), bits(rules.ao_far), rules.probes,
                              bits(rules.probe_radius), rules.thickness_rays, bits(rules.thickness_cone),
                              bits(rules.thickness_near), bits(rules.thickness_far),
                              (rules.ao_cosine ? 1u : 0u) | (rules.thickness_cosine ? 2u : 0u), 0},
                             {}, rules.ao_rays + rules.probes + rules.thickness_rays);
    }

    [[nodiscard]] std::string Device() const override { return device_; }

private:
    template <typename Out, typename In>
    std::vector<Out> Cast(const char* entry, std::span<const In> input, const std::array<std::uint32_t, 12>& constants,
                          std::span<const std::uint32_t> table, std::uint32_t rays_each) {
        const std::uint32_t most = std::min(kMost, std::max(kGroup, kMostRays / std::max(rays_each, 1u)));
        std::vector<Out> all;
        all.reserve(input.size());
        for (std::size_t first = 0; first < input.size(); first += most) {
            const std::span<const In> part = input.subspan(first, std::min<std::size_t>(most, input.size() - first));
            const render::Result<std::vector<Out>> got = Ask([&](render::EngineContext& context) {
                return Run<Out>(context, *scene_, entry, part, constants, table);
            }).get();
            if (!got) throw CasterFailure("the graphics card failed while it cast the rays of a bake: " + got.error().Describe());
            all.insert(all.end(), got->begin(), got->end());
        }
        return all;
    }

    std::shared_ptr<render::Engine> engine_;
    std::shared_ptr<render::RayScene> scene_;
    std::string device_;
    std::size_t meshes_;
    std::uint32_t mode_ = 0;  // `g_a.x` of MeetMain
    std::vector<std::uint32_t> table_;
};

}  // namespace

RayCasterFactory GpuRays(std::function<std::shared_ptr<render::Engine>()> engine) {
    return [make = std::move(engine)](const std::vector<const BakeMesh*>& meshes, const RayFilter& filter) -> std::unique_ptr<RayCaster> {
        const std::shared_ptr<render::Engine> engine = make ? make() : nullptr;
        if (!engine || engine->DeviceError() || engine->Options().device.backend != render::kDefaultBackend) return nullptr;
        if (render::OnProcessor()) return nullptr;  // Embree is the faster way there
        const render::Result<render::CapabilityReport> card = engine->Capabilities();
        if (!card || !card->rayQuery) return nullptr;
        const auto built = engine->Submit(std::make_shared<const int>(0), [&](render::EngineContext& context, const int&) {
            render::RaySceneDesc desc;
            for (std::size_t m = 0; m < meshes.size(); ++m) {
                static_assert(sizeof(Float3) == 12, "positions are packed");
                const BakeMesh& mesh = *meshes[m];
                render::RayGeometry geometry;
                geometry.vertices.resize(mesh.positions.size() * sizeof(Float3));
                std::memcpy(geometry.vertices.data(), mesh.positions.data(), geometry.vertices.size());
                geometry.vertexCount = static_cast<std::uint32_t>(mesh.positions.size());
                geometry.indices = mesh.indices;
                desc.meshes.push_back({{std::move(geometry)}});
                render::RayInstance instance;
                instance.mesh = instance.instanceId = static_cast<std::uint32_t>(m);
                desc.instances.push_back(instance);
            }
            return render::BuildRayScene(context.Device(), desc, context.RequestDeadline());
        }).get();
        if (!built) return nullptr;
        return std::make_unique<GpuCaster>(engine, std::make_shared<render::RayScene>(*built), card->adapter + ", driver " + card->driver, filter);
    };
}

}  // namespace uzp::bake
