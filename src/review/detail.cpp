#include "review/detail.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>

#include "evaluator/parallel.h"

namespace uzp::review {

namespace {

using core::json::Array;
using core::json::Object;
using evaluator::ForEachRange;
using Plane = std::vector<float>;

/// The bands lie between two blurs of these widths; the first one is the map as it is.
constexpr std::array<double, 5> kTexels{0.0, 1.0, 3.0, 9.0, 27.0};
constexpr std::array<double, 5> kCentimetres{0.0, 0.1, 0.3, 1.0, 3.0};
constexpr std::size_t kBands = kTexels.size() - 1;
/// How far inside its region a texel lies to be counted, so that the neighbour's colour is not taken for detail.
constexpr std::size_t kInside = 8;
/// The bands of a narrow region measured whole; the others are wider than it.
constexpr std::size_t kNarrowBands = 2;

/// The regions at the size of a map.
struct Sheet {
    std::size_t width = 0, height = 0;
    std::vector<std::int16_t> region;     ///< -1: none
    std::vector<std::uint8_t> inside;     ///< the square around it is of its region
    std::vector<std::uint64_t> texels, counted;
};

Sheet SheetOf(const std::vector<Region>& regions, const mesh::ImageRgba16& id, std::uint32_t width, std::uint32_t height) {
    Sheet sheet{width, height, LabelsOf(regions, id, width, height), {}, {}, {}};
    const std::vector<std::int16_t>& region = sheet.region;
    // Rows first, then columns of what the rows left.
    std::vector<std::uint8_t> rows(region.size());
    ForEachRange(sheet.height, [&](std::size_t first, std::size_t last) {
        for (std::size_t y = first; y < last; ++y) {
            const std::size_t begin = y * width, end = begin + width;
            for (std::size_t at = begin; at < end;) {
                std::size_t next = at + 1;
                while (next < end && region[next] == region[at]) ++next;
                if (region[at] >= 0 && next - at > 2 * kInside) std::fill(&rows[at + kInside], &rows[next - kInside - 1] + 1, std::uint8_t{1});
                at = next;
            }
        }
    });
    sheet.inside.resize(region.size());
    ForEachRange(sheet.width, [&](std::size_t first, std::size_t last) {
        for (std::size_t x = first; x < last; ++x) {
            for (std::size_t y = 0; y < height;) {
                std::size_t next = y + 1;
                const std::size_t at = y * width + x;
                if (rows[at] != 0) {
                    while (next < height && rows[next * width + x] != 0 && region[next * width + x] == region[at]) ++next;
                    for (std::size_t in = y + kInside; in + kInside < next; ++in) sheet.inside[in * width + x] = 1;
                }
                y = next;
            }
        }
    });
    sheet.texels.resize(regions.size());
    sheet.counted.resize(regions.size());
    for (std::size_t t = 0; t < region.size(); ++t) {
        if (region[t] < 0) continue;
        ++sheet.texels[static_cast<std::size_t>(region[t])];
        sheet.counted[static_cast<std::size_t>(region[t])] += sheet.inside[t];
    }
    return sheet;
}

/// `in` blurred by a Gaussian of `sigma` texels, cut at 4 sigma and mirrored at the borders of the sheet.
Plane Blurred(const Plane& in, std::size_t width, std::size_t height, double sigma) {
    const auto radius = static_cast<std::ptrdiff_t>((std::lround(8.0 * sigma + 1.0) | 1) / 2);
    std::vector<float> weights(static_cast<std::size_t>(radius) + 1);
    double sum = 0.0;
    for (std::ptrdiff_t k = -radius; k <= radius; ++k) sum += std::exp(-0.5 * static_cast<double>(k * k) / (sigma * sigma));
    for (std::ptrdiff_t k = 0; k <= radius; ++k) {
        weights[static_cast<std::size_t>(k)] = static_cast<float>(std::exp(-0.5 * static_cast<double>(k * k) / (sigma * sigma)) / sum);
    }
    const auto mirrored = [](std::ptrdiff_t i, std::ptrdiff_t size) {
        while (size > 1 && (i < 0 || i >= size)) i = i < 0 ? -i : 2 * (size - 1) - i;
        return size > 1 ? i : 0;
    };
    const auto columns = static_cast<std::ptrdiff_t>(width), rows = static_cast<std::ptrdiff_t>(height);
    Plane across(in.size()), out(in.size());
    ForEachRange(height, [&](std::size_t first, std::size_t last) {
        std::vector<float> line(width + 2 * static_cast<std::size_t>(radius));
        for (std::size_t y = first; y < last; ++y) {
            for (std::ptrdiff_t x = -radius; x < columns + radius; ++x) line[static_cast<std::size_t>(x + radius)] = in[y * width + static_cast<std::size_t>(mirrored(x, columns))];
            const float* middle = line.data() + radius;
            float* to = &across[y * width];
            for (std::ptrdiff_t x = 0; x < columns; ++x) to[x] = weights[0] * middle[x];
            for (std::ptrdiff_t k = 1; k <= radius; ++k) {
                const float weight = weights[static_cast<std::size_t>(k)];
                for (std::ptrdiff_t x = 0; x < columns; ++x) to[x] += weight * (middle[x - k] + middle[x + k]);
            }
        }
    });
    ForEachRange(height, [&](std::size_t first, std::size_t last) {
        for (std::size_t row = first; row < last; ++row) {
            const auto y = static_cast<std::ptrdiff_t>(row);
            const auto line = [&](std::ptrdiff_t at) { return &across[static_cast<std::size_t>(mirrored(at, rows)) * width]; };
            float* to = &out[row * width];
            const float* middle = line(y);
            for (std::size_t x = 0; x < width; ++x) to[x] = weights[0] * middle[x];
            for (std::ptrdiff_t k = 1; k <= radius; ++k) {
                const float weight = weights[static_cast<std::size_t>(k)];
                const float *above = line(y - k), *below = line(y + k);
                for (std::size_t x = 0; x < width; ++x) to[x] += weight * (above[x] + below[x]);
            }
        }
    });
    return out;
}

/// Per region, the sum of `value(t)` squared over its texels, or only those inside: the same on any number of threads.
template <class ValueAt>
std::vector<double> Squares(const Sheet& sheet, bool inside, const ValueAt& value) {
    const std::size_t regions = sheet.texels.size();
    std::vector<double> rows(sheet.height * regions);
    ForEachRange(sheet.height, [&](std::size_t first, std::size_t last) {
        for (std::size_t y = first; y < last; ++y) {
            for (std::size_t t = y * sheet.width; t < (y + 1) * sheet.width; ++t) {
                if (sheet.region[t] < 0 || (inside && sheet.inside[t] == 0)) continue;
                const double v = value(t);
                rows[y * regions + static_cast<std::size_t>(sheet.region[t])] += v * v;
            }
        }
    });
    std::vector<double> out(regions);
    for (std::size_t i = 0; i < rows.size(); ++i) out[i % regions] += rows[i];
    return out;
}

/// The sums of squares of one measure: `[band][region]`, empty for a band that was not measured.
using Bands = std::vector<std::vector<double>>;
void Add(Bands& to, std::size_t band, const std::vector<double>& squares) {
    if (to[band].empty()) to[band].resize(squares.size());
    for (std::size_t r = 0; r < squares.size(); ++r) to[band][r] += squares[r];
}

/// The bands between blurs of `sigmas` texels. One is left out when it is finer than half a texel or its blur reaches
/// over the whole sheet.
void AddBands(const Sheet& sheet, const Plane& plane, const std::array<double, 5>& sigmas, Bands& to) {
    Plane finer;  // empty: the map itself
    for (std::size_t band = 0; band < kBands; ++band) {
        const double sigma = sigmas[band + 1];
        if (4.0 * sigma > static_cast<double>(std::min(sheet.width, sheet.height))) return;
        if (sigma < 0.5) continue;
        if (finer.empty() && sigmas[band] > 0.0) finer = Blurred(plane, sheet.width, sheet.height, sigmas[band]);
        Plane broader = Blurred(plane, sheet.width, sheet.height, sigma);
        const Plane& from = finer.empty() ? plane : finer;
        Add(to, band, Squares(sheet, true, [&](std::size_t t) { return double{from[t]} - double{broader[t]}; }));
        finer = std::move(broader);
    }
}

/// The regions of which less than half of the texels lie inside.
std::vector<std::size_t> NarrowOnes(const Sheet& sheet) {
    std::vector<std::size_t> out;
    for (std::size_t r = 0; r < sheet.texels.size(); ++r) {
        if (sheet.texels[r] > 0 && 2 * sheet.counted[r] < sheet.texels[r]) out.push_back(r);
    }
    return out;
}

/// The finest bands over all the texels of a narrow region, each blur reading only the region's own texels.
void AddWhole(const Sheet& sheet, const std::vector<Plane>& planes, std::size_t region, Bands& to) {
    Sheet only{sheet.width, sheet.height, sheet.region, {}, sheet.texels, {}};
    Plane of(sheet.region.size());
    for (std::size_t t = 0; t < of.size(); ++t) {
        of[t] = sheet.region[t] == static_cast<std::int16_t>(region) ? 1.0f : 0.0f;
        if (of[t] == 0.0f) only.region[t] = -1;
    }
    std::array<Plane, kNarrowBands> cover;
    for (std::size_t band = 0; band < kNarrowBands; ++band) cover[band] = Blurred(of, sheet.width, sheet.height, kTexels[band + 1]);
    for (const Plane& plane : planes) {
        Plane kept(plane.size());
        for (std::size_t t = 0; t < kept.size(); ++t) kept[t] = plane[t] * of[t];
        Plane finer = kept;
        for (std::size_t band = 0; band < kNarrowBands; ++band) {
            Plane broader = Blurred(kept, sheet.width, sheet.height, kTexels[band + 1]);
            for (std::size_t t = 0; t < kept.size(); ++t) broader[t] = of[t] != 0.0f ? broader[t] / cover[band][t] : 0.0f;
            Add(to, band, Squares(only, false, [&](std::size_t t) { return double{finer[t]} - double{broader[t]}; }));
            finer = std::move(broader);
        }
    }
}

double Rounded(double v) { return std::round(v * 1e3) / 1e3; }

/// The roots of the means of `region`; null for a band that was not measured.
Array Roots(const Bands& bands, std::size_t count, std::size_t region, std::uint64_t texels) {
    Array out;
    for (std::size_t band = 0; band < count; ++band) {
        if (bands[band].empty() || texels == 0) out.emplace_back(nullptr);
        else out.emplace_back(Rounded(std::sqrt(bands[band][region] / static_cast<double>(texels))));
    }
    return out;
}

/// The lightness L*, from 0 to 100, of a colour stored as sRGB.
class Lightness {
public:
    Lightness() : m_linear(65536) {
        for (std::size_t i = 0; i < m_linear.size(); ++i) {
            const double c = static_cast<double>(i) / 65535.0;
            m_linear[i] = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
        }
    }
    float operator()(const std::uint16_t* rgb) const {
        const double y = 0.212671 * m_linear[rgb[0]] + 0.715160 * m_linear[rgb[1]] + 0.072169 * m_linear[rgb[2]];
        return static_cast<float>(y > 0.008856 ? 116.0 * std::cbrt(y) - 16.0 : 903.3 * y);
    }

private:
    std::vector<double> m_linear;
};

/// What a map says, by the name of the measure; empty for a map without detail to measure. Roughness and slope in hundredths.
std::pair<std::string, std::vector<Plane>> PlanesOf(const ReviewedMap& map) {
    const std::string holds = HoldsOf(map.name);
    const std::vector<std::uint16_t>& rgba = map.image.rgba;
    const auto plane = [&](const std::function<float(const std::uint16_t*)>& at) {
        Plane out(rgba.size() / 4);
        ForEachRange(out.size(), [&](std::size_t first, std::size_t last) {
            for (std::size_t t = first; t < last; ++t) out[t] = at(&rgba[4 * t]);
        });
        return out;
    };
    if (holds == "basecolor") return {"lightness", {plane(Lightness())}};
    if (holds == "roughness") return {"roughness", {plane([](const std::uint16_t* t) { return static_cast<float>(t[0] / 655.35); })}};
    if (holds == "orm" || holds == "occlusionroughnessmetallic") {
        return {"roughness", {plane([](const std::uint16_t* t) { return static_cast<float>(t[1] / 655.35); })}};
    }
    if (holds != "normal") return {};
    const auto slope = [&](std::size_t axis) {
        return plane([axis](const std::uint16_t* t) {
            const auto of = [t](std::size_t c) { return t[c] / 65535.0 * 2.0 - 1.0; };
            return static_cast<float>(100.0 * of(axis) / std::max(of(2), 0.05));
        });
    };
    return {"normal", {slope(0), slope(1)}};
}

}  // namespace

SurfaceScale SurfaceScaleOf(const mesh::TexturingMesh& mesh, const std::string& material, const std::vector<Region>& regions,
                            const mesh::ImageRgba16& id) {
    using Vector = std::array<double, 3>;
    const std::vector<std::int16_t> labels = LabelsOf(regions, id, id.width, id.height);
    std::vector<double> surface(regions.size() + 1), square(regions.size() + 1);  // the last one: the whole set
    for (const mesh::Object& object : mesh.objects) {
        const mesh::Matrix4& m = object.transform;
        for (const mesh::Triangle& triangle : object.triangles) {
            const auto corner = [&](std::size_t k) -> const mesh::Corner& { return mesh.corners[triangle.corners[k]]; };
            if (mesh.materials[corner(0).material].name != material) continue;
            const auto edge = [&](std::size_t k) {
                const mesh::Float3 &a = mesh.positions[corner(0).position], &b = mesh.positions[corner(k).position];
                const Vector d{double{b.x} - a.x, double{b.y} - a.y, double{b.z} - a.z};
                Vector out{};
                for (std::size_t r = 0; r < 3; ++r) out[r] = m[r] * d[0] + m[4 + r] * d[1] + m[8 + r] * d[2];
                return out;
            };
            const Vector a = edge(1), b = edge(2);
            const double area = std::hypot(a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]) / 2.0;
            const mesh::Float2 p = corner(0).uv0, q = corner(1).uv0, s = corner(2).uv0;
            const double on = std::abs((double{q.u} - p.u) * (double{s.v} - p.v) - (double{q.v} - p.v) * (double{s.u} - p.u)) / 2.0;
            const auto texel = [](double middle, std::uint32_t size) {
                return std::min(static_cast<std::size_t>((middle - std::floor(middle)) * size), std::size_t{size} - 1);
            };
            const std::size_t x = texel((double{p.u} + q.u + s.u) / 3.0, id.width), y = texel(1.0 - (double{p.v} + q.v + s.v) / 3.0, id.height);
            const std::int16_t region = labels[y * id.width + x];
            const auto add = [&](std::size_t to) {
                surface[to] += area;
                square[to] += on;
            };
            add(regions.size());
            if (region >= 0) add(static_cast<std::size_t>(region));
        }
    }
    const auto side = [&](std::size_t i) { return square[i] > 0.0 ? std::sqrt(surface[i] / square[i]) * mesh.units.scale_to_internal : 0.0; };
    SurfaceScale out{side(regions.size()), {}};
    for (std::size_t i = 0; i < regions.size(); ++i) out.regions.push_back(side(i));
    return out;
}

void MeasureDetail(const std::vector<Region>& regions, const mesh::ImageRgba16& id, const std::vector<ReviewedMap>& maps,
                   const std::optional<SurfaceScale>& scale, Array& measured) {
    if (regions.empty()) return;
    std::map<std::pair<std::uint32_t, std::uint32_t>, Sheet> sheets;
    std::vector<Object> details(regions.size()), wholes(regions.size()), centimetres(regions.size());
    for (const ReviewedMap& map : maps) {
        const auto [name, planes] = PlanesOf(map);
        if (planes.empty()) continue;
        const std::pair size{map.image.width, map.image.height};
        auto found = sheets.find(size);
        if (found == sheets.end()) found = sheets.emplace(size, SheetOf(regions, id, size.first, size.second)).first;
        const Sheet& sheet = found->second;
        Bands texels(kBands), whole(kNarrowBands), cm(kBands);
        for (const Plane& plane : planes) {
            AddBands(sheet, plane, kTexels, texels);
            if (!scale || !(scale->set > 0.0)) continue;
            std::array<double, 5> sigmas = kCentimetres;
            for (double& sigma : sigmas) sigma *= static_cast<double>(sheet.width) / scale->set;
            AddBands(sheet, plane, sigmas, cm);
        }
        const std::vector<std::size_t> narrow = NarrowOnes(sheet);
        for (const std::size_t region : narrow) AddWhole(sheet, planes, region, whole);
        for (std::size_t r = 0; r < regions.size(); ++r) {
            details[r]["texels"] = sheet.counted[r];
            details[r][name] = Roots(texels, kBands, r, sheet.counted[r]);
            if (scale && scale->set > 0.0) centimetres[r][name] = Roots(cm, kBands, r, sheet.counted[r]);
            if (std::ranges::find(narrow, r) != narrow.end()) wholes[r][name] = Roots(whole, kNarrowBands, r, sheet.texels[r]);
            if (scale && scale->regions[r] > 0.0) details[r]["texel_cm"] = std::round(scale->regions[r] / static_cast<double>(sheet.width) * 1e4) / 1e4;
        }
    }
    for (std::size_t r = 0; r < regions.size(); ++r) {
        if (details[r].empty()) continue;
        if (!centimetres[r].empty()) details[r]["cm"] = std::move(centimetres[r]);
        if (!wholes[r].empty()) details[r]["whole"] = std::move(wholes[r]);
        std::get<Object>(measured[r].data)["detail"] = std::move(details[r]);
    }
}

}  // namespace uzp::review
