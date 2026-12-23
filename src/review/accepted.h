#pragma once

// The accepted ranges of the numbers of a review (`REVIEW.md` §4), by material: what an earlier paint that
// was accepted measured, so that a new one that falls outside is named.

#include <array>
#include <map>
#include <string>

#include "uzp_core/manifest/json.h"

namespace uzp::review {

struct Accepted {
    std::map<std::string, std::string> materials;  ///< of a region; without an entry, the one with its own name
    /// By material, the least and the most of each number: `roughness.p50`, `detail.lightness.0`.
    std::map<std::string, std::map<std::string, std::array<double, 2>>> ranges;
};

/// `{schema: "uzpainter/paint-ranges/1", regions: {"Skin": "flesh"}, materials: {"flesh": {"wet": [0.05, 1]}}}`.
/// `ValueError` for anything else, naming where.
Accepted ParseAccepted(const core::json::Value& document);

/// The numbers of `measured` outside their ranges: `[{region, what, value, accepted: [least, most]}]`. A number the
/// region does not have is outside too, with `value` null.
core::json::Array OutsideOf(const core::json::Array& measured, const Accepted& accepted);

}  // namespace uzp::review
