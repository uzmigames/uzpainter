#pragma once

// For each texel of a sheet that holds no value, the nearest one that does (`bake_plan.h`).

#include <cstdint>
#include <vector>

namespace uzp::bake {

inline constexpr std::uint32_t kNoTexel = 0xFFFFFFFF;

/// Per texel its own index where `holds` is not zero, else that of the nearest texel that holds a value,
/// centre to centre; `kNoTexel` beyond `within` texels.
std::vector<std::uint32_t> NearestTexels(const std::vector<std::uint8_t>& holds, std::uint32_t width, std::uint32_t height,
                                         std::uint32_t within);

}  // namespace uzp::bake
