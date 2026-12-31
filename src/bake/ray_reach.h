#pragma once

// The reaches of a production bake (`BakeRequest::further`): a creature has thin plates that only a
// short ray reads right, and folds that only a long one reaches. A texel takes the first reach at which
// a ray of it meets a front face that counts; the first reach counts wherever it hits, a further one
// only on a region the low triangle may show (`RegionRules::fits`), since a longer ray may start beyond
// the piece next door. With `RegionRules::own_first` a texel whose first ray met mostly regions its
// triangle may not show also tries the further ones, and keeps the first where none of them counts.
//
// With `RegionRules::loose`, a sheet that hangs free in front of other pieces is no hit of theirs: of
// the texels whose first ray met that region and whose own is another, the 8-connected patches more
// than `kSlip` texels thick are misses of the first reach. Thinner ones are the slip of a border.

#include <cstdint>
#include <vector>

#include "bake/bake_request.h"

namespace uzp::bake {

/// A patch of the loose region this thin is not a sheet in front.
inline constexpr std::uint32_t kSlip = 4;

/// Refuses, before any work, further reaches or regions that do not fit the request (`ValueError`).
void ValidateReaches(const BakeRequest& request);

/// Whether the bake chooses a reach for each texel; without, every texel takes the first.
bool ChoosesReach(const BakeRequest& request);

/// Clears the texels of `front` (non-zero: in front of another piece) that no square of `kSlip` + 1
/// texels inside `front` reaches; returns how many are left. Beyond the sheet counts as inside.
std::uint64_t KeepSheets(std::vector<std::uint8_t>& front, std::uint32_t width, std::uint32_t height);

}  // namespace uzp::bake
