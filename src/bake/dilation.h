#pragma once

// `DilationWidth` (`docs/architecture/06-baking.md` §2): `width` passes; each pass gives every
// `Uncovered` texel that has a valued 8-neighbour a value made from its valued neighbours of the
// earlier passes. Valued texels are the hit texels and those already dilated; texels of the used
// surface without a hit (centre misses, back-face hits, hidden texels) are never written and never
// spread. Which texels a pass writes depends on the texel classes alone, so one plan serves every
// map of a bake and the order of the scan never matters.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "bake/bake_request.h"

namespace uzp::bake {

class JobControl;

struct DilationPlan {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    /// Per texel: 0 for a hit, p for the texels pass p writes, `kNever` for the others.
    std::vector<std::uint8_t> level;
    /// The texels each pass writes, the first pass first.
    std::vector<std::vector<std::uint32_t>> passes;

    static constexpr std::uint8_t kNever = 255;
    std::uint64_t Texels() const;
};

/// The plan of `width` passes (at most 254) over the texel classes of `result`; stops early when
/// the job is asked to.
DilationPlan PlanDilation(const BakeResult& result, std::uint32_t width, const JobControl& control);

/// Extends `map` (`channels` interleaved samples a texel) by the rounded mean of each texel's valued
/// neighbours, channel by channel.
void DilateMean(const DilationPlan& plan, std::vector<std::uint16_t>& map, std::size_t channels);
void DilateMean(const DilationPlan& plan, std::vector<std::uint8_t>& map, std::size_t channels);

/// Extends `map`, three codes a texel holding round(65535 (0.5 n + 0.5)) of a unit vector n, by the
/// normalised sum of the neighbours' vectors; (0, 0, 1) where they cancel.
void DilateUnitVectors(const DilationPlan& plan, std::vector<std::uint16_t>& map);

}  // namespace uzp::bake
