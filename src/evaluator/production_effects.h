#pragma once

// UzPainter's own mask effects of the production profile (profile.h `EvaluatorProfile::production`,
// decision 435): what a mask of a production project runs where a script inserts the reference
// program's effect of the same name. Neither reproduces the reference's substance: both are written
// from scratch, by the rules below, and every use is `uncertified` in the export receipt.
//
// - Ambient Occlusion (`ambient-occlusion`, a generator): the AO mesh map as a mask, 1 where the
//   surface is open. `ao_invert`, then `ao_balance` and `ao_contrast`, then `ao_blur`, and the same
//   three steps again with the `global_` ones. With only the two inverts set the value is that of the
//   certified `generator/occlusion@2` (src/procedural/generators.h): the 16-bit code c of the map, or
//   65535 - c when exactly one invert is on, read as I(I(F(c))), F(c) = float32(c / 65535) and
//   I(v) = 1 - v. An 8-bit code c is the 16-bit code 257 c. What the certified model does not cover
//   is a stated rule: a map of another size than the set is resampled to it first
//   (production_sources.cpp `MapRaster`), a value that is no 16-bit code inverts as 1 - v, and balance b with
//   contrast c maps v to clamp((v + 2 b - 3/2) / max(1 - c, 1/256) + 1/2), the identity at b = 1/2,
//   c = 0: a higher balance selects more, a higher contrast narrows the border around it.
// - Blur (`blur`, a filter): the mask below it through a Gaussian whose sigma is `intensity` / 512 of
//   the sheet along each axis (4 texels at 2048 and 8 at 4096 for intensity 1), so that an intensity
//   looks the same at every resolution. The sheet repeats at its borders, as the textures of a mask
//   do. The kernel is cut at 3 sigma and sums to 1: a constant mask stays as it is.
// - The generator's two blurs are that Gaussian, with the same unit.

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "render/backend.h"
#include "uzp_core/manifest/json.h"
#include "uzp_core/types/ids.h"

namespace uzp::evaluator {

/// `uzasset://production-generator/<id>@1` and `uzasset://production-filter/<id>@1`.
inline constexpr std::string_view kProductionGeneratorFamily = "production-generator";
inline constexpr std::string_view kProductionFilterFamily = "production-filter";
/// Named in every hash that covers one of these effects: raise it when its texels change.
inline constexpr uint32_t kOwnEffectsVersion = 1;

/// A parameter of an own effect: a number in [0, `most`], or a switch (0 or 1) when `integer`.
struct OwnParameter {
    std::string_view name;
    double value = 0.0;  ///< The default.
    double most = 1.0;
    bool integer = false;
};

struct OwnEffect {
    std::string_view family;
    std::string_view id;
    /// The reference program's name for the effect it stands in for.
    std::string_view replaces;
    std::span<const OwnParameter> parameters;
};

[[nodiscard]] std::span<const OwnEffect> OwnEffects();

/// The own effect `asset`, a `uzasset://<family>/<id>@1` URL, names, or null.
[[nodiscard]] const OwnEffect* OwnEffectOf(std::string_view asset);

/// The values of `effect`'s parameters in `params`, in the order of its table, an absent one at its
/// default. A stored 1.0 reads back as the integer 1, so a number is taken in either form. Fails with
/// `invalid_argument` for an unknown name, another type or a value out of range.
[[nodiscard]] render::Result<std::vector<double>> ReadOwnParameters(const OwnEffect& effect,
                                                                    const core::json::Object& params, core::Id node);

/// The Ambient Occlusion generator over `occlusion`, the AO map as `width` x `height` values in
/// [0, 1], with the values `ReadOwnParameters` gives.
[[nodiscard]] std::vector<float> OwnOcclusion(std::vector<float> occlusion, uint32_t width, uint32_t height,
                                              std::span<const double> parameters);

/// `values` (`width` x `height`, row by row) through the Blur at `intensity`.
[[nodiscard]] std::vector<float> OwnBlur(std::vector<float> values, uint32_t width, uint32_t height,
                                         double intensity);

}  // namespace uzp::evaluator
