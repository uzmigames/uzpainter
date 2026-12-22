#pragma once

// A mesh file with new UVs (`src/uv/UV.md` §7). The UVs are `Corner::uv0` of a mesh the importers
// read; everything else is the file's.

#include <string>
#include <string_view>

#include "mesh/texturing_mesh.h"

namespace uzp::mesh {

/// The binary FBX `original`, which `ImportFbx` read as `mesh`, with the first UV set of every
/// geometry replaced (or added, named `UVMap`). The stored tangents and binormals, which belong to
/// the UVs that went, are left out; every other node keeps its bytes. Throws `ImportError` for an
/// ASCII file or one older than FBX 7.0, a face that is not a triangle, and a geometry that several
/// objects share.
std::string ReplaceFbxUv(std::string_view original, const TexturingMesh& mesh);

/// `mesh` as a binary FBX 7.4 file: one model per object with its transform, positions, triangles
/// and corner normals as they stand, materials by name and diffuse colour, one UV set `UVMap`.
/// Throws `ImportError` for a transform with shear.
std::string WriteFbx(const TexturingMesh& mesh);

/// `mesh` as a GLB file: positions as they stand, brought to metres with y up by the nodes'
/// matrices. Each object has one primitive per material, its triangles in file order.
std::string WriteGlb(const TexturingMesh& mesh);

}  // namespace uzp::mesh
