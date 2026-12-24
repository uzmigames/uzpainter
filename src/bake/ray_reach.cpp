#include "bake/ray_reach.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "uzp_core/types/errors.h"

namespace uzp::bake {

using core::ValueError;

namespace {

void CheckRegions(const std::vector<std::vector<std::uint16_t>>& regions, const std::vector<const BakeMesh*>& meshes,
                  std::size_t count, const char* what) {
    if (regions.size() != meshes.size()) throw ValueError(std::string("the regions are not of the ") + what + " meshes");
    for (std::size_t m = 0; m < meshes.size(); ++m) {
        if (meshes[m] == nullptr || regions[m].size() != meshes[m]->indices.size() / 3) {
            throw ValueError(std::string("a ") + what + " mesh needs one region per triangle");
        }
        if (std::ranges::any_of(regions[m], [&](std::uint16_t region) { return region >= count; })) {
            throw ValueError(std::string("a triangle of a ") + what + " mesh has a region that does not exist");
        }
    }
}

}  // namespace

bool ChoosesReach(const BakeRequest& request) {
    return !request.further.empty() || (request.regions && request.regions->loose);
}

void ValidateReaches(const BakeRequest& request) {
    if (request.further.empty() && !request.regions) return;
    if (!request.production) throw ValueError("further ray distances are of a production bake");
    if (request.detail.cage_mode != CageMode::DistanceBased) throw ValueError("further ray distances need the distance-based cage");
    if (request.further.size() >= BakeResult::kNoReach) throw ValueError("too many ray distances");
    for (const RayReach& reach : request.further) {
        const bool good = std::isfinite(reach.max_height) && std::isfinite(reach.max_depth) && reach.max_height >= 0.0f &&
                          reach.max_depth >= 0.0f && reach.max_height + reach.max_depth > 0.0f;
        if (!good) throw ValueError("a further ray distance must be finite and above 0");
    }
    if (!request.regions) return;
    const RegionRules& rules = *request.regions;
    const std::size_t count = rules.fits.size();
    if (std::ranges::any_of(rules.fits, [&](const auto& row) { return row.size() != count; })) {
        throw ValueError("the table of the regions must be square");
    }
    if (rules.loose && *rules.loose >= count) throw ValueError("the loose region does not exist");
    CheckRegions(rules.low, request.low, count, "low");
    CheckRegions(rules.high, request.detail.low_as_high ? request.low : request.high, count, "high");
}

std::uint64_t KeepSheets(std::vector<std::uint8_t>& front, std::uint32_t width, std::uint32_t height) {
    constexpr std::int64_t kHalf = kSlip / 2;
    const std::int64_t w = width, h = height;
    // The centres of the squares inside, by a run along the rows and one along the columns.
    std::vector<std::uint8_t> rows(front.size()), seeds(front.size());
    for (std::int64_t y = 0; y < h; ++y) {
        for (std::int64_t x = 0; x < w; ++x) {
            bool all = true;
            for (std::int64_t u = std::max<std::int64_t>(0, x - kHalf); all && u <= std::min(w - 1, x + kHalf); ++u) all = front[y * w + u] != 0;
            rows[y * w + x] = all;
        }
    }
    std::vector<std::uint32_t> open;
    for (std::int64_t y = 0; y < h; ++y) {
        for (std::int64_t x = 0; x < w; ++x) {
            bool all = true;
            for (std::int64_t v = std::max<std::int64_t>(0, y - kHalf); all && v <= std::min(h - 1, y + kHalf); ++v) all = rows[v * w + x] != 0;
            if (!all) continue;
            seeds[y * w + x] = 1;
            open.push_back(static_cast<std::uint32_t>(y * w + x));
        }
    }
    // What is connected to a centre.
    std::uint64_t kept = open.size();
    while (!open.empty()) {
        const std::int64_t t = open.back(), x = t % w, y = t / w;
        open.pop_back();
        for (std::int64_t v = std::max<std::int64_t>(0, y - 1); v <= std::min(h - 1, y + 1); ++v) {
            for (std::int64_t u = std::max<std::int64_t>(0, x - 1); u <= std::min(w - 1, x + 1); ++u) {
                std::uint8_t& seed = seeds[v * w + u];
                if (seed != 0 || front[v * w + u] == 0) continue;
                seed = 1;
                ++kept;
                open.push_back(static_cast<std::uint32_t>(v * w + u));
            }
        }
    }
    front = std::move(seeds);
    return kept;
}

}  // namespace uzp::bake
