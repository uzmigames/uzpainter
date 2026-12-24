#pragma once

// The unwrap of a mesh file (`UV.md`): its parts file, the UV of every corner, the check of what the
// written files hold and the report.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "mesh/texturing_mesh.h"
#include "uv/check.h"
#include "uv/island.h"
#include "uv/pack.h"

namespace uzp::uv {

/// What the parts file says of one part. Directions are in the space of the vertex positions as the
/// mesh file stores them.
struct PartSpec {
    std::string name;
    std::string material;  ///< what it is made of, by the legend of the regions; the unwrap reads it over
    double density = 1.0;
    int cuts = 6;
    std::optional<Vec3> up;         ///< points up in the sheet; else `PartsFile::up`
    std::optional<Vec3> seen_from;  ///< where it is seen from; else `PartsFile::seen_from`
    std::optional<int> open_borders;
};

/// The least a result has to reach to be saved.
struct Limits {
    double stretch_p90 = 1.45;
    double over_two = 0.03;
    double used = 0.5;
};

/// The parts file, `uzpainter/uv-parts/1` (`UV.md` §1).
struct PartsFile {
    std::vector<PartSpec> parts;
    std::vector<std::int32_t> face_part;  ///< per triangle of the mesh file, its index in `parts`
    std::vector<std::pair<std::int32_t, std::int32_t>> seams, not_seams;  ///< by position index
    std::optional<Vec3> up, seen_from;    ///< unset: the up axis of the mesh file
    PackOptions pack;
    double stretch = 1.4;                 ///< extra cuts are tried on a part above this p90
    Limits limits;
};

/// Throws `UvError` naming the key at fault: an unknown one, a wrong type, a value out of range.
PartsFile ReadPartsFile(std::string_view text);

/// The triangles of a mesh in its scene, in metres.
struct SceneMesh {
    Piece piece;                       ///< all of them, in file order
    std::vector<std::int32_t> object;  ///< per triangle
    std::vector<std::int32_t> source;  ///< per point, the lowest position index of the file it stands for
};

/// `weld` makes one point of the equal positions of an object (glTF splits a vertex at every seam).
/// Throws `UvError` for an object without volume or mirrored.
SceneMesh Scene(const mesh::TexturingMesh& mesh, bool weld);

/// One island: a connected part.
struct IslandRecord {
    std::string name;  ///< the part's, with `#n` when it has several
    std::int32_t part = 0;
    std::vector<std::int32_t> triangles;
    int extra_cuts = 0;
    double seam_length = 0.0;  ///< metres
};

struct Unwrapped {
    std::vector<IslandRecord> islands;
    std::vector<std::array<mesh::Float2, 3>> uv;  ///< per triangle, in file order
    double unwrap_seconds = 0.0, pack_seconds = 0.0;
};

/// The islands of the parts: each part's connected pieces, in the order of the parts and of their
/// first triangle.
std::vector<IslandRecord> ConnectedParts(const SceneMesh& scene, const PartsFile& parts);

/// Throws `UvError` naming the part that cannot be unwrapped.
Unwrapped Unwrap(const mesh::TexturingMesh& mesh, const SceneMesh& scene, const PartsFile& parts, unsigned workers);

/// The report of a UV against the limits: the whole sheet, the checks, and every island of `islands`
/// (none: the sheet alone, whatever its islands). `passed` is the verdict.
core::json::Object Report(const SceneMesh& scene, const std::vector<std::array<mesh::Float2, 3>>& uv,
                          const PartsFile& parts, const std::vector<IslandRecord>& islands, bool& passed);

/// The layout as a PNG of `size` texels a side: each island in the colour of its part, its outline
/// darker, v upwards.
std::string LayoutPicture(const std::vector<std::array<mesh::Float2, 3>>& uv, const std::vector<IslandRecord>& islands,
                          int size);

/// The colour of part `index`, "#rrggbb" in the report.
std::array<std::uint8_t, 3> PartColour(std::int32_t index);

}  // namespace uzp::uv
