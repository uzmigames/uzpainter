#include "surface/masks.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <utility>

#include "export/png_writer.h"
#include "surface/nearest.h"
#include "surface/strand.h"

namespace uzp::surface {

namespace {

using core::json::Array;
using core::json::Object;
using core::json::Value;

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr std::size_t kMostIdPoints = 1'000'000;

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

// ── The recipe ──────────────────────────────────────────────────────────────────────────────────

[[noreturn]] void Refuse(const std::string& where, const std::string& what) {
    throw SurfaceError("recipe: " + where + " " + what);
}

template <typename T>
const T& As(const Value& value, const std::string& where, const char* kind) {
    const T* out = std::get_if<T>(&value.data);
    if (out == nullptr) Refuse(where, std::string("must be ") + kind);
    return *out;
}

double Number(const Value& value, const std::string& where, double low = -1e9, double high = 1e9) {
    if (!value.IsNumber()) Refuse(where, "must be a number");
    const double out = value.IsInt() ? static_cast<double>(std::get<std::int64_t>(value.data)) : std::get<double>(value.data);
    if (out < low || out > high) Refuse(where, "must be from " + core::json::FormatDouble(low) + " to " + core::json::FormatDouble(high));
    return out;
}

std::vector<std::string> Names(const Value& value, const std::string& where) {
    std::vector<std::string> out;
    for (const Value& name : As<Array>(value, where, "a list of names")) out.push_back(As<std::string>(name, where, "a list of names"));
    if (out.empty()) Refuse(where, "is empty");
    return out;
}

constexpr double kLeastCell = 1e-3, kMostCell = 1e6;

/// `extra`: the key a mask adds to its grain, `by`.
Grain ReadGrain(const Value& value, const std::string& where, double* by) {
    Grain out;
    std::optional<double> across, along;
    bool cell = false;
    for (const auto& [key, v] : As<Object>(value, where, "an object")) {
        const std::string at = where + "." + key;
        if (key == "cm") {
            cell = true;
            if (const Array* axes = std::get_if<Array>(&v.data)) {
                if (axes->size() != 3) Refuse(at, "must be a size or three, [x, y, z]");
                for (std::size_t i = 0; i < 3; ++i) out.cell[i] = Number((*axes)[i], at, kLeastCell, kMostCell);
            } else {
                out.cell.fill(Number(v, at, kLeastCell, kMostCell));
            }
        } else if (key == "across_cm") {
            across = Number(v, at, kLeastCell, kMostCell);
        } else if (key == "along_cm") {
            along = Number(v, at, kLeastCell, kMostCell);
        } else if (key == "octaves") {
            out.octaves = static_cast<int>(As<std::int64_t>(v, at, "a whole number"));
            if (out.octaves < 1 || out.octaves > 10) Refuse(at, "must be from 1 to 10");
        } else if (key == "seed") {
            out.seed = As<std::int64_t>(v, at, "a whole number");
        } else if (key == "ridge") {
            out.ridge = As<bool>(v, at, "true or false");
        } else if (key == "by" && by != nullptr) {
            *by = Number(v, at, 0.0);
        } else {
            Refuse(at, "is not known");
        }
    }
    if (across.has_value() != along.has_value()) Refuse(where, "needs both across_cm and along_cm");
    if (cell == across.has_value()) Refuse(where, "needs cm, or across_cm and along_cm");
    if (across) {
        out.cell = {*across, *across, *along};
        out.with_part = true;
    }
    if (by != nullptr && !(*by > 0.0)) Refuse(where, "needs by, how far it moves the edge");
    return out;
}

MaskSpec ReadMask(const Value& value, const std::string& where, const std::set<std::string>& above) {
    constexpr std::pair<std::string_view, Measure> kMeasures[] = {
        {"along", Measure::along}, {"near", Measure::near}, {"rim", Measure::rim}, {"noise", Measure::noise}};
    MaskSpec out;
    int measures = 0;
    for (const auto& [key, v] : As<Object>(value, where, "an object")) {
        const std::string at = where + "." + key;
        const auto* measure = std::ranges::find(kMeasures, std::string_view(key), &std::pair<std::string_view, Measure>::first);
        if (measure != std::end(kMeasures)) {
            const Array& ends = As<Array>(v, at, "[value at 0, value at 1]");
            if (ends.size() != 2) Refuse(at, "must be [value at 0, value at 1]");
            out.measure = measure->second;
            out.zero = Number(ends[0], at);
            out.one = Number(ends[1], at);
            if (out.zero == out.one) Refuse(at, "needs two different values");
            ++measures;
        } else if (key == "name") {
            out.name = As<std::string>(v, at, "a text");
        } else if (key == "on") {
            out.on = Names(v, at);
        } else if (key == "to") {
            out.to = Names(v, at);
        } else if (key == "root") {
            out.root = Names(v, at);
        } else if (key == "crease_deg") {
            out.crease = Number(v, at, 1.0, 179.0);
        } else if (key == "linear") {
            out.linear = As<bool>(v, at, "true or false");
        } else if (key == "grain" || key == "break") {
            if (out.grain) Refuse(where, "has both a grain and a break");
            out.grain = ReadGrain(v, at, key == "break" ? &out.by : nullptr);
        } else if (key == "times") {
            out.times = Names(v, at);
        } else if (key == "minus") {
            out.minus = Names(v, at);
        } else {
            Refuse(at, "is not known");
        }
    }
    if (out.name.empty()) Refuse(where, "has no name");
    const auto plain = [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-'; };
    if (!std::ranges::all_of(out.name, plain)) Refuse(where, "has a name with more than letters, digits, - and _");
    const std::string mask = "mask '" + out.name + "'";
    if (above.contains(out.name)) Refuse(mask, "is there twice");
    if (measures != 1) Refuse(mask, "needs one of along, near, rim and noise");
    const bool noise = out.measure == Measure::noise;
    if (noise != (out.grain.has_value() && out.by == 0.0)) Refuse(mask, noise ? "needs a grain" : "has a grain: use break");
    if ((out.measure == Measure::near) != !out.to.empty()) Refuse(mask, "needs near and to together");
    if (out.measure != Measure::along && !out.root.empty()) Refuse(mask, "has a root and no along");
    if (out.measure != Measure::rim && out.crease) Refuse(mask, "has a crease_deg and no rim");
    for (const auto* list : {&out.times, &out.minus}) {
        for (const std::string& other : *list) {
            if (!above.contains(other)) Refuse(mask, "names '" + other + "', which is not a mask above it");
        }
    }
    return out;
}

// ── Noise ───────────────────────────────────────────────────────────────────────────────────────

/// A number from 0 to 1 per lattice point (the finalizer of SplitMix64).
double Lattice(std::int64_t x, std::int64_t y, std::int64_t z, std::uint64_t seed) {
    std::uint64_t h = seed + static_cast<std::uint64_t>(x) * 0x9e3779b97f4a7c15u + static_cast<std::uint64_t>(y) * 0xc2b2ae3d27d4eb4fu +
                      static_cast<std::uint64_t>(z) * 0x165667b19e3779f9u;
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9u;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebu;
    return static_cast<double>((h ^ (h >> 31)) >> 11) * 0x1p-53;
}

double ValueNoise(double x, double y, double z, std::uint64_t seed) {
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto ease = [](double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); };
    const double u = ease(x - fx), v = ease(y - fy), w = ease(z - fz);
    const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy), iz = static_cast<std::int64_t>(fz);
    double out = 0.0;
    for (int i = 0; i < 8; ++i) {
        const int dx = i & 1, dy = (i >> 1) & 1, dz = i >> 2;
        out += (dx ? u : 1.0 - u) * (dy ? v : 1.0 - v) * (dz ? w : 1.0 - w) * Lattice(ix + dx, iy + dy, iz + dz, seed);
    }
    return out;
}

// ── Selections ──────────────────────────────────────────────────────────────────────────────────

bool IsColour(const std::string& name) { return name.starts_with('#'); }

std::array<std::uint8_t, 3> Colour(const std::string& name, const std::string& mask) {
    std::array<std::uint8_t, 3> out{};
    bool good = name.size() == 7;
    for (std::size_t i = 1; good && i < 7; ++i) {
        const char c = name[i];
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        good = digit >= 0;
        out[(i - 1) / 2] = static_cast<std::uint8_t>(out[(i - 1) / 2] * 16 + digit);
    }
    if (!good) Refuse("mask '" + mask + "'", "names the colour '" + name + "', which is not #RRGGBB");
    return out;
}

/// `pattern` with `*` for any text.
bool Matches(std::string_view pattern, std::string_view name) {
    const std::size_t star = pattern.find('*');
    if (star == std::string_view::npos) return pattern == name;
    if (!name.starts_with(pattern.substr(0, star))) return false;
    for (std::size_t skip = star; skip <= name.size(); ++skip) {
        if (Matches(pattern.substr(star + 1), name.substr(skip))) return true;
    }
    return false;
}

struct Selection {
    std::vector<char> triangles;                     ///< per triangle of the mesh
    std::vector<std::array<std::uint8_t, 3>> colours;
};

/// The way between two edges' faces, in degrees; the pieces of the surface; the masks' machinery.
class Painter {
public:
    explicit Painter(const MaskInputs& inputs)
        : m_in(inputs), m_surface(inputs.surface), m_texels(Rasterize(inputs.surface, inputs.material, inputs.size)),
          m_nearest(NearestTexels(m_texels, inputs.padding)) {}

    MaskImage Paint(const MaskSpec& spec, bool keep);

private:
    struct Pieces {
        std::vector<Strand> strands;
        std::vector<std::int32_t> strand, index;  ///< per triangle of the mesh: its strand (-1), its place there
    };

    Selection Select(const std::vector<std::string>& names, const std::string& mask) const;
    [[nodiscard]] bool Has(const Selection& selection, std::uint32_t texel) const;
    [[nodiscard]] std::shared_ptr<const Pieces> PiecesOf(const MaskSpec& spec, const Selection& on);
    [[nodiscard]] NearestPoint Target(const Selection& selection) const;
    [[nodiscard]] NearestPoint Rim(const Selection& on, const MaskSpec& spec) const;
    [[nodiscard]] Vec3 At(std::uint32_t texel, const std::array<double, 3>& w) const {
        return Blend(m_surface.Corners(U(m_texels.triangle[texel])), w);
    }

    const MaskInputs& m_in;
    const Surface& m_surface;
    Texels m_texels;
    std::vector<std::uint32_t> m_nearest;
    std::map<std::pair<std::vector<std::string>, std::vector<std::string>>, std::shared_ptr<const Pieces>> m_pieces;
    std::map<std::string, std::vector<float>> m_kept;  ///< per covered texel
};

Selection Painter::Select(const std::vector<std::string>& names, const std::string& mask) const {
    Selection out;
    out.triangles.assign(m_surface.triangles.size(), names.empty() ? 1 : 0);
    for (const std::string& name : names) {
        if (IsColour(name)) {
            if (m_in.id == nullptr) Refuse("mask '" + mask + "'", "names the colour '" + name + "' and no ID map is given (--id)");
            out.colours.push_back(Colour(name, mask));
            continue;
        }
        bool found = false;
        std::vector<char> wanted(m_in.parts.names.size(), 0);
        for (std::size_t p = 0; p < wanted.size(); ++p) {
            wanted[p] = Matches(name, m_in.parts.names[p]);
            found = found || wanted[p];
        }
        if (!found) Refuse("mask '" + mask + "'", "names '" + name + "', and no part is called so");
        for (std::size_t t = 0; t < out.triangles.size(); ++t) out.triangles[t] |= wanted[U(m_in.parts.of[t])];
    }
    return out;
}

bool Painter::Has(const Selection& selection, std::uint32_t texel) const {
    if (selection.triangles[U(m_texels.triangle[texel])]) return true;
    if (selection.colours.empty()) return false;
    const std::uint32_t column = texel % m_texels.size, row = texel / m_texels.size;
    const auto place = [&](std::uint32_t v, std::uint32_t size) { return static_cast<std::uint32_t>(std::uint64_t{v} * 2 + 1) * std::uint64_t{size} / (2 * std::uint64_t{m_texels.size}); };
    const auto rgba = m_in.id->At(static_cast<std::uint32_t>(place(column, m_in.id->width)), static_cast<std::uint32_t>(place(row, m_in.id->height)));
    return std::ranges::any_of(selection.colours, [&](const std::array<std::uint8_t, 3>& colour) {
        for (std::size_t c = 0; c < 3; ++c) {
            if (std::abs(static_cast<int>(rgba[c]) - colour[c] * 257) > 8 * 257) return false;
        }
        return true;
    });
}

std::shared_ptr<const Painter::Pieces> Painter::PiecesOf(const MaskSpec& spec, const Selection& on) {
    const std::string mask = "mask '" + spec.name + "'";
    if (!on.colours.empty()) Refuse(mask, "needs parts in on, not colours, to run along them");
    auto& known = m_pieces[{spec.on, spec.root}];
    if (known) return known;
    auto out = std::make_shared<Pieces>();
    out->strand.assign(m_surface.triangles.size(), -1);
    out->index.assign(m_surface.triangles.size(), -1);
    // The triangles of a part that share points are one piece.
    std::map<std::pair<std::int32_t, std::int32_t>, std::vector<std::int32_t>> around;
    for (std::size_t t = 0; t < m_surface.triangles.size(); ++t) {
        if (!on.triangles[t]) continue;
        for (const std::int32_t v : m_surface.triangles[t]) around[{m_in.parts.of[t], v}].push_back(static_cast<std::int32_t>(t));
    }
    std::vector<std::vector<std::int32_t>> pieces;
    for (std::size_t seed = 0; seed < m_surface.triangles.size(); ++seed) {
        if (!on.triangles[seed] || out->strand[seed] >= 0) continue;
        const auto id = static_cast<std::int32_t>(pieces.size());
        std::vector<std::int32_t> piece{static_cast<std::int32_t>(seed)};
        out->strand[seed] = id;
        for (std::size_t i = 0; i < piece.size(); ++i) {
            for (const std::int32_t v : m_surface.triangles[U(piece[i])]) {
                for (const std::int32_t t : around.at({m_in.parts.of[seed], v})) {
                    if (out->strand[U(t)] >= 0) continue;
                    out->strand[U(t)] = id;
                    piece.push_back(t);
                }
            }
        }
        std::ranges::sort(piece);
        for (std::size_t i = 0; i < piece.size(); ++i) out->index[U(piece[i])] = static_cast<std::int32_t>(i);
        pieces.push_back(std::move(piece));
    }
    std::vector<std::array<Vec3, 3>> grown;
    if (!spec.root.empty()) {
        const Selection root = Select(spec.root, spec.name);
        if (!root.colours.empty()) Refuse(mask, "needs parts in root, not colours");
        for (std::size_t t = 0; t < m_surface.triangles.size(); ++t) {
            if (root.triangles[t]) grown.push_back(m_surface.Corners(t));
        }
    }
    const NearestPoint from(std::move(grown));
    std::vector<std::optional<Strand>> strands(pieces.size());
    uv::ParallelFor(pieces.size(), uv::Workers(), [&](std::size_t i) {
        const std::vector<std::int32_t>& piece = pieces[i];
        const std::string& part = m_in.parts.names[U(m_in.parts.of[U(piece[0])])];
        std::map<std::pair<std::int32_t, std::int32_t>, int> edges;
        std::set<std::int32_t> points, rim;
        for (const std::int32_t t : piece) {
            const Tri& corners = m_surface.triangles[U(t)];
            for (std::size_t k = 0; k < 3; ++k) {
                ++edges[std::minmax(corners[k], corners[(k + 1) % 3])];
                points.insert(corners[k]);
            }
        }
        for (const auto& [edge, uses] : edges) {
            if (uses == 1) rim.insert({edge.first, edge.second});
        }
        std::vector<std::int32_t> roots(rim.begin(), rim.end());
        if (from.Empty() ? rim.empty() : true) {
            // The points nearest to what it grows from: the parts named, or every other piece.
            std::vector<std::array<Vec3, 3>> others;
            if (from.Empty()) {
                for (std::size_t t = 0; t < m_surface.triangles.size(); ++t) {
                    if (out->strand[t] != static_cast<std::int32_t>(i)) others.push_back(m_surface.Corners(t));
                }
                if (others.empty()) Refuse(mask, "runs along '" + part + "', which is closed and alone: it has no root");
            }
            const NearestPoint rest(std::move(others));
            const NearestPoint& target = from.Empty() ? rest : from;
            const std::vector<std::int32_t> candidates = rim.empty() ? std::vector<std::int32_t>(points.begin(), points.end()) : roots;
            Vec3 low = m_surface.points[U(candidates[0])], high = low;
            for (const std::int32_t v : points) {
                const Vec3 p = m_surface.points[U(v)];
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            std::vector<double> away;
            for (const std::int32_t v : candidates) away.push_back(target.Find(m_surface.points[U(v)], 1e18).distance);
            const double most = *std::ranges::min_element(away) + 0.02 * Length(high - low);
            roots.clear();
            for (std::size_t c = 0; c < candidates.size(); ++c) {
                if (away[c] <= most) roots.push_back(candidates[c]);
            }
        }
        strands[i].emplace(m_surface, piece, roots);
    });
    for (std::optional<Strand>& strand : strands) out->strands.push_back(std::move(*strand));
    known = out;
    return known;
}

NearestPoint Painter::Target(const Selection& selection) const {
    std::vector<std::array<Vec3, 3>> triangles;
    for (std::size_t t = 0; t < m_surface.triangles.size(); ++t) {
        if (selection.triangles[t]) triangles.push_back(m_surface.Corners(t));
    }
    if (!selection.colours.empty()) {
        std::vector<std::uint32_t> texels;
        for (const std::uint32_t texel : m_texels.covered) {
            if (Has(selection, texel)) texels.push_back(texel);
        }
        const std::size_t step = texels.size() / kMostIdPoints + 1;
        for (std::size_t i = 0; i < texels.size(); i += step) {
            const Vec3 p = At(texels[i], m_texels.Weights(m_surface, texels[i]));
            triangles.push_back({p, p, p});
        }
    }
    return NearestPoint(std::move(triangles));
}

NearestPoint Painter::Rim(const Selection& on, const MaskSpec& spec) const {
    if (!on.colours.empty()) Refuse("mask '" + spec.name + "'", "needs parts in on, not colours, to have a rim");
    struct Side {
        int uses = 0;
        std::array<Vec3, 2> normal{};
    };
    std::map<std::pair<std::int32_t, std::int32_t>, Side> edges;
    for (std::size_t t = 0; t < m_surface.triangles.size(); ++t) {
        if (!on.triangles[t]) continue;
        const Tri& corners = m_surface.triangles[t];
        const std::array<Vec3, 3> p = m_surface.Corners(t);
        const Vec3 normal = Unit(Cross(p[1] - p[0], p[2] - p[0]));
        for (std::size_t k = 0; k < 3; ++k) {
            Side& side = edges[std::minmax(corners[k], corners[(k + 1) % 3])];
            if (side.uses < 2) side.normal[static_cast<std::size_t>(side.uses)] = normal;
            ++side.uses;
        }
    }
    const double least = spec.crease ? std::cos(*spec.crease * std::numbers::pi / 180.0) : -2.0;
    std::vector<std::array<Vec3, 3>> out;
    for (const auto& [edge, side] : edges) {
        if (side.uses == 1 || (side.uses == 2 && Dot(side.normal[0], side.normal[1]) < least)) {
            const Vec3 a = m_surface.points[U(edge.first)], b = m_surface.points[U(edge.second)];
            out.push_back({a, b, b});
        }
    }
    if (out.empty()) Refuse("mask '" + spec.name + "'", "has no rim: what is in on is closed" + std::string(spec.crease ? " and has no such crease" : ", give crease_deg"));
    return NearestPoint(std::move(out));
}

MaskImage Painter::Paint(const MaskSpec& spec, bool keep) {
    const Selection on = Select(spec.on, spec.name);
    const bool along = spec.measure == Measure::along || (spec.grain && spec.grain->with_part);
    const std::shared_ptr<const Pieces> pieces = along ? PiecesOf(spec, on) : nullptr;
    std::optional<NearestPoint> target;
    if (spec.measure == Measure::near) target.emplace(Target(Select(spec.to, spec.name)));
    if (target && target->Empty()) Refuse("mask '" + spec.name + "'", "has nothing to be near: no texel has the colours of to");
    if (spec.measure == Measure::rim) target.emplace(Rim(on, spec));
    std::vector<const std::vector<float>*> times, minus;
    for (const std::string& name : spec.times) times.push_back(&m_kept.at(name));
    for (const std::string& name : spec.minus) minus.push_back(&m_kept.at(name));
    // Beyond this the mask no longer changes.
    const double within = std::max(spec.zero, spec.one) + spec.by;

    std::vector<float> values(m_texels.covered.size(), 0.0f);
    std::vector<char> painted(m_texels.covered.size(), 0);
    ForRanges(values.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            const std::uint32_t texel = m_texels.covered[i];
            if (!Has(on, texel)) continue;
            painted[i] = 1;
            const std::array<double, 3> w = m_texels.Weights(m_surface, texel);
            const Vec3 p = At(texel, w);
            const std::size_t t = U(m_texels.triangle[texel]);
            const Strand* strand = pieces ? &pieces->strands[U(pieces->strand[t])] : nullptr;
            const Strand::Place place = strand ? strand->At(U(pieces->index[t]), w) : Strand::Place{};
            double grain = 0.5;
            if (spec.grain) {
                Vec3 q = p;
                if (spec.grain->with_part) {
                    // Each piece takes its own stretch of the noise, so no two claws are alike.
                    const double apart = 1000.0 * static_cast<double>(pieces->strand[t] + 1);
                    q = strand->Unrolled(p, place.from_root) + Vec3{apart * spec.grain->cell[0], 0.0, 0.0};
                }
                grain = NoiseAt(q, *spec.grain);
            }
            double value = 0.0;
            if (spec.measure == Measure::along) {
                const double way = place.from_root + place.to_tip;
                value = way > 0.0 ? place.from_root / way : 0.0;
            } else if (spec.measure == Measure::noise) {
                value = grain;
            } else {
                const NearestPoint::Hit hit = target->Find(p, within);
                value = hit.triangle >= 0 ? hit.distance : kInfinity;
            }
            if (spec.by > 0.0) value += spec.by * (2.0 * grain - 1.0);
            double mask = value < kInfinity ? std::clamp((value - spec.zero) / (spec.one - spec.zero), 0.0, 1.0) : (spec.one > spec.zero ? 1.0 : 0.0);
            if (!spec.linear) mask = mask * mask * (3.0 - 2.0 * mask);
            for (const auto* other : times) mask *= (*other)[i];
            for (const auto* other : minus) mask *= 1.0 - (*other)[i];
            values[i] = static_cast<float>(mask);
        }
    });

    exporter::PngImage image;
    image.width = image.height = m_texels.size;
    image.channels = 1;
    image.samples.assign(m_texels.triangle.size(), 0);
    double sum = 0.0, most = 0.0;
    std::size_t half = 0, shown = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        image.samples[m_texels.covered[i]] = static_cast<std::uint16_t>(std::lround(values[i] * 65535.0f));
        shown += painted[i];
        sum += values[i];
        half += values[i] >= 0.5f;
        most = std::max(most, static_cast<double>(values[i]));
    }
    ForRanges(m_nearest.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t texel = first; texel < last; ++texel) {
            if (m_texels.triangle[texel] < 0 && m_nearest[texel] != kNoTexel) image.samples[texel] = image.samples[m_nearest[texel]];
        }
    });
    if (shown == 0) Refuse("mask '" + spec.name + "'", "is on nothing the sheet shows");
    const auto figures = [](double v) { return std::round(v * 1e4) / 1e4; };
    const double texels = static_cast<double>(shown);
    MaskImage out{spec.name, exporter::EncodePng(image), {}};
    out.report = Object{{"name", spec.name},
                        {"on_share", figures(texels / static_cast<double>(values.size()))},
                        {"mean", figures(sum / texels)},
                        {"over_half", figures(static_cast<double>(half) / texels)},
                        {"max", figures(most)}};
    if (pieces) {
        Array list;
        for (std::size_t s = 0; s < pieces->strands.size(); ++s) {
            const auto part = std::ranges::find(pieces->strand, static_cast<std::int32_t>(s)) - pieces->strand.begin();
            list.push_back(Object{{"part", m_in.parts.names[U(m_in.parts.of[static_cast<std::size_t>(part)])]},
                                  {"length_cm", figures(pieces->strands[s].Extent())},
                                  {"tips", static_cast<std::int64_t>(pieces->strands[s].Tips())}});
        }
        out.report["pieces"] = std::move(list);
    }
    if (keep) m_kept[spec.name] = std::move(values);
    return out;
}

}  // namespace

double NoiseAt(Vec3 p, const Grain& grain) {
    double sum = 0.0, strength = 1.0, all = 0.0, scale = 1.0;
    for (int octave = 0; octave < grain.octaves; ++octave) {
        const std::uint64_t seed = (static_cast<std::uint64_t>(grain.seed) * 64 + static_cast<std::uint64_t>(octave) + 1) * 0xd6e8feb86659fd93u;
        sum += strength * ValueNoise(p.x / grain.cell[0] * scale, p.y / grain.cell[1] * scale, p.z / grain.cell[2] * scale, seed);
        all += strength;
        strength *= 0.5;
        scale *= 2.0;
    }
    const double value = sum / all;
    return grain.ridge ? 1.0 - std::abs(2.0 * value - 1.0) : value;
}

std::vector<MaskSpec> ReadMaskRecipe(std::string_view text) {
    Value root;
    try {
        root = core::json::Parse(text);
    } catch (const core::json::ParseError& e) {
        throw SurfaceError("recipe: byte " + std::to_string(e.offset()) + ": " + e.what());
    }
    std::vector<MaskSpec> out;
    bool schema = false;
    for (const auto& [key, v] : As<Object>(root, "the file", "a JSON object")) {
        if (key == "schema") {
            schema = As<std::string>(v, key, "a text") == "uzpainter/part-masks/1";
        } else if (key == "masks") {
            std::set<std::string> above;
            const Array& list = As<Array>(v, key, "a list");
            for (std::size_t i = 0; i < list.size(); ++i) {
                out.push_back(ReadMask(list[i], "masks[" + std::to_string(i) + "]", above));
                above.insert(out.back().name);
            }
        } else {
            Refuse(key, "is not known");
        }
    }
    if (!schema) Refuse("schema", "must be \"uzpainter/part-masks/1\"");
    if (out.empty()) Refuse("masks", "is missing or empty");
    return out;
}

std::vector<MaskImage> ComputeMasks(const MaskInputs& inputs, const std::vector<MaskSpec>& recipe) {
    std::set<std::string> kept;
    for (const MaskSpec& spec : recipe) {
        kept.insert(spec.times.begin(), spec.times.end());
        kept.insert(spec.minus.begin(), spec.minus.end());
    }
    Painter painter(inputs);
    std::vector<MaskImage> out;
    for (const MaskSpec& spec : recipe) out.push_back(painter.Paint(spec, kept.contains(spec.name)));
    return out;
}

}  // namespace uzp::surface
