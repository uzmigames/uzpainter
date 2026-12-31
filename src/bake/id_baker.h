#pragma once

// The `ID` baker of the CPU baker (phase3.4_baker-id, `docs/architecture/06-baking.md` §2 and §3.3,
// decision 337), on the shared ray-cast core of `embree_baker.cpp`.
//
// - `ColorSource` Mesh ID / Polygroup: a hit texel's label is the index of the high mesh the
//   primary hit is on, plus one, in request order (`LowAsHigh`: the low part). The bake mesh holds
//   no polygroups, so a mesh is one group. Non-hit texels hold 0 and keep their class.
// - The other sources are refused before any work (`NotYetSupported`): Vertex color, Material color
//   and File ID need inputs the bake mesh does not carry, and nothing recorded describes Submesh.
// - Every `ColorGenerator` is refused: the colour the reference program gives each label is not
//   recorded. A request without a generator bakes the label map only.
// - `SubSampling` above 1 and `DilationWidth` above 0 are refused: their resolve and padding rules
//   are not recorded.
//
// In a production project (`BakeRequest::production`, decision 433) `ColorSource` Material color bakes
// too, by the rules read off the reference bake of a production asset: a sub-sample takes the 8-bit code
// of the hit triangle's material colour (`BakeMesh::triangle_colours`); a texel is the
// mean of its hit sub-samples, a half rounded down; `DilationWidth` passes each give an uncovered texel
// the mean of its valued 8-neighbours. `ColorGenerator` belongs to the other sources and is not read.
//
// Parity with the reference program is not claimed (`pending-evidence`).

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "bake/bake_request.h"

namespace uzp::bake {

/// Raises `uzp::core::NotYetSupported` for what the baker does not establish (above), naming
/// phase3.4_baker-id, and `uzp::core::ValueError` for more high meshes than uint16 labels. Before
/// any work.
void ValidateId(const BakeRequest& request);

/// Allocates the ID colours, or `result.id_labels` with the names of `high`, the meshes primary rays
/// may hit, in label order.
void PrepareId(const BakeRequest& request, const std::vector<const BakeMesh*>& high, BakeResult& result);

/// Whether the request's ID map holds material colours rather than labels.
bool HasIdColours(const BakeRequest& request);

/// Writes the material colour of a texel: `sum` over its `hits` hit sub-samples.
void WriteIdColour(BakeResult& result, std::size_t texel, const std::array<std::uint32_t, 3>& sum, std::uint32_t hits);

/// Writes the label of high mesh `mesh` (its index in the scene) at `texel`.
void WriteId(BakeResult& result, std::size_t texel, unsigned mesh);

}  // namespace uzp::bake
