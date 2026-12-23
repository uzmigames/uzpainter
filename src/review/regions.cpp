#include "review/regions.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <map>
#include <optional>
#include <stdexcept>
#include <unordered_map>

#include "evaluator/parallel.h"
#include "uzp_core/types/errors.h"

namespace uzp::review {

namespace {

using core::json::Array;
using core::json::Object;

constexpr int kSameRegion = 30;

std::uint8_t Byte(std::uint16_t sample) { return static_cast<std::uint8_t>(sample >> 8); }
Rgb ColourAt(const mesh::ImageRgba16& image, std::size_t texel) {
    return {Byte(image.rgba[4 * texel]), Byte(image.rgba[4 * texel + 1]), Byte(image.rgba[4 * texel + 2])};
}
int Apart(Rgb a, Rgb b) { return std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]); }
std::uint32_t Key(Rgb c) { return std::uint32_t{c[0]} << 16 | std::uint32_t{c[1]} << 8 | c[2]; }

/// The region of each colour, looked for once.
class RegionOf {
public:
    explicit RegionOf(const std::vector<Region>& regions) : m_regions(regions) {}
    int operator()(Rgb colour) {
        const auto [found, added] = m_known.try_emplace(Key(colour), -1);
        if (added) {
            int nearest = kSameRegion;
            for (std::size_t r = 0; r < m_regions.size(); ++r) {
                const int apart = Apart(colour, m_regions[r].colour);
                if (apart < nearest) {
                    nearest = apart;
                    found->second = static_cast<int>(r);
                }
            }
        }
        return found->second;
    }

private:
    const std::vector<Region>& m_regions;
    std::unordered_map<std::uint32_t, int> m_known;
};

/// The values of a region from 0 to 1, in 4,096 steps.
class Values {
public:
    void Add(double value) {
        if (m_bins.empty()) m_bins.resize(kSteps + 1);
        ++m_bins[static_cast<std::size_t>(std::lround(std::clamp(value, 0.0, 1.0) * kSteps))];
        ++m_count;
    }
    [[nodiscard]] std::uint64_t Count() const { return m_count; }
    /// The value below which `share` of them are.
    [[nodiscard]] double At(double share) const {
        const auto rank = static_cast<std::uint64_t>(share * static_cast<double>(m_count - 1));
        std::uint64_t seen = 0;
        for (std::size_t i = 0; i < m_bins.size(); ++i) {
            seen += m_bins[i];
            if (seen > rank) return std::round(static_cast<double>(i) / kSteps * 1000.0) / 1000.0;
        }
        return 1.0;
    }
    /// The share of them over `limit`.
    [[nodiscard]] double Over(double limit) const {
        std::uint64_t over = 0;
        for (std::size_t i = static_cast<std::size_t>(limit * kSteps) + 1; i < m_bins.size(); ++i) over += m_bins[i];
        return std::round(static_cast<double>(over) / static_cast<double>(m_count) * 10000.0) / 10000.0;
    }
    [[nodiscard]] Object Percentiles(std::initializer_list<int> which) const {
        Object out;
        for (const int p : which) out["p" + std::to_string(p)] = At(p / 100.0);
        return out;
    }

private:
    static constexpr double kSteps = 4096.0;
    std::vector<std::uint64_t> m_bins;
    std::uint64_t m_count = 0;
};

enum Channel : std::size_t { red, green, blue, value, saturation, roughness, metallic, glow, opacity, kChannels };

}  // namespace

std::string HoldsOf(const std::string& name) {
    std::string stem = name.substr(0, name.rfind('.'));
    stem = stem.substr(stem.find_last_of("_- ") + 1);
    for (char& c : stem) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return stem;
}

std::vector<std::int16_t> LabelsOf(const std::vector<Region>& regions, const mesh::ImageRgba16& id, std::uint32_t width, std::uint32_t height,
                                   const Islands* islands) {
    const auto under = [](std::size_t at, std::uint32_t size, std::uint32_t of) { return (2 * at + 1) * of / (2 * std::size_t{size}); };
    std::vector<std::int16_t> out(std::size_t{width} * height);
    evaluator::ForEachRange(height, [&](std::size_t first, std::size_t last) {
        RegionOf region_of(regions);
        for (std::size_t y = first; y < last; ++y) {
            const std::size_t row = under(y, height, id.height) * id.width;
            const std::uint8_t* covered = islands ? &islands->covered[under(y, height, islands->height) * islands->width] : nullptr;
            for (std::size_t x = 0; x < width; ++x) {
                const bool counts = covered == nullptr || covered[under(x, width, islands->width)] != 0;
                out[y * width + x] = counts ? static_cast<std::int16_t>(region_of(ColourAt(id, row + under(x, width, id.width)))) : std::int16_t{-1};
            }
        }
    });
    return out;
}

Rgb ParseColour(std::string_view text) {
    std::uint32_t code = 0;
    const bool shaped = text.size() == 7 && text[0] == '#';
    const auto [end, error] = shaped ? std::from_chars(text.data() + 1, text.data() + 7, code, 16) : std::from_chars_result{text.data(), std::errc::invalid_argument};
    if (error != std::errc{} || end != text.data() + 7) throw core::ValueError("'" + std::string(text) + "' is not a colour like #C8141E");
    return {static_cast<std::uint8_t>(code >> 16), static_cast<std::uint8_t>(code >> 8 & 255), static_cast<std::uint8_t>(code & 255)};
}

std::string ColourName(Rgb colour) {
    static constexpr char kDigits[] = "0123456789ABCDEF";
    std::string out = "#";
    for (const std::uint8_t c : colour) {
        out += kDigits[c >> 4];
        out += kDigits[c & 15];
    }
    return out;
}

std::vector<Region> RegionsOf(const mesh::ImageRgba16& id, std::vector<Region> named) {
    std::unordered_map<std::uint32_t, std::uint64_t> counts;
    const std::size_t texels = std::size_t{id.width} * id.height;
    for (std::size_t i = 0; i < texels; ++i) ++counts[Key(ColourAt(id, i))];
    std::vector<std::pair<std::uint64_t, std::uint32_t>> colours;
    for (const auto& [key, count] : counts) colours.emplace_back(count, key);
    std::ranges::sort(colours, [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    const auto colour_of = [](std::uint32_t key) {
        return Rgb{static_cast<std::uint8_t>(key >> 16), static_cast<std::uint8_t>(key >> 8 & 255), static_cast<std::uint8_t>(key & 255)};
    };
    if (named.empty()) {
        for (const auto& [count, key] : colours) {
            const Rgb colour = colour_of(key);
            if (count * 5000 < texels || Apart(colour, {}) < kSameRegion) continue;
            if (std::ranges::none_of(named, [&](const Region& r) { return Apart(r.colour, colour) < kSameRegion; })) named.push_back({ColourName(colour), colour});
        }
    }
    RegionOf region_of(named);
    for (const auto& [count, key] : colours) {
        const int region = region_of(colour_of(key));
        if (region >= 0) named[static_cast<std::size_t>(region)].texels += count;
    }
    return named;
}

core::json::Array MeasureRegions(const std::vector<Region>& regions, const mesh::ImageRgba16& id, const std::vector<ReviewedMap>& maps,
                                 const Islands* islands) {
    std::vector<std::array<Values, kChannels>> measured(regions.size());
    for (const ReviewedMap& map : maps) {
        const std::string holds = HoldsOf(map.name);
        const bool base = holds == "basecolor", orm = holds == "orm" || holds == "occlusionroughnessmetallic";
        const bool rough = holds == "roughness", metal = holds == "metallic", light = holds == "emissive", clear = holds == "opacity";
        if (!base && !orm && !rough && !metal && !light && !clear) continue;
        const std::vector<std::int16_t> labels = LabelsOf(regions, id, map.image.width, map.image.height, islands);
        for (std::size_t i = 0; i < labels.size(); ++i) {
            if (labels[i] < 0) continue;
            const std::uint16_t* t = map.image.rgba.data() + 4 * i;
            const double r = t[0] / 65535.0, g = t[1] / 65535.0, b = t[2] / 65535.0, high = std::max({r, g, b}), low = std::min({r, g, b});
            std::array<Values, kChannels>& to = measured[static_cast<std::size_t>(labels[i])];
            if (base) {
                to[red].Add(r);
                to[green].Add(g);
                to[blue].Add(b);
                to[value].Add(high);
                to[saturation].Add(high > 0.0 ? (high - low) / high : 0.0);
            }
            if (orm) {
                to[roughness].Add(g);
                to[metallic].Add(b);
            }
            if (rough) to[roughness].Add(r);
            if (metal) to[metallic].Add(r);
            if (light) to[glow].Add(high);
            if (clear) to[opacity].Add(r);
        }
    }
    Array out;
    for (std::size_t i = 0; i < regions.size(); ++i) {
        const std::array<Values, kChannels>& m = measured[i];
        Object region{{"name", regions[i].name},
                      {"id", ColourName(regions[i].colour)},
                      {"texels", static_cast<std::int64_t>(regions[i].texels)},
                      {"share", std::round(static_cast<double>(regions[i].texels) / (static_cast<double>(id.width) * id.height) * 1e4) / 1e4}};
        if (m[value].Count() > 0) {
            const auto code = [&](Channel c) { return static_cast<std::uint8_t>(std::lround(m[c].At(0.5) * 255.0)); };
            region["colour"] = ColourName({code(red), code(green), code(blue)});
            region["value"] = m[value].Percentiles({5, 50, 95});
            region["saturation"] = m[saturation].Percentiles({50, 90});
        }
        if (m[roughness].Count() > 0) {
            region["roughness"] = m[roughness].Percentiles({10, 50, 90});
            region["wet"] = std::round((1.0 - m[roughness].Over(0.25)) * 1e4) / 1e4;
        }
        if (m[metallic].Count() > 0) region["metallic"] = m[metallic].Percentiles({50, 99});
        if (m[glow].Count() > 0) region["glow"] = Object{{"share", m[glow].Over(8.0 / 255.0)}, {"p99", m[glow].At(0.99)}};
        if (m[opacity].Count() > 0) region["cut_out"] = std::round((1.0 - m[opacity].Over(0.5)) * 1e4) / 1e4;
        out.push_back(std::move(region));
    }
    return out;
}

core::json::Object CompareMaps(const std::vector<Region>& regions, const mesh::ImageRgba16& id, const Islands* islands,
                               const mesh::ImageRgba16& before, const mesh::ImageRgba16& after) {
    if (before.width != after.width || before.height != after.height) throw core::ValueError("the maps to compare have two sizes");
    struct Change {
        std::uint64_t texels = 0, changed = 0, over_2 = 0, sum = 0;
        int most = 0;
    };
    std::vector<Change> changes(regions.size() + 1);  // the last one: the texels of no region
    const std::vector<std::int16_t> labels = LabelsOf(regions, id, after.width, after.height, islands);
    for (std::size_t i = 0; i < labels.size(); ++i) {
        int apart = 0;
        for (std::size_t c = 4 * i; c < 4 * i + 4; ++c) apart = std::max(apart, std::abs(int{before.rgba[c]} - int{after.rgba[c]}));
        Change& to = changes[labels[i] < 0 ? regions.size() : static_cast<std::size_t>(labels[i])];
        ++to.texels;
        to.changed += apart > 0 ? 1 : 0;
        to.over_2 += apart > 2 * 257 ? 1 : 0;
        to.sum += static_cast<std::uint64_t>(apart);
        to.most = std::max(to.most, apart);
    }
    const auto codes = [](double v) { return std::round(v / 257.0 * 1e3) / 1e3; };
    const auto share = [](std::uint64_t part, std::uint64_t whole) { return whole > 0 ? static_cast<double>(part) / static_cast<double>(whole) : 0.0; };
    const auto entry = [&](const Change& c) {
        const auto part = [&](std::uint64_t texels) { return std::round(share(texels, c.texels) * 1e6) / 1e6; };
        return Object{{"changed", part(c.changed)}, {"over_2", part(c.over_2)}, {"mean", codes(share(c.sum, c.texels))}, {"most", codes(c.most)}};
    };
    Array named;
    std::uint64_t changed = 0;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        changed += changes[i].changed;
        if (i == regions.size() || changes[i].changed == 0) continue;
        Object region = entry(changes[i]);
        region["name"] = regions[i].name;
        named.push_back(std::move(region));
    }
    return {{"changed", std::round(share(changed, std::uint64_t{after.width} * after.height) * 1e6) / 1e6},
            {"regions", std::move(named)},
            {"elsewhere", entry(changes.back())}};
}

}  // namespace uzp::review
