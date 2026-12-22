#pragma once

// Evaluator profiles (docs/architecture/04-layer-stack-and-compositing.md §4; ARC-04, PRJ-05,
// NFR-02, NFR-08): the quantisation points and blend spaces a project is evaluated with. Every
// project records its profile id (`versions.evaluator_profile`, `painter-12.1-<profile-id>`) and
// is evaluated with that profile, never with a newer one: a later profile gets a new id and the
// old one stays registered, so old projects keep their exports (parity/semantics/
// quantisation-profile.json states the measured profile and its residuals).
//
// Rules every profile of this build shares (arith.h): fp32 intermediates (integers only where
// the storage format is integer and the operation exactly representable), no FP16 substitute
// for 16-bit storage, the channel format's write rule after every layer, sRGB8 channels blended
// on the linear values of the recording GPU's sRGB8 conversions, no fast-math.

#include "render/backend.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace uzp::evaluator {

/// Where the root layers of a stack meet the channel's base value.
enum class RootComposite : uint8_t {
    /// Each root layer blends onto an accumulator that starts at the base and is stored in the
    /// channel format; a 32-bit float channel is re-composited over its base once at read-out
    /// (`1 + (v - 1)`). Profile painter-12.1-layerq-linear (provisional, superseded).
    OverBase,
    /// The root layers composite from a transparent start into an isolated intermediate, like a
    /// group: colour and coverage stored in the channel format after every layer. That
    /// intermediate is composited over the base once at read-out, `v = base + (C - base) a` (the
    /// `Replace` mix of arith::Composite at opacity 1), and stored with the channel's write rule.
    /// Profiles painter-12.1-isolated-linear, painter-12.1-isolated-half-alpha and
    /// painter-12.1-isolated-coverage-weights (quantisation-profile.json).
    Isolated,
};

struct EvaluatorProfile {
    std::string id;
    RootComposite root = RootComposite::Isolated;
    /// The coverage plane of an sRGB8 intermediate is written as the 8-bit UNORM code of its
    /// binary16 value (round to nearest even), not of its float32 value: the recording GPU
    /// passes the outputs of sRGB8 targets through binary16 (Tier 0 `group-masks` s2-s3: a
    /// coverage half-way between two codes is stored up or down as its binary16 value lies).
    /// Profile painter-12.1-isolated-half-alpha (quantisation-profile.json).
    bool srgb8HalfCoverage = false;
    /// A uniform colour on a 32-bit float channel is the float32 of the value. Without it the
    /// value is read back re-composited over the channel base, `1 + (v - 1)`, the rule of the
    /// earlier profiles (`group-masks` row 0 shows the plain value).
    bool float32UniformPlain = false;
    /// A layer composited onto a partly covered backdrop, or onto a backdrop layer of zero
    /// coverage, weights its terms with the coverage it has just computed (arith.h
    /// `CompositeInput::coverageWeights`, Tier 0 `group-coverage-order`): only the first layer of
    /// an isolated list, over the empty start, is copied. Without it the W3C §5.1 straight-colour
    /// form of the earlier profiles applies and every layer over zero coverage is copied.
    /// Profile painter-12.1-isolated-coverage-weights (quantisation-profile.json).
    bool coverageWeights = false;
    /// The read-out of an isolated root over the base is one fused operation,
    /// v = fma(C - base, a, base) (arith.h `CompositeInput::fusedReadout`; Tier 0
    /// `quantisation-thirds` RGB32F and L32F). Without it v = base + (C - base) a, the Replace
    /// mix. Profile painter-12.1-isolated-coverage-weights.
    bool fusedReadout = false;
    /// A uniform colour on a grey channel is the float32 of the mean of its components as given
    /// (double), not the mean of their float32 values (dag.h `UniformOperand`; Tier 0
    /// `quantisation-thirds` L32F s2). Profile painter-12.1-isolated-coverage-weights.
    bool uniformGreyUnrounded = false;
    /// With `srgb8HalfCoverage`, only a coverage of at least 1/2 passes through binary16; a lower
    /// one is written with the plain 8-bit rule (Tier 0 `group-coverage-order` s3: eight coverages
    /// below 1/2 on an 8-bit tie all go down, binary16 sends five of them up; the mechanism is not
    /// identified). Profile painter-12.1-isolated-coverage-weights.
    bool srgb8HalfCoverageFromHalf = false;
    /// A production profile paints what no recording certifies, by UzPainter's own rules
    /// (production_sources.h, decision 433), instead of refusing it; every recorded operation keeps
    /// the arithmetic above. Its exports name what they used beyond the recordings.
    bool production = false;
};

/// The first, provisional profile (evaluator-profile.json): stamped into projects before the
/// quantisation experiment settled the profile; still registered and evaluated as it was.
inline constexpr std::string_view kProfileLayerqLinear = "painter-12.1-layerq-linear";
/// The profile the quantisation experiment settled (quantisation-profile.json); superseded by
/// painter-12.1-isolated-half-alpha, still registered and evaluated as it was.
inline constexpr std::string_view kProfileIsolatedLinear = "painter-12.1-isolated-linear";
/// The isolated root with the sRGB8 coverage written through binary16 and plain 32-bit float
/// uniform colours (phase1.10_compositor-float32-residual, quantisation-profile.json); superseded
/// by painter-12.1-isolated-coverage-weights, still registered and evaluated as it was.
inline constexpr std::string_view kProfileIsolatedHalfAlpha = "painter-12.1-isolated-half-alpha";
/// painter-12.1-isolated-half-alpha with the source-over onto partly covered backdrops weighted by
/// the computed coverage (`EvaluatorProfile::coverageWeights`, phase1.10_compositor-float32-residual).
inline constexpr std::string_view kProfileIsolatedCoverageWeights = "painter-12.1-isolated-coverage-weights";
/// The production profile: the arithmetic of painter-12.1-isolated-coverage-weights, opened to the
/// operations that profile refuses (`EvaluatorProfile::production`). Never the default: a project is
/// created with it on request, and says so in its file and in every export receipt.
inline constexpr std::string_view kProfileProduction = "uzp-production-1";
/// The profile new projects are stamped with.
inline constexpr std::string_view kCurrentProfile = kProfileIsolatedCoverageWeights;

/// The registered profile `id`; `evaluator:unknown_profile` when the build has none of that id
/// (a project from a newer build, a typo, an empty field).
[[nodiscard]] render::Result<EvaluatorProfile> FindProfile(std::string_view id);

/// Registers a profile next to the built-in ones (a later profile of the build, a test's
/// synthetic one). Fails with `evaluator:invalid_profile` when the id does not have the form
/// `painter-12.1-<profile-id>` or is registered already: a registered id never changes meaning.
[[nodiscard]] render::Result<void> RegisterProfile(EvaluatorProfile profile);

/// Whether `id` names a registered production profile.
[[nodiscard]] bool IsProductionProfile(std::string_view id);

/// The ids of every registered profile, built-in first, in registration order.
[[nodiscard]] std::vector<std::string> RegisteredProfiles();

}  // namespace uzp::evaluator
