#include "detail/regions.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include "surface/sampling.h"

namespace uzp::detail {

namespace {

constexpr double kStranger = 0.01;    ///< of the surface: more than this in one unknown colour is a region left out
constexpr std::uint32_t kReach = 16;  ///< a texel takes a region from up to this part of the side away

using Colour = std::array<int, 3>;

Colour ColourAt(const mesh::ImageRgba16& id, std::size_t texel) {
    return {id.rgba[texel * 4] / 257, id.rgba[texel * 4 + 1] / 257, id.rgba[texel * 4 + 2] / 257};
}

std::int32_t RegionWith(const Plan& plan, const Colour& colour) {
    int nearest = kSameColour + 1;
    std::int32_t out = -1;
    for (std::size_t r = 0; r < plan.regions.size(); ++r) {
        int apart = 0;
        for (std::size_t c = 0; c < 3; ++c) apart += std::abs(colour[c] - int{plan.regions[r].colour[c]});
        if (apart >= nearest) continue;
        nearest = apart;
        out = static_cast<std::int32_t>(r);
    }
    return out;
}

/// The mixed colours of soft borders are many and small; one that covers a part of the surface is a region left out.
void RefuseStrangers(const std::map<Colour, double>& strangers, double all) {
    for (const auto& [colour, area] : strangers) {
        if (area <= kStranger * all) continue;
        std::array<char, 8> name{};
        std::snprintf(name.data(), name.size(), "#%02x%02x%02x", colour[0] & 255, colour[1] & 255, colour[2] & 255);
        throw surface::SurfaceError(std::string("the ID map has the colour ") + name.data() + " on " + std::to_string(std::lround(100.0 * area / all)) +
                                    " % of the surface, and no region has it: add the region, without a tile if it takes none");
    }
}

}  // namespace

std::int16_t RegionMap::At(double u, double v) const {
    const auto place = [&](double at) { return static_cast<std::size_t>(std::clamp(at * size, 0.0, size - 1.0)); };
    return region[place(1.0 - v) * size + place(u)];
}

double RegionMap::Mean(const std::vector<double>& value, std::uint32_t side, std::uint32_t column, std::uint32_t row) const {
    const std::size_t across = std::max(size / side, 1u);  // both sides are powers of two
    const std::size_t left = std::size_t{column} * size / side, top = std::size_t{row} * size / side;
    double sum = 0.0;
    for (std::size_t y = top; y < top + across; ++y) {
        for (std::size_t x = left; x < left + across; ++x) {
            const std::int16_t r = region[y * size + x];
            if (r >= 0) sum += value[static_cast<std::size_t>(r)];
        }
    }
    return sum / static_cast<double>(across * across);
}

RegionMap MapRegions(const Plan& plan, const mesh::ImageRgba16& id, const surface::Surface& surface, std::int32_t material) {
    RegionMap out;
    out.size = id.width;
    const std::size_t texels = std::size_t{id.width} * id.height;
    surface::Texels known;
    known.size = id.width;
    known.triangle.resize(texels);
    surface::ForRanges(texels, [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) known.triangle[i] = RegionWith(plan, ColourAt(id, i));
    });
    const std::vector<std::uint32_t> nearest = surface::NearestTexels(known, std::max(id.width / kReach, 4u));
    out.region.assign(texels, -1);
    for (std::size_t i = 0; i < texels; ++i) {
        if (nearest[i] != surface::kNoTexel) out.region[i] = static_cast<std::int16_t>(known.triangle[nearest[i]]);
    }

    // The surface of each region: a triangle shares its area among the texels it covers.
    const surface::Texels shown = surface::Rasterize(surface, material, id.width);
    std::vector<double> each(surface.triangles.size());
    for (const std::uint32_t texel : shown.covered) each[static_cast<std::size_t>(shown.triangle[texel])] += 1.0;
    for (std::size_t t = 0; t < each.size(); ++t) {
        if (each[t] == 0.0) continue;
        const auto p = surface.Corners(t);
        each[t] = Length(Cross(p[1] - p[0], p[2] - p[0])) / 2.0 / each[t];
    }
    out.area_cm2.assign(plan.regions.size(), 0.0);
    std::map<Colour, double> strangers;
    double all = 0.0;
    for (const std::uint32_t texel : shown.covered) {
        const double area = each[static_cast<std::size_t>(shown.triangle[texel])];
        all += area;
        if (known.triangle[texel] < 0) strangers[ColourAt(id, texel)] += area;
        if (out.region[texel] >= 0) out.area_cm2[static_cast<std::size_t>(out.region[texel])] += area;
    }
    RefuseStrangers(strangers, all);
    return out;
}

exporter::PngImage Weights(const Plan& plan, const RegionMap& map, const std::vector<std::size_t>& tiles, std::uint32_t side) {
    std::vector<std::vector<double>> value(tiles.size(), std::vector<double>(plan.regions.size(), 0.0));
    for (std::size_t k = 0; k < tiles.size(); ++k) {
        for (std::size_t r = 0; r < plan.regions.size(); ++r) {
            if (plan.regions[r].tile == tiles[k]) value[k][r] = plan.regions[r].amount;
        }
    }
    exporter::PngImage out;
    out.width = out.height = side;
    out.channels = 4;
    out.bitDepth = 8;
    out.samples.assign(std::size_t{side} * side * 4, 0);
    surface::ForRanges(std::size_t{side} * side, [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            surface::Sample weight{};
            for (std::size_t k = 0; k < tiles.size(); ++k) {
                weight[k] = map.Mean(value[k], side, static_cast<std::uint32_t>(i % side), static_cast<std::uint32_t>(i / side));
            }
            surface::Put(out, i, weight);
            // Several halves rounded up are more than the whole: the one that gained the most gives it back.
            std::uint16_t* const code = out.samples.data() + i * 4;
            while (code[0] + code[1] + code[2] + code[3] > 255) {
                std::size_t most = 0;
                for (std::size_t k = 1; k < 4; ++k) {
                    if (code[k] - weight[k] * 255.0 > code[most] - weight[most] * 255.0) most = k;
                }
                --code[most];
            }
        }
    });
    return out;
}

}  // namespace uzp::detail
