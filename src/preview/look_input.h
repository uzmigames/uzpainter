#pragma once

// What a look reads from files: the light, the table of cameras and the colours of an ID map (look.h).

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mesh/texturing_mesh.h"
#include "preview/environment.h"
#include "preview/viewport.h"
#include "uzp_core/manifest/json.h"

namespace uzp::preview {

using Matrix3 = std::array<std::array<double, 3>, 3>;

/// The light and the backdrop of a look.
struct LookLight {
    std::shared_ptr<const EnvironmentLighting> lighting;
    double exposure = 0.0;       ///< of `ViewportScene`: the intensity scale of the viewport is taken back in it
    double gain = 1.0;           ///< of what shines by itself: the exposure alone
    Matrix3 frame{};             ///< of `FrameOf`
    bool camera_relative = false;
    /// The backdrop as the linear colours shown at heights of the picture, 0 its bottom and 1 its top.
    std::vector<std::pair<double, std::array<double, 3>>> backdrop;
    core::json::Object report;

    /// The rows that take a world direction to the environment, for a camera.
    [[nodiscard]] Matrix3 FrameOf(const CameraPose& pose) const;
    [[nodiscard]] std::array<double, 3> BackdropAt(double height) const;
};

/// A render standard (`tos.render-standard/1`), an environment file, or the installation's environment.
[[nodiscard]] LookLight ReadLight(const std::optional<std::filesystem::path>& file, const std::optional<std::string>& preset);

/// A row of the table of cameras, in the order of the file: metres with Z up, the front at -Y.
struct LookRow {
    std::string name;
    double azimuth = 0.0, elevation = 0.0;
    std::optional<std::array<double, 3>> centre;
    std::optional<double> width;
};
[[nodiscard]] std::vector<LookRow> ReadViews(const std::filesystem::path& file, const std::vector<std::string>& only);

/// The triangles of each colour of the ID map, by the colour as `rrggbb`: `material` and `centre` (of the UVs) are
/// those of each triangle. `path` is the map, or the folder of the maps of several materials.
[[nodiscard]] std::map<std::string, std::vector<std::uint32_t>> ReadRegions(const mesh::TexturingMesh& mesh, const std::filesystem::path& path,
                                                                            const std::vector<std::uint32_t>& material,
                                                                            const std::vector<mesh::Float2>& centre);

}  // namespace uzp::preview
