#pragma once

// `look`: pictures of a painted model from a table of cameras, without a window (`PREVIEW.md`, "Looks").
//
// Every view is drawn by the `painter_viewport` pass at twice its size and averaged, lit and as its base colour
// alone. The light is a fixed environment, or a studio that follows the camera as the render standard of a
// project describes it. The cameras come from a table; from the regions of an ID map, each seen close from where
// most of it shows; and, with an earlier state of the paint, from the places that changed.

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mesh/texturing_mesh.h"
#include "preview/viewport.h"
#include "uzp_core/manifest/json.h"

namespace uzp::render {
class Engine;
}

namespace uzp::preview {

struct VisibilityBvh;

/// The painted maps of one material of a mesh. A map that is missing reads as the viewport's defaults.
struct LookMaterial {
    MaterialInputs maps;
    std::optional<MaterialMap> emissive;  ///< 3 components, linear
};

struct Painted {
    std::shared_ptr<const mesh::TexturingMesh> mesh;
    std::vector<LookMaterial> materials;  ///< by the mesh's material index
};

/// The PNG files of `folder` for each material of `mesh`, by the end of their names: `BaseColor`, `ORM` (or
/// `Roughness` and `Metallic`), `Normal` (OpenGL) and `Emissive`, after the material's name when there are
/// several. Throws `core::ValueError`, `uv::UvError` or `mesh::ImportError`, as all of this file.
[[nodiscard]] std::vector<LookMaterial> ReadPaintedMaps(const mesh::TexturingMesh& mesh, const std::filesystem::path& folder);

struct LookOptions {
    std::filesystem::path out;
    std::optional<std::filesystem::path> views;    ///< {name: [azimuth, elevation, centre, width]}; five round the model without it
    std::vector<std::string> only;                 ///< of the table; empty: all
    std::optional<std::filesystem::path> light;    ///< a render standard (JSON) or an environment (EXR, HDR); the installation's without it
    std::optional<std::string> preset;             ///< of the render standard
    std::optional<std::filesystem::path> id;       ///< the ID map, or the folder it is in: a close view of each region
    std::optional<std::filesystem::path> concept_image;  ///< PNG, put beside the views on the sheet
    std::uint32_t size = 1300;                     ///< the width of a view; its height is 0.72 of it
    std::uint32_t columns = 3;                     ///< of the sheets
};

/// Draws `painted` into `options.out`: `<view>.png`, `<view>-basecolor.png`, the sheets `look.png` and
/// `look-basecolor.png`, and `look-report.json`, which it returns. With `before`, the materials of an earlier
/// state, also `<view>-before.png`, `<view>-changes.png` and `look-changes.png`.
core::json::Object Look(render::Engine& engine, Painted painted, std::optional<std::vector<LookMaterial>> before, const LookOptions& options);

/// A camera of a look, in the scene's units.
struct LookView {
    std::string name;
    double azimuth = 0.0, elevation = 0.0;  ///< degrees; azimuth 0 looks at the front (+Z), 90 at the model's left (+X)
    std::array<double, 3> centre{};
    double width = 0.0;
};
/// The camera of a view whose height is `aspect` times its width, `behind` its centre.
[[nodiscard]] CameraPose PoseOf(const LookView& view, double aspect, double behind);

/// The triangles of a mesh in the world, for the views that find a place by themselves.
class LookScene {
public:
    explicit LookScene(const mesh::TexturingMesh& mesh);

    /// The view that frames everything from a direction.
    [[nodiscard]] LookView Whole(std::string name, double azimuth, double elevation, double aspect) const;
    /// Close views of the triangles `chosen`: of each group of pieces that lie together, the largest `most`, from the
    /// direction most of it shows in. A group as large as most of the model has none.
    [[nodiscard]] std::vector<LookView> Close(const std::string& name, const std::vector<std::uint32_t>& chosen, std::size_t most, double aspect) const;

    struct Triangle {
        std::array<std::array<double, 3>, 3> corners{};
        std::array<double, 3> normal{};  ///< outwards, as long as twice the area
        std::array<std::uint32_t, 3> points{};
        std::array<mesh::Float2, 3> uv{};
        std::uint32_t material = 0;
    };
    std::vector<Triangle> triangles;
    double diagonal = 0.0;

private:
    [[nodiscard]] bool Blocked(const std::array<double, 3>& from, const std::array<double, 3>& way, std::uint32_t self) const;

    std::shared_ptr<const VisibilityBvh> m_bvh;
};

}  // namespace uzp::preview
