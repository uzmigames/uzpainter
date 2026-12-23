#include "preview/look_cli.h"

#include <charconv>
#include <exception>
#include <sstream>
#include <utility>

#include "evaluator/diagnostics.h"
#include "evaluator/evaluator.h"
#include "evaluator/geometry_mask.h"
#include "evaluator/sources.h"
#include "evaluator/templates.h"
#include "mesh/reload.h"
#include "mesh/tangents.h"
#include "preview/preview.h"
#include "procedural/snapshot_source.h"
#include "render/engine_thread.h"
#include "store/project_store.h"
#include "surface/surface.h"
#include "uv/files.h"
#include "uzp_core/types/errors.h"

namespace uzp::preview {

namespace {

constexpr const char* kUsage =
    "usage: UzPainter.exe look <mesh.fbx|glb|obj> --maps <dir> --out <dir> [--views <views.json>] [--only <name,name>]\n"
    "                     [--before <dir of maps>] [--id <id.png|dir>] [--concept <image.png>]\n"
    "                     [--light <standard.json|environment.exr|hdr>] [--preset <name>] [--size <pixels>] [--columns <number>]\n"
    "       UzPainter.exe look <project.uzp> --out <dir> [the same, without --maps]\n";

template <typename T>
T Take(render::Result<T> result, const std::string& what) {
    if (!result) throw std::runtime_error(what + ": " + result.error().Describe());
    return std::move(*result);
}

std::optional<std::uint32_t> Whole(const std::optional<std::string>& text, const char* name) {
    if (!text) return std::nullopt;
    std::uint32_t out = 0;
    const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), out);
    if (error != std::errc{} || end != text->data() + text->size()) throw uv::UsageError{std::string(name) + " must be a whole number"};
    return out;
}

core::json::Object Run(const std::vector<std::string>& args) {
    const uv::Arguments given = uv::ParseArguments(args, 1, {"--maps", "--out", "--views", "--only", "--before", "--id", "--concept", "--light", "--preset",
                                                             "--size", "--columns"});
    const auto text = [&](const char* name) {
        const auto found = given.options.find(name);
        return found == given.options.end() ? std::nullopt : std::optional(found->second);
    };
    const auto file = [&](const char* name) {
        const std::optional<std::string> value = text(name);
        return value ? std::optional(uv::FromUtf8(*value)) : std::nullopt;
    };
    LookOptions options;
    const std::optional<std::filesystem::path> maps = file("--maps"), before = file("--before"), out = file("--out");
    if (!out) throw uv::UsageError{"--out is needed"};
    options.out = *out;
    options.views = file("--views");
    options.light = file("--light");
    options.preset = text("--preset");
    options.id = file("--id");
    options.concept_image = file("--concept");
    options.size = Whole(text("--size"), "--size").value_or(options.size);
    options.columns = Whole(text("--columns"), "--columns").value_or(options.columns);
    std::istringstream names(text("--only").value_or(""));
    for (std::string name; std::getline(names, name, ',');) options.only.push_back(name);
    const bool project = given.input.extension() == ".uzp";
    if (project == maps.has_value()) throw uv::UsageError{project ? "--maps is of a mesh; a project has its own" : "--maps is needed"};

    render::Engine engine{render::EngineOptions{}};
    if (const std::optional<render::Error>& unavailable = engine.DeviceError()) throw std::runtime_error(unavailable->Describe());
    Painted painted = project ? ReadPaintedProject(engine, given.input) : ReadPainted(given.input, *maps);
    std::optional<std::vector<LookMaterial>> earlier;
    if (before) earlier = ReadPaintedMaps(*painted.mesh, *before);
    return Look(engine, std::move(painted), std::move(earlier), options);
}

}  // namespace

Painted ReadPainted(const std::filesystem::path& file, const std::filesystem::path& maps) {
    auto mesh = std::make_shared<mesh::TexturingMesh>(surface::ReadMesh(file));
    if (mesh->flags.corners_without_uv > 0) throw core::ValueError("the mesh has faces without a UV");
    // The scene is in centimetres when the file says its unit.
    if (mesh->units.source_meters_per_unit > 0.0) mesh->units.scale_to_internal = mesh->units.source_meters_per_unit * 100.0;
    mesh::ComputeTangents(*mesh);
    std::vector<LookMaterial> materials = ReadPaintedMaps(*mesh, maps);
    return {std::move(mesh), std::move(materials)};
}

Painted ReadPaintedProject(render::Engine& engine, const std::filesystem::path& path) {
    store::OpenOptions how;
    how.report = false;
    const store::ProjectStore::Opened opened = store::ProjectStore::Open(path, how);
    store::ProjectStore& store = *opened.store;
    const auto project = std::make_shared<const core::Project>(opened.state.project);
    if (!project->mesh) throw core::ValueError("the project has no mesh");
    const std::shared_ptr<const mesh::ImportResult> imported = mesh::SharedMesh(*project, [&](const std::string& sha256) { return store.ReadResource(sha256); });
    Painted out{std::shared_ptr<const mesh::TexturingMesh>(imported, &imported->mesh), {}};

    const core::Snapshot snapshot{opened.state.revision, project};
    evaluator::EvaluateRequest request;
    request.templateId = project->settings.template_id;
    request.procedurals = std::make_shared<procedural::SnapshotSourceProvider>(store, *project);
    request.geometry = std::make_shared<evaluator::MeshGeometryMasks>(out.mesh);
    request.resources = std::make_shared<evaluator::DecodingResourceProvider>([&](std::string_view sha256) -> std::optional<std::string> {
        try {
            return store.ReadResource(sha256);
        } catch (const store::StoreError& error) {
            if (error.code() == store::StoreError::Code::missing_resource) return std::nullopt;
            throw;
        }
    });
    evaluator::Evaluator evaluator(engine, std::make_shared<const evaluator::TemplateLibrary>(
                                               evaluator::TemplateLibrary::Load(evaluator::TemplateLibrary::DefaultDirectory())));
    for (const core::TextureSet& set : project->texture_sets) {
        LookMaterial& material = out.materials.emplace_back();
        if (set.stacks.empty()) continue;
        const core::Stack& stack = set.stacks.front();
        request.textureSet = set.id;
        request.stack = stack.id;
        const auto channel = [&](std::optional<core::ChannelType> type, std::uint32_t components) -> std::optional<MaterialMap> {
            if (!type) return std::nullopt;
            request.channel = *type;
            const std::string what = set.name + " " + std::string(core::ToString(*type));
            return MapOfEvaluated(std::make_shared<const evaluator::ChannelResult>(Take(evaluator.Evaluate(snapshot, request).get(), what)), components);
        };
        material.maps.baseColor = channel(ChannelFor(stack, MaterialSlot::BaseColor), 3);
        material.maps.metalness = channel(ChannelFor(stack, MaterialSlot::Metalness), 1);
        material.maps.roughness = channel(ChannelFor(stack, MaterialSlot::Roughness), 1);
        for (const core::ChannelType type : {core::ChannelType::Emissive, core::ChannelType::EmissionColor}) {
            if (!material.emissive && stack.channels.contains(type)) material.emissive = channel(type, 3);
        }
        evaluator::VirtualNormalRequest normal;
        normal.textureSet = set.id;
        normal.stack = stack.id;
        normal.kind = evaluator::NormalSourceKind::Combined;
        normal.convention = core::NormalMapFormat::OpenGL;
        normal.templateId = request.templateId;
        normal.resources = request.resources;
        normal.geometry = request.geometry;
        normal.procedurals = request.procedurals;
        material.maps.normal = MapOfEvaluated(
            std::make_shared<const evaluator::VirtualNormalResult>(Take(evaluator.EvaluateNormal(snapshot, normal).get(), set.name + " normal")), 3);
    }
    evaluator.Shutdown();
    return out;
}

bool IsLookCommand(std::string_view verb) { return verb == "look"; }

int RunLookCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    try {
        std::fprintf(out, "%s\n", core::json::WriteCanonical(Run(args)).c_str());
        return 0;
    } catch (const uv::UsageError& e) {
        std::fprintf(err, "%s\n%s", e.message.c_str(), kUsage);
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(err, "look: %s\n", e.what());
        return 1;
    }
}

}  // namespace uzp::preview
