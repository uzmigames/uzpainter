#include "bake/dilation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

#include "bake/baker.h"

namespace uzp::bake {

namespace {

/// Calls `visit(neighbour)` for every 8-neighbour of texel `i`, in row order.
template <typename Visit>
void Neighbours(std::uint32_t width, std::uint32_t height, std::size_t i, Visit&& visit) {
    const auto x = static_cast<std::int64_t>(i % width);
    const auto y = static_cast<std::int64_t>(i / width);
    for (std::int64_t ny = std::max<std::int64_t>(y - 1, 0); ny <= std::min<std::int64_t>(y + 1, height - 1); ++ny) {
        for (std::int64_t nx = std::max<std::int64_t>(x - 1, 0); nx <= std::min<std::int64_t>(x + 1, width - 1); ++nx) {
            if (nx == x && ny == y) continue;
            visit(static_cast<std::size_t>(ny) * width + static_cast<std::size_t>(nx));
        }
    }
}

/// `write(texel, pass)` for every texel of the plan, pass by pass.
template <typename Write>
void ForEachPass(const DilationPlan& plan, Write&& write) {
    for (std::size_t p = 0; p < plan.passes.size(); ++p) {
        for (const std::uint32_t texel : plan.passes[p]) write(texel, static_cast<std::uint8_t>(p + 1));
    }
}

template <typename Sample>
void Mean(const DilationPlan& plan, std::vector<Sample>& map, std::size_t channels) {
    if (channels == 0 || channels > 3) throw std::logic_error("a dilated map has one to three channels");
    ForEachPass(plan, [&](std::size_t texel, std::uint8_t pass) {
        std::array<std::uint64_t, 3> sum{};
        std::uint32_t count = 0;
        Neighbours(plan.width, plan.height, texel, [&](std::size_t n) {
            if (plan.level[n] >= pass) return;
            for (std::size_t c = 0; c < channels; ++c) sum[c] += map[channels * n + c];
            ++count;
        });
        for (std::size_t c = 0; c < channels; ++c) {
            map[channels * texel + c] = static_cast<Sample>((sum[c] + count / 2) / count);
        }
    });
}

}  // namespace

std::uint64_t DilationPlan::Texels() const {
    std::uint64_t count = 0;
    for (const std::vector<std::uint32_t>& pass : passes) count += pass.size();
    return count;
}

DilationPlan PlanDilation(const BakeResult& result, std::uint32_t width, const JobControl& control) {
    if (width >= DilationPlan::kNever) throw std::logic_error("DilationWidth is at most 254 passes");
    DilationPlan plan;
    plan.width = result.width;
    plan.height = result.height;
    if (width == 0) return plan;
    const std::size_t texels = static_cast<std::size_t>(result.width) * result.height;
    plan.level.assign(texels, DilationPlan::kNever);
    for (std::size_t i = 0; i < texels; ++i) {
        const auto cls = static_cast<TexelClass>(result.texel_class[i]);
        if (cls == TexelClass::StraightHit || cls == TexelClass::CageHit) plan.level[i] = 0;
    }
    for (std::uint32_t pass = 1; pass <= width && !control.stop_requested(); ++pass) {
        std::vector<std::uint32_t> fresh;
        const auto spread = [&](std::size_t from) {
            Neighbours(plan.width, plan.height, from, [&](std::size_t n) {
                if (plan.level[n] != DilationPlan::kNever ||
                    static_cast<TexelClass>(result.texel_class[n]) != TexelClass::Uncovered) {
                    return;
                }
                plan.level[n] = static_cast<std::uint8_t>(pass);
                fresh.push_back(static_cast<std::uint32_t>(n));
            });
        };
        if (pass == 1) {
            for (std::size_t i = 0; i < texels; ++i) {
                if (plan.level[i] == 0) spread(i);
            }
        } else {
            for (const std::uint32_t i : plan.passes.back()) spread(i);
        }
        if (fresh.empty()) break;
        plan.passes.push_back(std::move(fresh));
    }
    return plan;
}

void DilateMean(const DilationPlan& plan, std::vector<std::uint16_t>& map, std::size_t channels) {
    Mean(plan, map, channels);
}

void DilateMean(const DilationPlan& plan, std::vector<std::uint8_t>& map, std::size_t channels) {
    Mean(plan, map, channels);
}

void DilateUnitVectors(const DilationPlan& plan, std::vector<std::uint16_t>& map) {
    ForEachPass(plan, [&](std::size_t texel, std::uint8_t pass) {
        std::array<double, 3> sum{};
        Neighbours(plan.width, plan.height, texel, [&](std::size_t n) {
            if (plan.level[n] >= pass) return;
            for (std::size_t c = 0; c < 3; ++c) sum[c] += 2.0 * map[3 * n + c] / 65535.0 - 1.0;
        });
        const double length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
        if (length > 0.0) {
            for (double& v : sum) v /= length;
        } else {
            sum = {0.0, 0.0, 1.0};
        }
        for (std::size_t c = 0; c < 3; ++c) {
            map[3 * texel + c] = static_cast<std::uint16_t>(std::floor((0.5 * sum[c] + 0.5) * 65535.0 + 0.5));
        }
    });
}

}  // namespace uzp::bake
