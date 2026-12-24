#include "surface/ids.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <numeric>
#include <unordered_map>
#include <utility>

#include "export/png_writer.h"
#include "surface/nearest.h"
#include "uv/files.h"

namespace uzp::surface {

namespace {

using core::json::Array;
using core::json::Object;
using core::json::Value;

constexpr std::uint8_t kNone = 255;
constexpr std::size_t kMostListed = 200;       // patches of a colour in the report
constexpr double kNearLabel = 3.0;             // centimetres from a texel to the high face it is labelled by
constexpr double kSameWay = 0.3;               // of the cosine between their normals

std::string Hex(const std::array<std::uint8_t, 3>& colour) {
    constexpr const char* kDigits = "0123456789abcdef";
    std::string out = "#";
    for (const std::uint8_t c : colour) out += {kDigits[c >> 4], kDigits[c & 15]};
    return out;
}

std::uint32_t RootOf(std::vector<std::uint32_t>& of, std::uint32_t i) {
    while (of[i] != i) i = of[i] = of[of[i]];
    return i;
}
void Join(std::vector<std::uint32_t>& of, std::uint32_t a, std::uint32_t b) {
    a = RootOf(of, a), b = RootOf(of, b);
    of[std::max(a, b)] = std::min(a, b);
}

/// The sheet as a surface: which texels are neighbours on the mesh.
class Sheet {
public:
    Sheet(const Surface& surface, std::int32_t material, std::uint32_t size) : m_surface(surface), m_texels(Rasterize(surface, material, size)) {
        m_place.assign(m_texels.triangle.size(), kNoTexel);
        for (std::uint32_t i = 0; i < m_texels.covered.size(); ++i) m_place[m_texels.covered[i]] = i;
        FindIslands(material);
        FindSeams();
        const double texel = 1.0 / (static_cast<double>(size) * size);
        m_area.resize(surface.triangles.size(), 0.0);
        for (std::size_t t = 0; t < m_area.size(); ++t) {
            const std::array<Vec3, 3> p = surface.Corners(t);
            const auto& uv = surface.uv[t];
            const double sheet = std::abs((double{uv[1].u} - uv[0].u) * (double{uv[2].v} - uv[0].v) - (double{uv[2].u} - uv[0].u) * (double{uv[1].v} - uv[0].v));
            if (sheet > 0.0) m_area[t] = Length(Cross(p[1] - p[0], p[2] - p[0])) / sheet * texel;
        }
    }

    [[nodiscard]] const Texels& All() const { return m_texels; }
    [[nodiscard]] std::size_t Count() const { return m_texels.covered.size(); }
    [[nodiscard]] std::size_t Triangle(std::size_t i) const { return static_cast<std::size_t>(m_texels.triangle[m_texels.covered[i]]); }
    /// Square centimetres of the surface under the texel.
    [[nodiscard]] double Area(std::size_t i) const { return m_area[Triangle(i)]; }
    [[nodiscard]] std::uint32_t Island(std::size_t i) const { return m_island[Triangle(i)]; }
    /// The texel (dx, dy) away in the sheet, when it is of the same island.
    [[nodiscard]] std::uint32_t Beside(std::size_t i, int dx, int dy) const {
        const std::int64_t size = m_texels.size, at = m_texels.covered[i], x = at % size + dx, y = at / size + dy;
        if (x < 0 || y < 0 || x >= size || y >= size) return kNoTexel;
        const std::uint32_t other = m_place[static_cast<std::size_t>(y * size + x)];
        return other != kNoTexel && Island(other) == Island(i) ? other : kNoTexel;
    }
    /// The texels that meet over a UV seam.
    [[nodiscard]] const std::vector<std::pair<std::uint32_t, std::uint32_t>>& Seams() const { return m_seams; }
    [[nodiscard]] Vec3 Place(std::size_t i) const { return Blend(m_surface.Corners(Triangle(i)), m_texels.Weights(m_surface, m_texels.covered[i])); }

private:
    struct Side {
        std::size_t triangle;
        mesh::Float2 low, high;  ///< the UVs at the edge's lower and higher point
    };

    void FindIslands(std::int32_t material) {
        const std::size_t count = m_surface.triangles.size();
        std::vector<std::uint32_t> of(count);
        std::iota(of.begin(), of.end(), 0u);
        m_edges.reserve(count * 2);
        for (std::size_t t = 0; t < count; ++t) {
            if (m_surface.material[t] != material) continue;
            for (std::size_t k = 0; k < 3; ++k) {
                std::size_t a = k, b = (k + 1) % 3;
                if (m_surface.triangles[t][a] > m_surface.triangles[t][b]) std::swap(a, b);
                const auto low = static_cast<std::uint32_t>(m_surface.triangles[t][a]), high = static_cast<std::uint32_t>(m_surface.triangles[t][b]);
                m_edges[(std::uint64_t{low} << 32) | high].push_back({t, m_surface.uv[t][a], m_surface.uv[t][b]});
            }
        }
        for (const auto& [edge, sides] : m_edges) {
            for (std::size_t i = 1; i < sides.size(); ++i) {
                for (std::size_t j = 0; j < i; ++j) {
                    if (Same(sides[i], sides[j])) Join(of, static_cast<std::uint32_t>(sides[i].triangle), static_cast<std::uint32_t>(sides[j].triangle));
                }
            }
        }
        m_island.resize(count);
        for (std::uint32_t t = 0; t < count; ++t) m_island[t] = RootOf(of, t);
    }
    static bool Same(const Side& a, const Side& b) { return a.low.u == b.low.u && a.low.v == b.low.v && a.high.u == b.high.u && a.high.v == b.high.v; }

    /// The covered texel of the triangle's island nearest to a place of its edge.
    [[nodiscard]] std::uint32_t Near(const Side& side, double t) const {
        const double size = m_texels.size;
        const double x = (side.low.u + (double{side.high.u} - side.low.u) * t) * size, y = (1.0 - (side.low.v + (double{side.high.v} - side.low.v) * t)) * size;
        const auto column = static_cast<std::int64_t>(std::floor(x)), row = static_cast<std::int64_t>(std::floor(y));
        std::uint32_t best = kNoTexel;
        double nearest = kInfinity;
        for (std::int64_t r = row - 1; r <= row + 1; ++r) {
            for (std::int64_t c = column - 1; c <= column + 1; ++c) {
                if (r < 0 || c < 0 || r >= m_texels.size || c >= m_texels.size) continue;
                const std::uint32_t place = m_place[static_cast<std::size_t>(r * m_texels.size + c)];
                if (place == kNoTexel || Island(place) != m_island[side.triangle]) continue;
                const double away = std::hypot(static_cast<double>(c) + 0.5 - x, static_cast<double>(r) + 0.5 - y);
                if (away < nearest) nearest = away, best = place;
            }
        }
        return best;
    }

    void FindSeams() {
        for (const auto& [edge, sides] : m_edges) {
            for (std::size_t i = 1; i < sides.size(); ++i) {
                if (Same(sides[i], sides[0])) continue;
                const auto texels = [&](const Side& s) { return std::hypot(double{s.high.u} - s.low.u, double{s.high.v} - s.low.v) * m_texels.size; };
                const auto steps = static_cast<std::size_t>(std::ceil(2.0 * std::max(texels(sides[0]), texels(sides[i])))) + 1;
                for (std::size_t s = 0; s < steps; ++s) {
                    const double t = (static_cast<double>(s) + 0.5) / static_cast<double>(steps);
                    const std::uint32_t a = Near(sides[0], t), b = Near(sides[i], t);
                    if (a != kNoTexel && b != kNoTexel && a != b) m_seams.emplace_back(std::min(a, b), std::max(a, b));
                }
            }
        }
        m_edges.clear();
        std::ranges::sort(m_seams);
        m_seams.erase(std::unique(m_seams.begin(), m_seams.end()), m_seams.end());
    }

    static constexpr double kInfinity = std::numeric_limits<double>::infinity();

    const Surface& m_surface;
    Texels m_texels;
    std::vector<std::uint32_t> m_place;  ///< per texel of the sheet, its place in `covered`
    std::vector<std::uint32_t> m_island;  ///< per triangle
    std::vector<double> m_area;           ///< per triangle, of a texel
    std::unordered_map<std::uint64_t, std::vector<Side>> m_edges;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> m_seams;
};

/// A connected patch of one colour.
struct Patch {
    std::uint8_t colour = 0;
    double area = 0.0;
    std::uint32_t first = 0;                       ///< a texel of it
    Vec3 middle{};
    std::map<std::uint32_t, std::uint32_t> round;  ///< the patches that touch it, by the pairs of texels
};
struct Patches {
    std::vector<Patch> list;
    std::vector<std::uint32_t> of;  ///< per covered texel
};

Patches PatchesOf(const Sheet& sheet, const std::vector<std::uint8_t>& colour) {
    const std::size_t count = sheet.Count();
    std::vector<std::uint32_t> of(count);
    std::iota(of.begin(), of.end(), 0u);
    constexpr std::array<std::pair<int, int>, 4> kBefore{{{-1, 0}, {0, -1}, {-1, -1}, {1, -1}}};
    for (std::uint32_t i = 0; i < count; ++i) {
        for (const auto& [dx, dy] : kBefore) {
            const std::uint32_t other = sheet.Beside(i, dx, dy);
            if (other != kNoTexel && colour[other] == colour[i]) Join(of, i, other);
        }
    }
    for (const auto& [a, b] : sheet.Seams()) {
        if (colour[a] == colour[b]) Join(of, a, b);
    }
    Patches out;
    out.of.resize(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t root = RootOf(of, i);
        if (root == i) {  // the root is the first of its texels
            out.of[i] = static_cast<std::uint32_t>(out.list.size());
            out.list.push_back({.colour = colour[i], .first = i, .round = {}});
        }
        out.of[i] = out.of[root];
        Patch& patch = out.list[out.of[i]];
        const double area = sheet.Area(i);
        patch.area += area;
        patch.middle = patch.middle + sheet.Place(i) * area;
    }
    const auto touch = [&](std::uint32_t a, std::uint32_t b) {
        if (colour[a] == colour[b]) return;
        ++out.list[out.of[a]].round[out.of[b]];
        ++out.list[out.of[b]].round[out.of[a]];
    };
    for (std::uint32_t i = 0; i < count; ++i) {
        for (std::size_t k = 0; k < 2; ++k) {
            if (const std::uint32_t other = sheet.Beside(i, kBefore[k].first, kBefore[k].second); other != kNoTexel) touch(i, other);
        }
    }
    for (const auto& [a, b] : sheet.Seams()) touch(a, b);
    for (Patch& patch : out.list) {
        if (patch.area > 0.0) patch.middle = patch.middle * (1.0 / patch.area);
    }
    return out;
}

/// The colour of `allowed` that touches the patch most; `kNone` when none does.
std::uint8_t Round(const Patches& patches, const Patch& patch, const std::vector<char>& allowed) {
    std::map<std::uint8_t, std::uint32_t> touching;
    for (const auto& [other, pairs] : patch.round) touching[patches.list[other].colour] += pairs;
    std::uint8_t out = kNone;
    std::uint32_t most = 0;
    for (const auto& [colour, pairs] : touching) {
        if (allowed[colour] && pairs > most) most = pairs, out = colour;
    }
    return out;
}

/// Small patches of the colours of `fill` take the one of them round them, until none is left that has one. Of two that
/// touch, the smaller goes first, as together they could change places for ever.
std::size_t Fill(const Sheet& sheet, std::vector<std::uint8_t>& colour, const std::vector<char>& fill, double smallest) {
    std::size_t gone = 0;
    while (true) {
        const Patches patches = PatchesOf(sheet, colour);
        std::vector<std::uint8_t> to(patches.list.size(), kNone);
        for (std::size_t p = 0; p < to.size(); ++p) {
            const Patch& patch = patches.list[p];
            if (fill[patch.colour] && patch.area < smallest) to[p] = Round(patches, patch, fill);
        }
        std::vector<char> goes(to.size(), 0);
        std::size_t going = 0;
        for (std::uint32_t p = 0; p < to.size(); ++p) {
            const auto after = [&](const std::pair<const std::uint32_t, std::uint32_t>& other) {
                return to[other.first] != kNone && std::pair(patches.list[other.first].area, other.first) < std::pair(patches.list[p].area, p);
            };
            goes[p] = to[p] != kNone && std::ranges::none_of(patches.list[p].round, after);
            going += goes[p] ? 1 : 0;
        }
        if (going == 0) return gone;
        gone += going;
        for (std::size_t i = 0; i < colour.size(); ++i) {
            if (goes[patches.of[i]]) colour[i] = to[patches.of[i]];
        }
    }
}

/// Each texel near a border takes the colour that weighs most round it in its island, by a Gaussian of `width`
/// centimetres.
void Smooth(const Sheet& sheet, std::vector<std::uint8_t>& colour, double width) {
    const std::vector<std::uint8_t> before = colour;
    ForRanges(sheet.Count(), [&](std::size_t from, std::size_t to) {
        std::array<double, 256> weight{};
        for (std::size_t i = from; i < to; ++i) {
            const double texel = std::sqrt(sheet.Area(i));
            if (texel <= 0.0) continue;
            const double sigma = std::min(width / texel, 16.0);
            const int reach = static_cast<int>(std::ceil(2.5 * sigma));
            bool alone = true;
            for (int step = 1; step <= reach && alone; ++step) {
                for (const auto& [dx, dy] : {std::pair{step, 0}, {-step, 0}, {0, step}, {0, -step}, {step, step}, {-step, -step}, {step, -step}, {-step, step}}) {
                    const std::uint32_t other = sheet.Beside(i, dx, dy);
                    if (other != kNoTexel && before[other] != before[i]) alone = false;
                }
            }
            if (alone) continue;
            weight.fill(0.0);
            for (int dy = -reach; dy <= reach; ++dy) {
                for (int dx = -reach; dx <= reach; ++dx) {
                    const std::uint32_t other = sheet.Beside(i, dx, dy);
                    if (other != kNoTexel) weight[before[other]] += std::exp(-0.5 * (dx * dx + dy * dy) / (sigma * sigma));
                }
            }
            std::uint8_t best = before[i];
            for (std::size_t c = 0; c < weight.size(); ++c) {
                if (weight[c] > weight[best] * (1.0 + 1e-9)) best = static_cast<std::uint8_t>(c);
            }
            colour[i] = best;
        }
    });
}

/// The texels of each box take the label of the nearest face of the high that looks the same way.
Array Relabel(const IdMapInputs& inputs, const Sheet& sheet, std::vector<std::uint8_t>& colour) {
    Array report;
    if (inputs.boxes.empty()) return report;
    const Shell& high = *inputs.high;
    for (const RelabelBox& box : inputs.boxes) {
        std::vector<char> allowed(256, 0);
        for (const std::uint8_t c : box.colours) allowed[c] = 1;
        const auto inside = [&](const Vec3& p, double more) {
            return p.x >= box.box[0].x - more && p.y >= box.box[0].y - more && p.z >= box.box[0].z - more && p.x <= box.box[1].x + more &&
                   p.y <= box.box[1].y + more && p.z <= box.box[1].z + more;
        };
        std::vector<std::array<Vec3, 3>> faces;
        std::vector<Vec3> facing;
        std::vector<std::int32_t> label;
        for (std::size_t t = 0; t < high.triangles.size(); ++t) {
            std::array<Vec3, 3> p{};
            for (std::size_t k = 0; k < 3; ++k) p[k] = high.points[static_cast<std::size_t>(high.triangles[t][k])];
            if (!inside((p[0] + p[1] + p[2]) * (1.0 / 3.0), kNearLabel)) continue;
            faces.push_back(p);
            facing.push_back(Unit(Cross(p[1] - p[0], p[2] - p[0])));
            label.push_back(inputs.labels[t]);
        }
        const NearestPoint nearest(std::move(faces));
        std::vector<std::uint8_t> next = colour;
        ForRanges(sheet.Count(), [&](std::size_t from, std::size_t to) {
            for (std::size_t i = from; i < to; ++i) {
                if (!allowed[colour[i]] || nearest.Empty()) continue;
                const Vec3 place = sheet.Place(i);
                if (!inside(place, 0.0)) continue;
                const std::array<Vec3, 3> p = inputs.surface.Corners(sheet.Triangle(i));
                const Vec3 normal = Unit(Cross(p[1] - p[0], p[2] - p[0]));
                const NearestPoint::Hit hit = nearest.Find(place, kNearLabel, [&](std::int32_t t) { return Dot(facing[static_cast<std::size_t>(t)], normal) > kSameWay; });
                if (hit.triangle < 0) continue;
                const std::int32_t found = label[static_cast<std::size_t>(hit.triangle)];
                if (found >= 0 && found < 255 && allowed[static_cast<std::size_t>(found)]) next[i] = static_cast<std::uint8_t>(found);
            }
        });
        double changed = 0.0;
        for (std::size_t i = 0; i < next.size(); ++i) {
            if (next[i] != colour[i]) changed += sheet.Area(i);
        }
        colour = std::move(next);
        report.push_back(Object{{"name", box.name}, {"changed_cm2", changed}});
    }
    return report;
}

double Rounded(double v) { return std::round(v * 1e4) / 1e4 + 0.0; }

Array SmallPatches(const Sheet& sheet, const Patches& patches, const Palette& palette, double smallest, std::vector<std::uint32_t>& small) {
    std::vector<double> area(palette.names.size(), 0.0);
    std::vector<std::vector<std::uint32_t>> found(palette.names.size());
    std::vector<std::size_t> pieces(palette.names.size(), 0);
    for (std::uint32_t p = 0; p < patches.list.size(); ++p) {
        const Patch& patch = patches.list[p];
        area[patch.colour] += patch.area;
        ++pieces[patch.colour];
        if (patch.area < smallest) found[patch.colour].push_back(p), small.push_back(p);
    }
    const std::vector<char> any(256, 1);
    Array out;
    for (std::size_t c = 0; c < found.size(); ++c) {
        if (pieces[c] == 0) continue;
        std::ranges::stable_sort(found[c], [&](std::uint32_t a, std::uint32_t b) { return patches.list[a].area > patches.list[b].area; });
        double sum = 0.0;
        Array list;
        for (const std::uint32_t p : found[c]) {
            const Patch& patch = patches.list[p];
            sum += patch.area;
            if (list.size() >= kMostListed) continue;
            const std::uint32_t at = sheet.All().covered[patch.first], size = sheet.All().size;
            const std::uint8_t round = Round(patches, patch, any);
            // The place as the tables of Assets3D give it: metres, Z up, the front at -Y.
            const Vec3 m = patch.middle * 0.01;
            list.push_back(Object{{"cm2", Rounded(patch.area)},
                                  {"place", Array{Rounded(m.x), Rounded(-m.z), Rounded(m.y)}},
                                  {"texel", Array{static_cast<std::int64_t>(at % size), static_cast<std::int64_t>(at / size)}},
                                  {"round", round == kNone ? Value(nullptr) : Value(palette.names[round])}});
        }
        out.push_back(Object{{"colour", palette.names[c]},
                             {"rgb", Hex(palette.colours[c])},
                             {"cm2", Rounded(area[c])},
                             {"patches", static_cast<std::int64_t>(pieces[c])},
                             {"small", static_cast<std::int64_t>(found[c].size())},
                             {"small_cm2", Rounded(sum)},
                             {"list", std::move(list)}});
    }
    return out;
}

/// The map dimmed to a third, but for the small patches, and a white frame round what each has in an island.
std::string PatchPicture(const mesh::ImageRgba16& map, const Sheet& sheet, const Patches& patches, const std::vector<std::uint32_t>& small) {
    exporter::PngImage image{map.width, map.height, 3, 8, {}};
    image.samples.resize(std::size_t{map.width} * map.height * 3);
    std::vector<char> shown(patches.list.size(), 0), bright(map.rgba.size() / 4, 0);
    for (const std::uint32_t p : small) shown[p] = 1;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::array<std::uint32_t, 4>> frames;  // left, top, right, bottom
    for (std::size_t i = 0; i < sheet.Count(); ++i) {
        const std::uint32_t at = sheet.All().covered[i], x = at % map.width, y = at / map.width;
        if (!shown[patches.of[i]]) continue;
        bright[at] = 1;
        auto& box = frames.try_emplace({patches.of[i], sheet.Island(i)}, std::array{x, y, x, y}).first->second;
        box = {std::min(box[0], x), std::min(box[1], y), std::max(box[2], x), std::max(box[3], y)};
    }
    for (std::size_t i = 0; i < bright.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) image.samples[i * 3 + c] = static_cast<std::uint16_t>(map.rgba[i * 4 + c] / 257 / (bright[i] ? 1 : 3));
    }
    const auto put = [&](std::int64_t x, std::int64_t y) {
        if (x < 0 || y < 0 || x >= map.width || y >= map.height) return;
        for (std::size_t c = 0; c < 3; ++c) image.samples[(static_cast<std::size_t>(y) * map.width + static_cast<std::size_t>(x)) * 3 + c] = 255;
    };
    const std::int64_t margin = std::max(4u, map.width / 256), thick = std::max(1u, map.width / 2048);
    for (const auto& [of, box] : frames) {
        const std::int64_t left = box[0] - margin, top = box[1] - margin, right = box[2] + margin, bottom = box[3] + margin;
        for (std::int64_t t = 0; t < thick; ++t) {
            for (std::int64_t x = left; x <= right; ++x) put(x, top + t), put(x, bottom - t);
            for (std::int64_t y = top; y <= bottom; ++y) put(left + t, y), put(right - t, y);
        }
    }
    return exporter::EncodePng(image);
}

}  // namespace

std::uint8_t Palette::Index(const std::string& name) const {
    std::string known;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (names[i] == name || Hex(colours[i]) == name) return static_cast<std::uint8_t>(i);
        known += (i > 0 ? ", " : "") + names[i];
    }
    throw SurfaceError("the ID map has no colour " + name + "; it has " + known);
}

Palette ReadPalette(const std::optional<std::filesystem::path>& legend, const mesh::ImageRgba16& map, const Texels& texels) {
    Palette out;
    if (legend) {
        const std::string file = uv::Utf8(legend->filename());
        const auto bad = [&](const std::string& why) -> SurfaceError { return SurfaceError(file + ": " + why); };
        Value root;
        try {
            root = core::json::Parse(uv::ReadFile(*legend));
        } catch (const core::json::ParseError& e) {
            throw bad("byte " + std::to_string(e.offset()) + ": " + e.what());
        }
        const Object* object = std::get_if<Object>(&root.data);
        const auto layers = object == nullptr ? Object::const_iterator{} : object->find("layers");
        const Array* list = object == nullptr || layers == object->end() ? nullptr : std::get_if<Array>(&layers->second.data);
        if (list == nullptr || list->empty() || list->size() > 254) throw bad("a legend has a list `layers` of 1 to 254 colours");
        for (const Value& layer : *list) {
            const Object* entry = std::get_if<Object>(&layer.data);
            const auto material = entry == nullptr ? Object::const_iterator{} : entry->find("material");
            const auto rgb = entry == nullptr ? Object::const_iterator{} : entry->find("rgb");
            const std::string* name = entry == nullptr || material == entry->end() ? nullptr : std::get_if<std::string>(&material->second.data);
            const Array* codes = entry == nullptr || rgb == entry->end() ? nullptr : std::get_if<Array>(&rgb->second.data);
            std::array<std::uint8_t, 3> colour{};
            bool good = name != nullptr && codes != nullptr && codes->size() == 3;
            for (std::size_t c = 0; good && c < 3; ++c) {
                const std::int64_t* code = std::get_if<std::int64_t>(&(*codes)[c].data);
                good = code != nullptr && *code >= 0 && *code <= 255;
                if (good) colour[c] = static_cast<std::uint8_t>(*code);
            }
            if (!good) throw bad("each of `layers` has a `material` and an `rgb` of three codes from 0 to 255");
            if (std::ranges::find(out.names, *name) != out.names.end()) throw bad("two layers are called " + *name);
            out.names.push_back(*name);
            out.colours.push_back(colour);
        }
        return out;
    }
    // Without a legend, the colours that are more than the mixture along a border.
    std::map<std::array<std::uint8_t, 3>, std::size_t> shown;
    for (const std::uint32_t texel : texels.covered) {
        ++shown[{static_cast<std::uint8_t>(map.rgba[std::size_t{texel} * 4] / 257), static_cast<std::uint8_t>(map.rgba[std::size_t{texel} * 4 + 1] / 257),
                 static_cast<std::uint8_t>(map.rgba[std::size_t{texel} * 4 + 2] / 257)}];
    }
    for (const auto& [colour, count] : shown) {
        if (count * 100'000 < texels.covered.size()) continue;
        if (out.names.size() == 254) throw SurfaceError("the map has too many colours for an ID map: give its legend");
        out.names.push_back(Hex(colour));
        out.colours.push_back(colour);
    }
    return out;
}

std::vector<RelabelBox> ReadBoxes(const std::filesystem::path& file, const Palette& palette) {
    const std::string name = uv::Utf8(file.filename());
    const auto bad = [&](const std::string& why) -> SurfaceError { return SurfaceError(name + ": " + why); };
    Value root;
    try {
        root = core::json::Parse(uv::ReadFile(file));
    } catch (const core::json::ParseError& e) {
        throw bad("byte " + std::to_string(e.offset()) + ": " + e.what());
    }
    const char* kForm = "a list `boxes` of {name, box: [x0, x1, y0, y1, z0, z1], colours: [...]}";
    const Object* object = std::get_if<Object>(&root.data);
    const auto boxes = object == nullptr ? Object::const_iterator{} : object->find("boxes");
    const Array* list = object == nullptr || boxes == object->end() ? nullptr : std::get_if<Array>(&boxes->second.data);
    if (list == nullptr || list->empty()) throw bad(kForm);
    std::vector<RelabelBox> out;
    for (const Value& value : *list) {
        const Object* entry = std::get_if<Object>(&value.data);
        if (entry == nullptr) throw bad(kForm);
        const auto get = [&](const char* key) -> const Value& {
            const auto found = entry->find(key);
            if (found == entry->end()) throw bad(kForm);
            return found->second;
        };
        RelabelBox box;
        const std::string* called = std::get_if<std::string>(&get("name").data);
        const Array *sides = std::get_if<Array>(&get("box").data), *colours = std::get_if<Array>(&get("colours").data);
        if (called == nullptr || sides == nullptr || sides->size() != 6 || colours == nullptr || colours->size() < 2) throw bad(kForm);
        box.name = *called;
        std::array<double, 6> v{};
        for (std::size_t i = 0; i < 6; ++i) {
            const Value& side = (*sides)[i];
            if (!side.IsNumber()) throw bad(kForm);
            v[i] = 100.0 * (side.IsInt() ? static_cast<double>(std::get<std::int64_t>(side.data)) : std::get<double>(side.data));
        }
        if (v[0] >= v[1] || v[2] >= v[3] || v[4] >= v[5]) throw bad("the box " + box.name + " is empty: each pair goes from the lower to the higher side");
        box.box = {Vec3{v[0], v[4], -v[3]}, Vec3{v[1], v[5], -v[2]}};
        for (const Value& colour : *colours) {
            const std::string* text = std::get_if<std::string>(&colour.data);
            if (text == nullptr) throw bad(kForm);
            box.colours.push_back(palette.Index(*text));
        }
        out.push_back(std::move(box));
    }
    return out;
}

std::vector<std::int32_t> ReadLabels(const std::filesystem::path& file) {
    const std::string bytes = uv::ReadFile(file), name = uv::Utf8(file.filename());
    const auto bad = [&]() -> SurfaceError { return SurfaceError(name + " must be a NumPy file (.npy) of one list of whole numbers of 8, 16, 32 or 64 bits"); };
    if (bytes.size() < 12 || bytes.compare(0, 6, "\x93NUMPY") != 0) throw bad();
    const auto byte = [&](std::size_t i) { return static_cast<std::size_t>(static_cast<unsigned char>(bytes[i])); };
    const bool first = bytes[6] == 1;
    const std::size_t begin = first ? 10 : 12, length = first ? byte(8) | byte(9) << 8 : byte(8) | byte(9) << 8 | byte(10) << 16 | byte(11) << 24;
    if (bytes.size() < begin + length) throw bad();
    const std::string head = bytes.substr(begin, length);
    std::size_t width = 0;
    bool plain = false;
    for (const char* type : {"|i1", "|u1", "<i2", "<u2", "<i4", "<u4", "<i8"}) {
        if (head.find("'" + std::string(type) + "'") != std::string::npos) width = static_cast<std::size_t>(type[2] - '0'), plain = type[1] == 'u';
    }
    const std::size_t open = head.find('('), close = head.find(",)");
    if (width == 0 || open == std::string::npos || close == std::string::npos || head.find("'shape'") == std::string::npos) throw bad();
    const std::string shape = head.substr(open + 1, close - open - 1);
    if (shape.empty() || shape.find_first_not_of("0123456789") != std::string::npos || shape.size() > 10) throw bad();
    const std::size_t count = std::stoull(shape);
    if (bytes.size() != begin + length + count * width) throw bad();
    std::vector<std::int32_t> out(count);
    for (std::size_t i = 0; i < count; ++i) {
        std::uint64_t word = 0;
        std::memcpy(&word, bytes.data() + begin + length + i * width, width);
        if (!plain && width < 8 && (word >> (width * 8 - 1)) != 0) word |= ~std::uint64_t{0} << (width * 8);
        const auto value = std::bit_cast<std::int64_t>(word);
        out[i] = value >= 0 && value < 255 ? static_cast<std::int32_t>(value) : -1;
    }
    return out;
}

IdMapResult RepairIdMap(const IdMapInputs& inputs) {
    const mesh::ImageRgba16& map = inputs.map;
    if (map.width != map.height) throw SurfaceError("the ID map must be square");
    if (!(inputs.smallest_cm2 > 0.0)) throw SurfaceError("the smallest patch must be above 0 square centimetres");
    if (!inputs.boxes.empty()) {
        if (inputs.high == nullptr || inputs.labels.empty()) throw SurfaceError("the boxes need the high mesh and the labels of its faces");
        if (inputs.labels.size() != inputs.high->triangles.size()) {
            throw SurfaceError("there are " + std::to_string(inputs.labels.size()) + " labels and the high mesh has " +
                               std::to_string(inputs.high->triangles.size()) + " triangles");
        }
    }
    const Sheet sheet(inputs.surface, inputs.material, map.width);
    // Each texel has the nearest colour of the legend.
    std::vector<std::uint8_t> given(sheet.Count());
    ForRanges(sheet.Count(), [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i) {
            int best = std::numeric_limits<int>::max();
            const std::size_t at = std::size_t{sheet.All().covered[i]} * 4;
            for (std::size_t c = 0; c < inputs.palette.colours.size(); ++c) {
                int away = 0;
                for (std::size_t k = 0; k < 3; ++k) away += std::abs(map.rgba[at + k] / 257 - inputs.palette.colours[c][k]);
                if (away < best) best = away, given[i] = static_cast<std::uint8_t>(c);
            }
        }
    });

    IdMapResult out;
    const Patches patches = PatchesOf(sheet, given);
    std::vector<std::uint32_t> small;
    Array colours = SmallPatches(sheet, patches, inputs.palette, inputs.smallest_cm2, small);
    out.patches = PatchPicture(map, sheet, patches, small);
    out.report = {{"schema", "uzpainter/id-map-report/1"},
                  {"size", static_cast<std::int64_t>(map.width)},
                  {"smallest_cm2", inputs.smallest_cm2},
                  {"small", static_cast<std::int64_t>(small.size())},
                  {"colours", std::move(colours)}};
    if (inputs.boxes.empty() && inputs.fill.empty() && inputs.smooth_cm <= 0.0) return out;

    std::vector<std::uint8_t> colour = given;
    Object repair;
    if (!inputs.boxes.empty()) repair["boxes"] = Relabel(inputs, sheet, colour);
    std::vector<char> fill(256, 0);
    for (const std::uint8_t c : inputs.fill) fill[c] = 1;
    if (!inputs.fill.empty()) repair["filled"] = static_cast<std::int64_t>(Fill(sheet, colour, fill, inputs.smallest_cm2));
    if (inputs.smooth_cm > 0.0) Smooth(sheet, colour, inputs.smooth_cm);
    double changed = 0.0;
    std::size_t texels = 0;
    std::vector<double> before(inputs.palette.names.size(), 0.0), after = before;
    for (std::size_t i = 0; i < colour.size(); ++i) {
        const double area = sheet.Area(i);
        before[given[i]] += area, after[colour[i]] += area;
        if (colour[i] != given[i]) changed += area, ++texels;
    }
    repair["changed_cm2"] = Rounded(changed);
    repair["changed_texels"] = static_cast<std::int64_t>(texels);
    Object areas;
    for (std::size_t c = 0; c < before.size(); ++c) {
        if (before[c] > 0.0 || after[c] > 0.0) areas[inputs.palette.names[c]] = Array{Rounded(before[c]), Rounded(after[c])};
    }
    repair["cm2"] = std::move(areas);
    out.report["repair"] = std::move(repair);

    // The copy: what the map had round the islands goes on in the colour of the nearest texel.
    exporter::PngImage image{map.width, map.height, 3, 8, {}};
    image.samples.resize(map.rgba.size() / 4 * 3);
    const std::vector<std::uint32_t> nearest = NearestTexels(sheet.All(), 64);
    std::vector<std::uint8_t> on(map.rgba.size() / 4, kNone);
    for (std::size_t i = 0; i < colour.size(); ++i) on[sheet.All().covered[i]] = colour[i];
    for (std::size_t i = 0; i < on.size(); ++i) {
        const bool padded = (map.rgba[i * 4] | map.rgba[i * 4 + 1] | map.rgba[i * 4 + 2]) != 0;
        const std::uint8_t from = on[i] != kNone ? on[i] : padded && nearest[i] != kNoTexel ? on[nearest[i]] : kNone;
        for (std::size_t c = 0; c < 3; ++c) {
            image.samples[i * 3 + c] = from != kNone ? inputs.palette.colours[from][c] : static_cast<std::uint16_t>(map.rgba[i * 4 + c] / 257);
        }
    }
    out.repaired = exporter::EncodePng(image);
    return out;
}

}  // namespace uzp::surface
