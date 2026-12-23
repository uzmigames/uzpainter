#pragma once

// The surface tools on files, as the command line (`cli.h`), Python (`uzpainter.surface`) and MCP
// call them: read the inputs, compute, write the images and a report beside them, return the report.
// Nothing is written unless everything was computed. They throw `SurfaceError`, `uv::UvError` or
// `mesh::ImportError`.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "uzp_core/manifest/json.h"

namespace uzp::surface {

struct MaskFiles {
    std::filesystem::path mesh;
    std::string recipe;                          ///< the text of a `uzpainter/part-masks/1`
    std::filesystem::path out;                   ///< the folder of `<mask>.png` and `masks-report.json`
    std::optional<std::filesystem::path> parts;  ///< `uv/UV.md` §1; the mesh's objects without it
    std::optional<std::filesystem::path> id;     ///< the ID map colours are named of
    std::optional<std::string> material;         ///< needed when the mesh has several
    std::optional<double> unit_cm;               ///< centimetres of the file's unit, instead of what it says
    std::optional<std::filesystem::path> high;   ///< the high mesh `relief` measures, in the place of the low
    std::optional<double> high_unit_cm;
    std::optional<std::filesystem::path> maps;   ///< the folder of the baked maps `map` reads
    std::uint32_t size = 4096;
    std::uint32_t padding = 16;
};
core::json::Object MakeMasks(const MaskFiles& files);

struct TransferFiles {
    std::filesystem::path from, to;  ///< the meshes: the painted one, and the one to paint
    std::filesystem::path maps;      ///< the folder of the painted one's PNG files
    std::filesystem::path out;       ///< the folder of the same names and `transfer-report.json`
    std::optional<std::string> from_material, to_material;
    std::optional<double> from_unit_cm, to_unit_cm;
    std::optional<double> within_cm;            ///< without it, a fiftieth of the diagonal of the source
    std::optional<std::string> normal_format;   ///< `opengl` or `directx`; needed for a normal map
    std::uint32_t size = 0;                     ///< 0: that of the largest map
    std::uint32_t padding = 16;
};
core::json::Object TransferMaps(const TransferFiles& files);

}  // namespace uzp::surface
