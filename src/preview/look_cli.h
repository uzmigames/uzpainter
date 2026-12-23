#pragma once

// `UzPainter.exe look <mesh|project.uzp> ...`: the pictures of a look (look.h) as a command (`PREVIEW.md`, "Looks").

#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "preview/look.h"

namespace uzp::preview {

[[nodiscard]] bool IsLookCommand(std::string_view verb);

/// Prints the report. Status 0; 1 for what the command refuses; 2 for arguments the usage text answers.
int RunLookCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err);

/// The mesh of a file and the maps of a folder.
[[nodiscard]] Painted ReadPainted(const std::filesystem::path& mesh, const std::filesystem::path& maps);

/// The saved state of a project: its mesh, and the maps of the first stack of each texture set, evaluated on the
/// engine. The project must not be open in another process.
[[nodiscard]] Painted ReadPaintedProject(render::Engine& engine, const std::filesystem::path& project);

}  // namespace uzp::preview
