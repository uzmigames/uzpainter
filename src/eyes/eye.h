#pragma once

// One set of eye maps from its settings (`EYES.md`).

#include <cstdint>
#include <filesystem>

#include "eyes/settings.h"

namespace uzp::eyes {

struct EyeFiles {
    std::filesystem::path settings;
    std::filesystem::path out;
    std::uint32_t size = 1024;  ///< 256, 512, 1024 or 2048
};

/// Writes the maps and `<name>_eye-report.json` in `out`, and returns the report. Nothing is written unless
/// everything was computed. Throws `EyeError`, `uv::UvError` or `core::json`'s error.
core::json::Object MakeEye(const EyeFiles& files);

}  // namespace uzp::eyes
