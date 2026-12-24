#pragma once

// A material moved to another tone with all its own variation (`src/python/PAINT.md` §2, the keys `tone`, `rough`
// and `detail` of a swatch). A flat fill over a material gives the tone too, and hides the material: at an opacity of
// 0.88 an eighth of its detail is left.

#include <optional>
#include <string>
#include <string_view>

#include "python/plan_reader.h"

namespace uzp::python {

/// The PNG image `png` with the average `mean` (its own when none is given). Each texel keeps its ratio to the
/// average, in linear light and channel by channel, raised to `detail`: 1 keeps the contrast, 0 gives a flat colour.
/// The average is exact unless texels reach white. 16 bits; an alpha channel stays.
std::string TonedColour(std::string_view png, const std::optional<Rgb>& mean, double detail);

/// The same for values that are no colours, such as a roughness: each texel keeps its distance to the average, times
/// `detail`, within 0 to 1.
std::string TonedValues(std::string_view png, std::optional<double> mean, double detail);

}  // namespace uzp::python
