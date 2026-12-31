#pragma once

// The export verbs of `UzPainter.exe` (docs/architecture/08-export.md §5; tasks
// phase1.17_export-publication-receipts and phase1.18_export-engine, publish.h, fixed_names.h,
// project_export.h). They use no GPU:
//
//   export <file.uzp> --config <config.json> --app-version <version> --build <id>
//       (decision 104) exports the project's current revision with the reference-compatible
//       configuration (`ExportProject`): the files, plan and receipt published as a new generation
//       under the configuration's exportPath; the receipt carries the given version and build
//       (ARC-11). Prints {generation, receipt, receipt_sha256, files: [{root_path, path, size,
//       sha256}]} as canonical JSON; a refusal prints "ValueError: ..." or "NotYetSupported: ..."
//       (nothing written), a failure its reason (the previous generation still selected).
//   export --recover <exportPath> [--fixed-names <dir>]...
//       (no project) under the publication lock: publishes the newest complete generation newer than the
//       selected one, removes the incomplete generations (`RecoverExport`), and completes an
//       interrupted fixed-name copy into each `--fixed-names` directory (`RecoverFixedNames`);
//       prints the report as canonical JSON: {current_before, current_after, published, removed:
//       [{generation, problem}], damaged: {generation, problem} | null, removed_staging_pointer,
//       fixed_names: [{directory, rolled_forward}]}
//
//   cook-uzengine --set <name> --out <dir> --normal-convention opengl|directx --albedo <png>
//       --normal <png> (--orm <png> | --ao <png> --roughness <png> --metallic <png>)
//       [--emissive <png>] [--height <png>] [--specularweight <png>]
//       (decision 380, cook_uzengine.cpp; no project) a texture set exported as PNG, 8 or 16 bits,
//       cooked into the UzEngine delivery of the shipped `uzengine` preset: `<name>_<map>.uztexture`
//       and `<name>.uzmat` in <dir>, through write.h `CookUzEngineDerivative` and
//       `WriteUzEngineMaterial`, so equal decoded inputs give the native preset's bytes. Prints
//       {verb, set, out, preset, inputs: [{map, path, sha256, bit_depth, channels, colour_space,
//       decoded_rgba16_sha256, ...}], files: [{path, format, bytes, sha256, colour_space, uztexture |
//       uzmat, consumer_gaps}]} as canonical JSON; a refused input prints "refused: ..." and writes
//       nothing (src/export/EXPORT.md §5, input contract).
//   cook-uzengine --out <dir> --linear <png> [--linear <png> ...]
//       pictures of plain numbers, each by itself with all its channels, to `<its name>.uztexture`.
//
// Exit status: 0 success (a damaged selected generation is reported, exit 1), 1 failure or
// refusal (the message names it), 2 usage error.

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace uzp::exporter {

inline constexpr int kCliOk = 0;
inline constexpr int kCliFailed = 1;
inline constexpr int kCliUsage = 2;

/// True for `export`.
bool IsExportCommand(std::string_view verb);

/// Runs `args` (the verb first) and prints to `out` / `err`.
int RunExportCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err);

/// True for `cook-uzengine`.
bool IsCookUzEngineCommand(std::string_view verb);

/// Runs `cook-uzengine` (`args`, the verb first) and prints to `out` / `err`.
int RunCookUzEngineCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err);

}  // namespace uzp::exporter
