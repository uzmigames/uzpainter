#include "bake/nearest_texel.h"

#include <algorithm>
#include <cstddef>

#include "evaluator/parallel.h"

namespace uzp::bake {

std::vector<std::uint32_t> NearestTexels(const std::vector<std::uint8_t>& holds, std::uint32_t width, std::uint32_t height,
                                         std::uint32_t within) {
    const std::int64_t w = width, h = height, reach = within;
    std::vector<std::uint32_t> out(holds.size(), kNoTexel);
    // The nearest in the texel's own column, then the nearest of those of the columns beside it.
    std::vector<std::uint32_t> column(holds.size(), kNoTexel);
    evaluator::ForEachRange(width, [&](std::size_t first, std::size_t last) {
        for (const int way : {1, -1}) {
            std::vector<std::int64_t> seen(last - first, -1);
            for (std::int64_t i = 0; i < h; ++i) {
                const std::int64_t y = way > 0 ? i : h - 1 - i;
                for (std::size_t x = first; x < last; ++x) {
                    const std::size_t t = static_cast<std::size_t>(y * w) + x;
                    std::int64_t& from = seen[x - first];
                    if (holds[t] != 0) from = y;
                    if (from < 0) continue;
                    const std::int64_t away = std::abs(from - y);
                    if (away <= reach && (column[t] == kNoTexel || away < std::abs(static_cast<std::int64_t>(column[t] / width) - y))) {
                        column[t] = static_cast<std::uint32_t>(from * w + static_cast<std::int64_t>(x));
                    }
                }
            }
        }
    });
    evaluator::ForEachRange(height, [&](std::size_t first, std::size_t last) {
        for (std::int64_t y = static_cast<std::int64_t>(first); y < static_cast<std::int64_t>(last); ++y) {
            for (std::int64_t x = 0; x < w; ++x) {
                const std::size_t t = static_cast<std::size_t>(y * w + x);
                if (holds[t] != 0) {
                    out[t] = static_cast<std::uint32_t>(t);
                    continue;
                }
                std::int64_t best = reach * reach + 1;
                for (std::int64_t u = std::max<std::int64_t>(0, x - reach); u <= std::min(w - 1, x + reach); ++u) {
                    const std::uint32_t from = column[static_cast<std::size_t>(y * w + u)];
                    if (from == kNoTexel) continue;
                    const std::int64_t dy = static_cast<std::int64_t>(from / width) - y;
                    const std::int64_t distance = (u - x) * (u - x) + dy * dy;
                    if (distance >= best) continue;
                    best = distance;
                    out[t] = from;
                }
            }
        }
    });
    return out;
}

}  // namespace uzp::bake
