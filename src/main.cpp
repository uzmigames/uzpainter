// UzPainter.exe entry point (docs/architecture/01-overview.md, command line). Phase 0 provides the
// `selftest` command (docs/architecture/13-engine-integration.md §4.2); the project store adds
// `inspect` (with the recipe dump, src/python/recipe.h), `export-bundle` and `store-census`
// (src/store/cli.h), the export of a project and
// its publication's recovery `export` and the PNG cook `cook-uzengine` (src/export/cli.h), the Python API the script host `run`
// (src/python/run.h) and `capabilities` (src/python/capabilities.h), the supervisor and worker
// roles `--mcp` and `--worker` (src/supervisor/), the preview window `--preview` (src/preview/cli.h),
// the asset library's `assets list` (src/procedural/cli.h), the unwrap `uv` (src/uv/cli.h),
// the part masks `masks`, the maps' `transfer`, the `merge` of several materials and the ID map's `id-map` (src/surface/cli.h), the
// maps of an `eye` (src/eyes/cli.h), the shared fine `detail` of a set (src/detail/cli.h), the library of `alphas`
// (src/review/alphas.h), the
// pictures of a painted model `look` (src/preview/look_cli.h), the mesh maps `bake`, the paint plan `paint`, the paint
// review `review`, the colour variants `recolor` and `update` (src/python/project_cli.h);
// the other commands are added by their phases. Every verb reads its arguments in UTF-8, decoded
// from the wide command line. `--version` prints the build as JSON (docs/release-folder.md); `--help`
// prints the usage on stdout (exit status 0); a usage error
// prints it on stderr (exit status 2). The persistent caches (src/render/disk_cache.h, decision 253)
// are on for every verb unless `--no-cache` (anywhere before a `--`) or `UZP_NO_CACHE` turns them
// off; `cache` reports and clears them. Three options stand before the command and hold for the process
// and its children: `--headless` (decision 252) sets `UZP_HEADLESS=1`, `--threads` and `--memory-gb`
// set the share of the machine (`uzp_core/types/host_share.h`). Every command but the preview window
// runs below normal priority, as do the processes it starts: what the person does comes first.

#include "detail/cli.h"
#include "evaluator/profile.h"
#include "export/cli.h"
#include "eyes/cli.h"
#include "preview/cli.h"
#include "preview/look_cli.h"
#include "procedural/cli.h"
#include "procedural/snapshot_cli.h"
#include "python/capabilities.h"
#include "python/recipe.h"
#include "python/project_cli.h"
#include "python/run.h"
#include "python/session.h"
#include "render/disk_cache.h"
#include "review/alphas.h"
#include "selftest/harness.h"
#include "store/cli.h"
#include "supervisor/supervisor.h"
#include "supervisor/worker.h"
#include "surface/cli.h"
#include "uv/cli.h"
#include "uzp_core/types/host_share.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <werapi.h>
#else
#include <sys/resource.h>
#endif

namespace {

/// No Windows dialog in any role (decision 252): a critical error, a fault or a file that cannot
/// be opened fails instead of waiting for a click (the launcher's other error-mode bits are kept,
/// and children inherit the mode), Windows Error Reporting shows no UI, and `abort()` without a
/// SIGABRT handler exits with status 3 instead of reaching it. `assert` already writes to stderr
/// in a console program. The worker then installs its crash handler and its SIGABRT handler
/// (src/supervisor/worker.cpp), which write the minidump. A DLL that fails to load before main()
/// is the launcher's error mode to silence (adapters/assets3d/client.py does).
void SuppressErrorDialogs() {
#ifdef _WIN32
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    WerSetFlags(WER_FAULT_REPORTING_NO_UI);
    _set_abort_behavior(0, _CALL_REPORTFAULT);
#endif
}

/// Leaves the processor to the programs in use. A priority somebody chose for this process stays.
void YieldToThePerson() {
#ifdef _WIN32
    if (GetPriorityClass(GetCurrentProcess()) == NORMAL_PRIORITY_CLASS) {
        SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    }
#else
    if (getpriority(PRIO_PROCESS, 0) == 0) setpriority(PRIO_PROCESS, 0, 10);
#endif
}

constexpr const char* kUsage =
    "usage: UzPainter.exe selftest [--out-dir <dir>] [--report <file>] [--no-gpu]\n"
    "       UzPainter.exe inspect <file.uzp> [--revision N] [--verify | --recipe]\n"
    "       UzPainter.exe export-bundle <file.uzp> <dir|file.zip> [--revision N]\n"
    "       UzPainter.exe store-census --inputs <inputs.json> --assets-root <dir> --work <dir> --out <report.json>\n"
    "                                  [--edits N]\n"
    "       UzPainter.exe export <file.uzp> --config <config.json> --app-version <version> --build <id>\n"
    "       UzPainter.exe export --recover <exportPath> [--fixed-names <dir>]...\n"
    "       UzPainter.exe cook-uzengine --set <name> --out <dir> --normal-convention opengl|directx\n"
    "                                   --albedo <png> --normal <png>\n"
    "                                   (--orm <png> | --ao <png> --roughness <png> --metallic <png>)\n"
    "                                   [--emissive <png>] [--height <png>] [--specularweight <png>]\n"
    "                                   [--negative-z fail|mirror|rgb]\n"
    "       UzPainter.exe cook-uzengine --out <dir> --linear <png> [--linear <png> ...]\n"
    "       UzPainter.exe run <script.py> [args...] [--gpu-backend dx12|vulkan] [-- args...]\n"
    "                         [--gpu-deadline-ms <ms>]\n"
    "                         [--evaluator-profile <id>]     (of the projects it creates, decision 433)\n"
    "                         [--diagnostic-measure-export]   (non-conformant, decision 286)\n"
    "                         [--test-gpu-unavailable]       (Debug-only device failure fixture)\n"
    "                         [--assets3d-production-required] (Assets3D production guard, decision 360)\n"
    "       UzPainter.exe capabilities [--runtime]\n"
    "       UzPainter.exe assets list [--parity] [--library <dir>]\n"
    "       UzPainter.exe assets bind-snapshot <file.uzp> --request <bind.json>\n"
    "       UzPainter.exe uv unwrap <low.fbx|low.glb> --parts <parts.json> --out <dir>\n"
    "       UzPainter.exe uv check <mesh.fbx|mesh.glb> [--parts <parts.json>]\n"
    "       UzPainter.exe masks <mesh.fbx|glb|obj> --recipe <masks.json> --out <dir> [--parts <parts.json>] [--id <id.png>]\n"
    "                           [--material <name>] [--size <texels>] [--padding <texels>] [--unit-cm <centimetres>]\n"
    "       UzPainter.exe transfer <mesh.fbx|glb|obj> --from <painted mesh> --maps <dir> --out <dir>\n"
    "                              [--normal-format opengl|directx] [--within <centimetres>] [--size <texels>] [--padding <texels>]\n"
    "                              [--material <name>] [--from-material <name>] [--unit-cm <centimetres>] [--from-unit-cm <centimetres>]\n"
    "       UzPainter.exe merge <plan.json> --out <dir> [--variant <name>]\n"
    "       UzPainter.exe id-map <mesh.fbx|glb|obj> --id <id.png> --out <dir> [--legend <legend.json>] [--smallest <square centimetres>]\n"
    "                            [--fill <colour,colour,...>] [--smooth <centimetres>]\n"
    "                            [--boxes <boxes.json> --high <mesh.fbx|glb|obj> --labels <labels.npy>]\n"
    "                            [--material <name>] [--unit-cm <centimetres>] [--high-unit-cm <centimetres>]\n"
    "       UzPainter.exe eye <settings.json> --out <dir> [--size 256|512|1024|2048]\n"
    "       UzPainter.exe detail --plan <plan.json> --out <dir>\n"
    "       UzPainter.exe alphas [<word>] [--library <dir>] [--sheet <file.png>]\n"
    "       UzPainter.exe look <mesh.fbx|glb|obj> --maps <dir> --out <dir> [--views <views.json>] [--only <name,name>]\n"
    "                          [--before <dir of maps>] [--id <id.png|dir>] [--concept <image.png>]\n"
    "                          [--light <standard.json|environment.exr|hdr>] [--preset <name>] [--size <pixels>] [--columns <number>]\n"
    "       UzPainter.exe look <project.uzp> --out <dir> [the same, without --maps]\n"
    "       UzPainter.exe bake <plan.json> --out <dir> [--size <texels>] [--gpu-backend dx12|vulkan]\n"
    "       UzPainter.exe paint <plan.json> --out <file.uzp> [--only <name>[,<name>...]] [--maps <dir>] [--size <texels>]\n"
    "                           [--normal opengl|directx]\n"
    "       UzPainter.exe maps <file.uzp> --out <dir> [--size <texels>] [--normal opengl|directx] [--texture-set <name>]\n"
    "                          [--layer <name>[,<name>...]]\n"
    "       UzPainter.exe review <file.uzp> --out <dir> [--maps <dir>] [--id-map <id.png>] [--names <names.json>]\n"
    "                            [--accepted <ranges.json>] [--texture-set <name>] [--layers on|off]\n"
    "       UzPainter.exe recolor <file.uzp> --palette <palette.json> --out <new.uzp>\n"
    "       UzPainter.exe update <file.uzp> --out <new.uzp> [--maps <dir>] [--size <texels>] [--against <dir>]\n"
    "                            [--names <names.json>] [--normal opengl|directx]   (the current version of its own smart masks)\n"
    "       UzPainter.exe cache info | clear\n"
    "       UzPainter.exe --preview <file.uzp> [--gpu-backend dx12|vulkan] [--headless]\n"
    "       UzPainter.exe --mcp [--mcp-http <host>:<port> [--token <token>] [--allow-remote]]\n"
    "                           [--roots <kind>=<dir>;...] [--gpu-backend dx12|vulkan] [--allow-python]\n"
    "                           [--gpu-deadline-ms <ms>] [--output-root <dir>] [--crash-dir <dir>]\n"
    "                           [--ledger <file>] [--test-faults] [--test-gpu-unavailable] [--preview] [--headless]\n"
    "       UzPainter.exe --worker --pipe \\\\.\\pipe\\uzpainter-<supervisor-pid>-<n> --gpu-backend dx12|vulkan\n"
    "                              [--allow-python] [--gpu-deadline-ms <ms>] [--output-root <dir>]\n"
    "                              [--crash-dir <dir>] [--connect-timeout-ms <ms>] [--test-faults]\n"
    "                              [--test-gpu-unavailable] [--preview]\n"
    "       UzPainter.exe --headless <command> ...  (no window: sets UZP_HEADLESS=1, which refuses --preview)\n"
    "       UzPainter.exe [--threads <n>] [--memory-gb <n>] <command> ...  (its share of the machine, so that\n"
    "                              several run side by side; also UZP_THREADS and UZP_MEMORY_GB)\n"
    "       UzPainter.exe --version     (commit, build mode and production profile, as JSON)\n"
    "       UzPainter.exe --help\n"
    "Any verb also takes --no-cache (before a --): no persistent cache is read or written, here or in\n"
    "the processes it starts; UZP_NO_CACHE=1 does the same.\n";

#ifdef _WIN32
/// The arguments after the program name in UTF-8, as every verb reads them. `main`'s `argv` holds
/// them in the ANSI code page, which loses every character outside it. None when the command line
/// cannot be split or is not valid UTF-16.
std::optional<std::vector<std::string>> Utf8Arguments() {
    int count = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
    if (wide == nullptr) return std::nullopt;
    std::vector<std::string> args;
    for (int i = 1; i < count; ++i) {
        const int length = static_cast<int>(std::wcslen(wide[i]));
        const int bytes =
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], length, nullptr, 0, nullptr, nullptr);
        if (bytes == 0 && length != 0) {
            LocalFree(wide);
            return std::nullopt;
        }
        std::string utf8(static_cast<std::size_t>(bytes), '\0');
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], length, utf8.data(), bytes, nullptr, nullptr);
        args.push_back(std::move(utf8));
    }
    LocalFree(wide);
    return args;
}
#else
/// The arguments after the program name, which are UTF-8 as every verb reads them. None when one is not.
std::optional<std::vector<std::string>> Utf8Arguments(int argc, char** argv) {
    std::vector<std::string> args(argv + std::min(argc, 1), argv + argc);
    for (const std::string& arg : args) {
        for (std::size_t i = 0; i < arg.size();) {
            const auto lead = static_cast<unsigned char>(arg[i++]);
            const std::size_t more = lead < 0x80 ? 0 : (lead >> 5) == 0x6 ? 1 : (lead >> 4) == 0xE ? 2 : (lead >> 3) == 0x1E ? 3 : 4;
            if (more > arg.size() - i) return std::nullopt;
            char32_t code = more == 0 ? lead : lead & (0x3Fu >> more);
            for (std::size_t k = 0; k < more; ++k, ++i) {
                const auto next = static_cast<unsigned char>(arg[i]);
                if ((next >> 6) != 0x2) return std::nullopt;
                code = code << 6 | (next & 0x3Fu);
            }
            constexpr std::array<char32_t, 4> kFirst{0, 0x80, 0x800, 0x10000};  // a shorter form exists below it
            if (more == 4 || code < kFirst[more] || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return std::nullopt;
        }
    }
    return args;
}
#endif

/// Removes every `--no-cache` before a `--` from `args`; true when there was one.
bool TakeNoCache(std::vector<std::string>& args) {
    bool found = false;
    for (auto it = args.begin(); it != args.end() && *it != "--";) {
        if (*it == "--no-cache") {
            found = true;
            it = args.erase(it);
        } else {
            ++it;
        }
    }
    return found;
}

/// Takes the options before the command: `--headless`, `--threads <n>` and `--memory-gb <n>`. The last
/// two are set in the environment, which carries them to the processes this one starts. False, with a
/// message, when one of them, given here or in the environment, is not a share.
bool TakeLeadingOptions(std::vector<std::string>& args) {
    while (!args.empty()) {
        if (args.front() == uzp::preview::kHeadlessOption) {
            uzp::preview::SetHeadless();
            args.erase(args.begin());
            continue;
        }
        const uzp::core::NativeChar* variable = args.front() == "--threads"     ? uzp::core::kThreadsVariable
                                  : args.front() == "--memory-gb" ? uzp::core::kMemoryVariable
                                                                  : nullptr;
        if (variable == nullptr) break;
        const std::string value = args.size() > 1 ? args[1] : "";
        if (value.empty() || !uzp::core::SetEnvironment(variable, value) ||
            !uzp::core::ShareIsValid(variable)) {
            std::fprintf(stderr, "%s takes a whole number from 1 to %u\n", args.front().c_str(), uzp::core::kMaxShare);
            return false;
        }
        args.erase(args.begin(), args.begin() + 2);
    }
    for (const uzp::core::NativeChar* variable : {uzp::core::kThreadsVariable, uzp::core::kMemoryVariable}) {
        if (uzp::core::ShareIsValid(variable)) continue;
        std::fprintf(stderr, "%s must be a whole number from 1 to %u\n", std::filesystem::path(variable).string().c_str(),
                     uzp::core::kMaxShare);
        return false;
    }
    return true;
}

}  // namespace

#ifdef _WIN32
int main() {
    SuppressErrorDialogs();
    std::optional<std::vector<std::string>> arguments = Utf8Arguments();
#else
int main(int argc, char** argv) {
    SuppressErrorDialogs();
    std::optional<std::vector<std::string>> arguments = Utf8Arguments(argc, argv);
#endif
    if (!arguments) {
#ifdef _WIN32
        std::fprintf(stderr, "UzPainter.exe: the command line is not valid UTF-16\n");
#else
        std::fprintf(stderr, "UzPainter: the command line is not valid UTF-8\n");
#endif
        return uzp::selftest::kExitUsage;
    }
    std::vector<std::string>& args = *arguments;
    // The variable carries `--no-cache` to the processes this one starts (the MCP worker).
    if (TakeNoCache(args)) (void)uzp::core::SetEnvironment(UZP_NATIVE("UZP_NO_CACHE"), "1");
    if (!uzp::render::CachesDisabledByEnvironment()) uzp::render::EnableCaches(uzp::render::DefaultCacheRoot());
    if (!TakeLeadingOptions(args)) return uzp::selftest::kExitUsage;
    if (args.size() == 1 && args.front() == "--help") {
        std::fputs(kUsage, stdout);
        return 0;
    }
    if (args.size() == 1 && args.front() == "--version") {
        std::printf("{\"version\":\"%s\",\"commit\":\"%s\",\"uncommitted_changes\":%s,\"build_mode\":\"%s\",\"production_profile\":\"%.*s\"}\n",
                    uzp::python::kAppVersion, UZP_COMMIT, UZP_UNCOMMITTED ? "true" : "false", UZP_BUILD_MODE,
                    static_cast<int>(uzp::evaluator::kProfileProduction.size()), uzp::evaluator::kProfileProduction.data());
        return 0;
    }
    if (args.empty() || args.front() != "--preview") YieldToThePerson();
    if (!args.empty() && uzp::supervisor::IsWorkerCommand(args.front())) {
        const int status = uzp::supervisor::RunWorkerCommand(args, stderr);
        std::fflush(stderr);
        std::_Exit(status);
    }
    if (!args.empty() && uzp::supervisor::IsSupervisorCommand(args.front())) {
        const int status = uzp::supervisor::RunSupervisorCommand(args, stderr);
        // The interpreter is not finalized: the MCP SDK's threads may still be blocked on stdin.
        std::fflush(stdout);
        std::fflush(stderr);
        std::_Exit(status);
    }
    if (!args.empty() && uzp::preview::IsPreviewCommand(args.front())) {
        const int status = uzp::preview::RunPreviewCommand(args, stdout, stderr);
        std::fflush(stdout);
        std::fflush(stderr);
        std::_Exit(status);
    }
    if (!args.empty() && args.front() == "selftest") {
        return uzp::selftest::RunSelftestCommand({args.begin() + 1, args.end()});
    }
    if (!args.empty() && uzp::store::IsStoreCommand(args.front())) {
        const uzp::core::RecipeHost recipe = uzp::python::HostRecipe();
        return uzp::store::RunStoreCommand(args, stdout, stderr, &recipe);
    }
    if (!args.empty() && uzp::exporter::IsExportCommand(args.front())) {
        return uzp::exporter::RunExportCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::exporter::IsCookUzEngineCommand(args.front())) {
        return uzp::exporter::RunCookUzEngineCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::python::IsRunCommand(args.front())) {
        const int status = uzp::python::RunRunCommand(args, stdout, stderr);
        // The interpreter is not finalized: its worker threads may still wait for jobs.
        std::fflush(stdout);
        std::fflush(stderr);
        std::_Exit(status);
    }
    if (!args.empty() && uzp::python::IsCapabilitiesCommand(args.front())) {
        return uzp::python::RunCapabilitiesCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::procedural::IsAssetsCommand(args.front())) {
        if (args.size() > 1 && args[1] == "bind-snapshot") {
            return uzp::procedural::RunBindSnapshotCommand(args, stdout, stderr);
        }
        return uzp::procedural::RunAssetsCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::uv::IsUvCommand(args.front())) {
        return uzp::uv::RunUvCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::surface::IsSurfaceCommand(args.front())) {
        return uzp::surface::RunSurfaceCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::eyes::IsEyeCommand(args.front())) {
        return uzp::eyes::RunEyeCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::detail::IsDetailCommand(args.front())) {
        return uzp::detail::RunDetailCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::review::IsAlphasCommand(args.front())) {
        return uzp::review::RunAlphasCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::preview::IsLookCommand(args.front())) {
        return uzp::preview::RunLookCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::python::IsProjectCommand(args.front())) {
        return uzp::python::RunProjectCommand(args, stdout, stderr);
    }
    if (!args.empty() && uzp::render::IsCacheCommand(args.front())) {
        return uzp::render::RunCacheCommand(args, stdout, stderr);
    }
    std::fputs(kUsage, stderr);
    return uzp::selftest::kExitUsage;
}
