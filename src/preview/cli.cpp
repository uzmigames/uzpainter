#include "preview/cli.h"

#include "evaluator/evaluator.h"
#include "evaluator/sources.h"
#include "evaluator/templates.h"
#include "preview/evaluation.h"
#include "python/session.h"
#include "render/backend.h"
#include "render/engine_thread.h"
#include "store/container.h"
#include "uzp_core/manifest/json.h"

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <optional>

namespace uzp::preview {

namespace {

constexpr const char* kUsage = "usage: UzPainter.exe --preview <file.uzp> [--gpu-backend dx12|vulkan]\n";

}  // namespace

bool Headless() {
    const char* value = std::getenv(kHeadlessEnv);
    return value != nullptr && std::string_view(value) == "1";
}

#ifdef _WIN32
void SetHeadless() { _putenv_s(kHeadlessEnv, "1"); }
#else
void SetHeadless() { ::setenv(kHeadlessEnv, "1", 1); }
#endif

bool IsPreviewCommand(std::string_view first) { return first == "--preview"; }

std::vector<std::string> EvaluateForPreview(const python::OpenProject& open, evaluator::Evaluator& evaluator,
                                            PreviewFeed& feed) {
    store::ProjectStore* store = open.store.get();
    const ResourceReader read = [store](const std::string& sha256) -> std::optional<std::string> {
        try {
            return store->ReadResource(sha256);
        } catch (const store::StoreError& error) {
            if (error.code() == store::StoreError::Code::missing_resource) return std::nullopt;
            throw;
        }
    };
    auto resources = std::make_shared<evaluator::DecodingResourceProvider>(
        [read](std::string_view sha256) { return read(std::string(sha256)); });
    MeshCache meshes;
    return *EvaluateFrame(open.document->snapshot(), read, resources, evaluator, meshes, feed);
}

int RunPreviewCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    std::optional<std::string> file;
    render::Backend backend = render::kDefaultBackend;
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--gpu-backend" && i + 1 < args.size()) {
            const std::optional<render::Backend> parsed = render::ParseBackend(args[++i]);
            if (!parsed) {
                std::fprintf(err, "UzPainter.exe --preview: unknown backend '%s'\n%s", args[i].c_str(), kUsage);
                return kPreviewUsage;
            }
            backend = *parsed;
        } else if (args[i] == kHeadlessOption) {
            SetHeadless();
        } else if (!file && !args[i].starts_with("--")) {
            file = args[i];
        } else {
            std::fprintf(err, "UzPainter.exe --preview: unexpected argument '%s'\n%s", args[i].c_str(), kUsage);
            return kPreviewUsage;
        }
    }
    if (Headless()) {
        std::fprintf(err, "UzPainter.exe --preview: %s\n", kHeadlessRefusal);
        return kPreviewUsage;
    }
    if (!file) {
        std::fprintf(err, "UzPainter.exe --preview: no project file\n%s", kUsage);
        return kPreviewUsage;
    }

    python::Session& session = python::Session::Get();
    try {
        session.Open(python::PathFromUtf8(*file));
    } catch (const std::exception& e) {
        std::fprintf(err, "UzPainter.exe --preview: cannot open %s: %s\n", file->c_str(), e.what());
        return kPreviewFailed;
    }

    auto feed = std::make_shared<PreviewFeed>();
    PreviewOptions options;
    options.backend = backend;
    options.title = "UzPainter preview - " + python::Utf8(python::PathFromUtf8(*file).filename());
    PreviewHost host(options, feed);
    {
        render::EngineOptions engineOptions;
        engineOptions.device.backend = backend;
        render::Engine engine(engineOptions);
        if (const std::optional<render::Error>& unavailable = engine.DeviceError()) {
            std::fprintf(err, "UzPainter.exe --preview: %s\n", unavailable->Describe().c_str());
        }
        evaluator::Evaluator evaluator(engine, std::make_shared<const evaluator::TemplateLibrary>(
                                                   evaluator::TemplateLibrary::Load(
                                                       evaluator::TemplateLibrary::DefaultDirectory())));
        try {
            for (const std::string& failure : EvaluateForPreview(*session.Current(), evaluator, *feed)) {
                std::fprintf(err, "UzPainter.exe --preview: evaluation failed: %s\n", failure.c_str());
            }
        } catch (const std::exception& e) {
            std::fprintf(err, "UzPainter.exe --preview: evaluation failed: %s\n", e.what());
        }
        evaluator.Shutdown();
    }
    host.WaitClosed();
    const PreviewStatus status = host.Status();
    session.Close();
    if (status.lastError == kWindowNotCreated) {
        std::fprintf(err, "UzPainter.exe --preview: %s\n", status.lastError.c_str());
        return kPreviewFailed;
    }
    const core::json::Object report{{"status", "closed"},
                                    {"frames_rendered", static_cast<std::int64_t>(status.framesRendered)},
                                    {"revision_shown", status.revisionShown},
                                    {"display", status.display},
                                    {"last_error", status.lastError}};
    std::fprintf(out, "UZP_JSON:%s\n", core::json::WriteCanonical(core::json::Value(report)).c_str());
    std::fflush(out);
    return kPreviewOk;
}

}  // namespace uzp::preview
