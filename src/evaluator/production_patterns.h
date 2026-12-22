#pragma once

// UzPainter's own tileable grey patterns for the production profile (profile.h
// `EvaluatorProfile::production`): grunges a mask samples through a projection
// (production_sources.h) and the breakup the production masks carry. Each is a pure function of its
// id: periodic gradient and cell noise over the unit tile, ranked, then given a tone curve, so its
// value distribution is the one its curve states whatever the noise. They are written from scratch
// and stand in for grunges of the same purpose; none reproduces another program's image.

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace uzp::evaluator {

/// A square tileable grey raster, rows top first, values in [0, 1].
struct ProductionPattern {
    uint32_t size = 0;
    std::vector<float> values;
};

inline constexpr uint32_t kProductionPatternSize = 2048;
/// Named in every hash that covers a pattern: raise it when any pattern's values change.
inline constexpr uint32_t kProductionPatternVersion = 1;

/// The ids `ProductionPatternOf` knows: "fibre-damp", "smear-dirt", "run-leaks", "cell-veins",
/// "branch-veins", "fine-dust", "wear-breakup", "soil-breakup", "texel-grain", "drift-mottle",
/// "curdle-mottle", "ridge-mottle" and "crackle-net".
[[nodiscard]] bool IsProductionPattern(std::string_view id);

/// Pattern `id`, made once per process; null for an unknown id.
[[nodiscard]] std::shared_ptr<const ProductionPattern> ProductionPatternOf(std::string_view id);

}  // namespace uzp::evaluator
