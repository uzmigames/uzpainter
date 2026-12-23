#include "surface/masks.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <tuple>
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

std::array<double, 3> Triple(const Value& value, const std::string& where, double low, double high) {
    const Array& axes = As<Array>(value, where, "[x, y, z]");
    if (axes.size() != 3) Refuse(where, "must be [x, y, z]");
    return {Number(axes[0], where, low, high), Number(axes[1], where, low, high), Number(axes[2], where, low, high)};
}

/// A size, or one per axis.
std::array<double, 3> Cell(const Value& value, const std::string& where) {
    if (std::holds_alternative<Array>(value.data)) return Triple(value, where, kLeastCell, kMostCell);
    std::array<double, 3> out{};
    out.fill(Number(value, where, kLeastCell, kMostCell));
    return out;
}

/// A value, or "p" and a percentage.
End ReadEnd(const Value& value, const std::string& where, bool percents) {
    const std::string* text = std::get_if<std::string>(&value.data);
    if (text == nullptr) return {Number(value, where)};
    double percent = -1.0;
    const char* const end = text->data() + text->size();
    const bool read = text->size() > 1 && text->front() == 'p' && std::from_chars(text->data() + 1, end, percent).ptr == end;
    if (!read || !(percent >= 0.0 && percent <= 100.0)) Refuse(where, "must be a number, or a percentage like \"p5\"");
    if (!percents) Refuse(where, "is a percentage, which only relief, map and noise take");
    return {percent, true};
}

/// `by`: the key a mask adds to a grain that changes it.
Grain ReadGrain(const Value& value, const std::string& where, double* by) {
    Grain out;
    std::optional<double> across, along;
    bool cell = false;
    for (const auto& [key, v] : As<Object>(value, where, "an object")) {
        const std::string at = where + "." + key;
        if (key == "cm") {
            cell = true;
            out.cell = Cell(v, at);
        } else if (key == "across_cm") {
            across = Number(v, at, kLeastCell, kMostCell);
        } else if (key == "along_cm") {
            along = Number(v, at, kLeastCell, kMostCell);
        } else if (key == "folds_cm") {
            out.folds = Number(v, at, kLeastCell, kMostCell);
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
        out.with_part = !out.folds;
    } else if (out.folds) {
        Refuse(where, "needs across_cm and along_cm to run along the folds");
    }
    return out;
}

Net ReadNet(const Value& value, const std::string& where) {
    Net out;
    for (const auto& [key, v] : As<Object>(value, where, "an object")) {
        const std::string at = where + "." + key;
        if (key == "cm") {
            out.cell = Cell(v, at);
        } else if (key == "open") {
            out.open = Number(v, at, 0.0, 1.0);
        } else if (key == "bend") {
            out.bend = Number(v, at, 0.0, 1.0);
        } else if (key == "seed") {
            out.seed = As<std::int64_t>(v, at, "a whole number");
        } else {
            Refuse(at, "is not known");
        }
    }
    if (out.cell[0] == 0.0) Refuse(where, "needs cm, the size of a cell");
    return out;
}

Tree ReadTree(const Value& value, const std::string& where) {
    Tree out;
    for (const auto& [key, v] : As<Object>(value, where, "an object")) {
        const std::string at = where + "." + key;
        if (key == "cm") {
            out.spacing = Number(v, at, kLeastCell, kMostCell);
        } else if (key == "thick_cm") {
            const Array& ends = As<Array>(v, at, "[thinnest, thickest]");
            if (ends.size() != 2) Refuse(at, "must be [thinnest, thickest]");
            out.least = Number(ends[0], at, kLeastCell, kMostCell);
            out.most = Number(ends[1], at, out.least, kMostCell);
        } else if (key == "thin") {
            out.thin = Number(v, at, 0.0, 1.0);
        } else if (key == "from") {
            out.from = Names(v, at);
        } else if (key == "points") {
            for (const Value& p : As<Array>(v, at, "a list of [x, y, z]")) out.points.push_back(Triple(p, at, -1e9, 1e9));
            if (out.points.empty()) Refuse(at, "is empty");
        } else if (key == "trunks_cm") {
            out.trunks = Number(v, at, kLeastCell, kMostCell);
        } else if (key == "seed") {
            out.seed = As<std::int64_t>(v, at, "a whole number");
        } else {
            Refuse(at, "is not known");
        }
    }
    if (out.spacing == 0.0 || out.least == 0.0) Refuse(where, "needs cm, between the veins, and thick_cm");
    if (!out.points.empty() && (!out.from.empty() || out.trunks)) Refuse(where, "has points, which say where every trunk is: no from and no trunks_cm");
    return out;
}

MaskSpec ReadMask(const Value& value, const std::string& where, const std::set<std::string>& above) {
    constexpr std::pair<std::string_view, Measure> kMeasures[] = {
        {"along", Measure::along}, {"near", Measure::near}, {"rim", Measure::rim}, {"noise", Measure::noise},
        {"relief", Measure::relief}, {"map", Measure::map}, {"cells", Measure::cells}, {"veins", Measure::veins}, {"around", Measure::around}};
    MaskSpec out;
    int measures = 0;
    for (const auto& [key, v] : As<Object>(value, where, "an object")) {
        const std::string at = where + "." + key;
        const auto* measure = std::ranges::find(kMeasures, std::string_view(key), &std::pair<std::string_view, Measure>::first);
        if (measure != std::end(kMeasures)) {
            const Array& ends = As<Array>(v, at, "[value at 0, value at 1]");
            if (ends.size() != 2) Refuse(at, "must be [value at 0, value at 1]");
            out.measure = measure->second;
            const bool percents = out.measure == Measure::noise || out.measure == Measure::relief || out.measure == Measure::map;
            out.zero = ReadEnd(ends[0], at, percents);
            out.one = ReadEnd(ends[1], at, percents);
            if (out.zero.percent == out.one.percent && out.zero.value == out.one.value) Refuse(at, "needs two different values");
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
        } else if (key == "size_cm") {
            out.size = Number(v, at, kLeastCell, kMostCell);
        } else if (key == "from") {
            out.from = As<std::string>(v, at, "a text");
        } else if (key == "linear") {
            out.linear = As<bool>(v, at, "true or false");
        } else if (key == "round") {
            out.round = As<bool>(v, at, "true or false");
        } else if (key == "net") {
            out.net = ReadNet(v, at);
        } else if (key == "tree") {
            out.tree = ReadTree(v, at);
        } else if (key == "axis") {
            out.axis = Triple(v, at, -1e9, 1e9);
            if (*out.axis == std::array<double, 3>{}) Refuse(at, "has no direction");
        } else if (key == "centre") {
            out.centre = Triple(v, at, -1e9, 1e9);
        } else if (key == "grain" || key == "break") {
            if (out.grain) Refuse(where, "has both a grain and a break");
            out.grain = ReadGrain(v, at, key == "break" ? &out.by : nullptr);
            if (key == "break" && !(out.by > 0.0)) Refuse(at, "needs by, how far it moves the edge");
        } else if (key == "speckle") {
            out.speckle = ReadGrain(v, at, &out.speckled);
            if (out.speckled > 1.0) Refuse(at + ".by", "must be from 0 to 1");
        } else if (key == "times") {
            out.times = Names(v, at);
        } else if (key == "minus") {
            out.minus = Names(v, at);
        } else if (key == "or") {
            out.either = Names(v, at);
        } else if (key == "strength") {
            out.strength = Number(v, at, 0.0, 1.0);
        } else {
            Refuse(at, "is not known");
        }
    }
    if (out.name.empty()) Refuse(where, "has no name");
    const auto plain = [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-'; };
    if (!std::ranges::all_of(out.name, plain)) Refuse(where, "has a name with more than letters, digits, - and _");
    const std::string mask = "mask '" + out.name + "'";
    if (above.contains(out.name)) Refuse(mask, "is there twice");
    if (measures != 1) Refuse(mask, "needs one of along, near, rim, relief, map, noise, cells, veins and around");
    const bool noise = out.measure == Measure::noise;
    if (noise != (out.grain.has_value() && out.by == 0.0)) Refuse(mask, noise ? "needs a grain" : "has a grain: use break");
    if ((out.measure == Measure::near) != !out.to.empty()) Refuse(mask, "needs near and to together");
    if (out.measure != Measure::along && !out.root.empty()) Refuse(mask, "has a root and no along");
    if ((out.measure == Measure::relief) != (out.size > 0.0)) Refuse(mask, "needs relief and size_cm together");
    if ((out.measure == Measure::map) != !out.from.empty()) Refuse(mask, "needs map and from together");
    if (out.measure != Measure::rim && out.crease) Refuse(mask, "has a crease_deg and no rim");
    if ((out.measure == Measure::cells) != out.net.has_value()) Refuse(mask, "needs cells and net together");
    if ((out.measure == Measure::veins) != out.tree.has_value()) Refuse(mask, "needs veins and tree together");
    if ((out.measure == Measure::around) != out.axis.has_value()) Refuse(mask, "needs around and axis together");
    if (out.measure != Measure::around && out.centre) Refuse(mask, "has a centre and no around");
    if (out.linear && out.round) Refuse(mask, "is both linear and round");
    for (const auto* list : {&out.times, &out.minus, &out.either}) {
        for (const std::string& other : *list) {
            if (!above.contains(other)) Refuse(mask, "names '" + other + "', which is not a mask above it");
        }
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
    /// Whether the texel of the ID map there has a colour of `selection`.
    [[nodiscard]] bool Shows(const Selection& selection, std::uint32_t x, std::uint32_t y) const;
    [[nodiscard]] std::shared_ptr<const Pieces> PiecesOf(const MaskSpec& spec, const Selection& on);
    [[nodiscard]] NearestPoint Target(const Selection& selection) const;
    [[nodiscard]] NearestPoint Rim(const Selection& on, const MaskSpec& spec) const;
    [[nodiscard]] std::shared_ptr<const Veins> VeinsOf(const MaskSpec& spec, const Selection& on);
    /// Per triangle of the mesh, the middle of the box of the connected piece it is in.
    [[nodiscard]] std::vector<Vec3> Middles(const MaskSpec& spec, const Selection& on) const;
    [[nodiscard]] Vec3 At(std::uint32_t texel, const std::array<double, 3>& w) const {
        return Blend(m_surface.Corners(U(m_texels.triangle[texel])), w);
    }
    [[nodiscard]] Vec3 Normal(std::uint32_t texel, const std::array<double, 3>& w) const {
        return Unit(Blend(m_surface.normals[U(m_texels.triangle[texel])], w));
    }
    /// The high, with what lies there under each covered texel found.
    High& FindUnder(const std::string& mask);

    const MaskInputs& m_in;
    const Surface& m_surface;
    Texels m_texels;
    std::vector<std::uint32_t> m_nearest;
    std::map<std::pair<std::vector<std::string>, std::vector<std::string>>, std::shared_ptr<const Pieces>> m_pieces;
    std::map<std::string, std::vector<float>> m_kept;  ///< per covered texel
    std::vector<High::Place> m_under;                  ///< per covered texel, on the high
    std::map<Net, std::shared_ptr<const CellNet>> m_nets;
    std::map<std::pair<std::vector<std::string>, Tree>, std::shared_ptr<const Veins>> m_veins;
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
    return Shows(selection, static_cast<std::uint32_t>(place(column, m_in.id->width)), static_cast<std::uint32_t>(place(row, m_in.id->height)));
}

bool Painter::Shows(const Selection& selection, std::uint32_t x, std::uint32_t y) const {
    const auto rgba = m_in.id->At(x, y);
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

std::shared_ptr<const Veins> Painter::VeinsOf(const MaskSpec& spec, const Selection& on) {
    auto& known = m_veins[{spec.on, *spec.tree}];
    if (known) return known;
    const Selection from = Select(spec.tree->from, spec.name);
    const bool anywhere = spec.tree->from.empty();
    std::vector<char> grow(m_surface.triangles.size(), 0);
    for (std::size_t t = 0; t < grow.size(); ++t) {
        const bool sheet = m_surface.material[t] == m_in.material;
        grow[t] = (on.triangles[t] && sheet) || (!anywhere && from.triangles[t]) || (sheet && !(on.colours.empty() && from.colours.empty()));
    }
    const GroundAt ground = [&](std::size_t t, mesh::Float2 uv) {
        const bool sheet = m_surface.material[t] == m_in.material;
        const auto is = [&](const Selection& selection) {
            if (selection.triangles[t]) return true;
            if (!sheet || selection.colours.empty()) return false;
            const auto place = [](double share, std::uint32_t size) { return static_cast<std::uint32_t>(std::clamp(std::floor(share * size), 0.0, size - 1.0)); };
            return Shows(selection, place(uv.u, m_in.id->width), place(1.0 - uv.v, m_in.id->height));
        };
        const bool painted = sheet && is(on);
        return static_cast<unsigned char>((painted ? kPainted : 0) | ((anywhere ? painted : is(from)) ? kTrunks : 0));
    };
    try {
        known = std::make_shared<const Veins>(m_surface, *spec.tree, grow, ground);
    } catch (const SurfaceError& e) {
        Refuse("mask '" + spec.name + "'", e.what());
    }
    return known;
}

std::vector<Vec3> Painter::Middles(const MaskSpec& spec, const Selection& on) const {
    if (!on.colours.empty()) Refuse("mask '" + spec.name + "'", "needs a centre: the pieces of a colour have none");
    std::vector<std::int32_t> piece(m_surface.points.size());  // per point, one that stands for its piece
    for (std::size_t v = 0; v < piece.size(); ++v) piece[v] = static_cast<std::int32_t>(v);
    const auto of = [&piece](std::int32_t v) {
        while (piece[U(v)] != v) v = piece[U(v)] = piece[U(piece[U(v)])];
        return v;
    };
    for (std::size_t t = 0; t < on.triangles.size(); ++t) {
        if (!on.triangles[t]) continue;
        const Tri& c = m_surface.triangles[t];
        for (const std::size_t k : {std::size_t{1}, std::size_t{2}}) piece[U(of(c[k]))] = of(c[0]);
    }
    struct Box {
        Vec3 low{kInfinity, kInfinity, kInfinity}, high{-kInfinity, -kInfinity, -kInfinity};
    };
    std::vector<Box> boxes(piece.size());
    for (std::size_t t = 0; t < on.triangles.size(); ++t) {
        if (!on.triangles[t]) continue;
        Box& box = boxes[U(of(m_surface.triangles[t][0]))];
        for (const Vec3 p : m_surface.Corners(t)) {
            box.low = {std::min(box.low.x, p.x), std::min(box.low.y, p.y), std::min(box.low.z, p.z)};
            box.high = {std::max(box.high.x, p.x), std::max(box.high.y, p.y), std::max(box.high.z, p.z)};
        }
    }
    std::vector<Vec3> out(on.triangles.size());
    for (std::size_t t = 0; t < out.size(); ++t) {
        if (!on.triangles[t]) continue;
        const Box& box = boxes[U(of(m_surface.triangles[t][0]))];
        out[t] = (box.low + box.high) * 0.5;
    }
    return out;
}

High& Painter::FindUnder(const std::string& mask) {
    if (m_in.high == nullptr) Refuse("mask '" + mask + "'", "measures the high mesh and none is given (--high)");
    if (m_under.empty()) {
        m_under.resize(m_texels.covered.size());
        ForRanges(m_under.size(), [&](std::size_t first, std::size_t last) {
            for (std::size_t i = first; i < last; ++i) {
                const std::uint32_t texel = m_texels.covered[i];
                const std::array<double, 3> w = m_texels.Weights(m_surface, texel);
                m_under[i] = m_in.high->Under(At(texel, w), Normal(texel, w));
            }
        });
    }
    return *m_in.high;
}

/// The value of a grey map at the middle of `texel` of a sheet of `size`, between the four of its own around it.
double Sample(const mesh::ImageRgba16& map, std::uint32_t texel, std::uint32_t size) {
    struct Between {
        std::uint32_t low = 0, high = 0;
        double part = 0.0;
    };
    const auto between = [size](std::uint32_t at, std::uint32_t side) {
        const double v = (at + 0.5) / size * side - 0.5, low = std::floor(v);
        const auto bound = [side](double i) { return static_cast<std::uint32_t>(std::clamp(i, 0.0, side - 1.0)); };
        return Between{bound(low), bound(low + 1.0), v - low};
    };
    const Between x = between(texel % size, map.width), y = between(texel / size, map.height);
    const auto row = [&](std::uint32_t at) { return (map.At(x.low, at)[0] * (1.0 - x.part) + map.At(x.high, at)[0] * x.part) / 65535.0; };
    return row(y.low) * (1.0 - y.part) + row(y.high) * y.part;
}

MaskImage Painter::Paint(const MaskSpec& spec, bool keep) {
    const Selection on = Select(spec.on, spec.name);
    const std::array<const std::optional<Grain>*, 2> grains{&spec.grain, &spec.speckle};
    const bool along = spec.measure == Measure::along || std::ranges::any_of(grains, [](const auto* grain) { return *grain && (*grain)->with_part; });
    const std::shared_ptr<const Pieces> pieces = along ? PiecesOf(spec, on) : nullptr;
    std::optional<NearestPoint> target;
    if (spec.measure == Measure::near) target.emplace(Target(Select(spec.to, spec.name)));
    if (target && target->Empty()) Refuse("mask '" + spec.name + "'", "has nothing to be near: no texel has the colours of to");
    if (spec.measure == Measure::rim) target.emplace(Rim(on, spec));
    const std::vector<float>* relief = spec.measure == Measure::relief ? &FindUnder(spec.name).Relief(spec.size) : nullptr;
    for (const auto* grain : grains) {
        if (*grain && (*grain)->folds) FindUnder(spec.name).FindFolds(*(*grain)->folds);
    }
    const mesh::ImageRgba16* map = spec.measure == Measure::map ? &m_in.maps->at(spec.from) : nullptr;
    // Beyond this the mask no longer changes.
    const double within = std::max(spec.zero.value, spec.one.value) + spec.by;
    std::shared_ptr<const CellNet> net;
    if (spec.measure == Measure::cells) {
        auto& known = m_nets[*spec.net];
        try {
            if (!known) known = std::make_shared<const CellNet>(m_surface, m_in.material, *spec.net);
        } catch (const SurfaceError& e) {
            Refuse("mask '" + spec.name + "'", std::string("has a ") + e.what());
        }
        net = known;
    }
    const std::shared_ptr<const Veins> tree = spec.measure == Measure::veins ? VeinsOf(spec, on) : nullptr;
    const std::optional<VeinsWithin> veins = tree ? std::optional<VeinsWithin>(std::in_place, *tree, within) : std::nullopt;
    const auto vec = [](const std::array<double, 3>& v) { return Vec3{v[0], v[1], v[2]}; };
    const std::vector<Vec3> middles = spec.measure == Measure::around && !spec.centre ? Middles(spec, on) : std::vector<Vec3>();
    const std::optional<Spread> spread = spec.speckle ? std::optional<Spread>(*spec.speckle) : std::nullopt;
    std::vector<const std::vector<float>*> times, minus, either;
    for (const std::string& name : spec.times) times.push_back(&m_kept.at(name));
    for (const std::string& name : spec.minus) minus.push_back(&m_kept.at(name));
    for (const std::string& name : spec.either) either.push_back(&m_kept.at(name));

    /// A covered texel and what lies there.
    struct Texel {
        std::size_t i = 0, triangle = 0;
        std::array<double, 3> w{};
        Vec3 p;
        Strand::Place place;
        Vec3 normal;  ///< for `cells` and `veins`
        VeinsWithin::Hit vein;
    };
    const auto texel_of = [&](std::size_t i) {
        const std::uint32_t texel = m_texels.covered[i];
        Texel out;
        out.i = i;
        out.triangle = U(m_texels.triangle[texel]);
        out.w = m_texels.Weights(m_surface, texel);
        out.p = At(texel, out.w);
        if (pieces) out.place = pieces->strands[U(pieces->strand[out.triangle])].At(U(pieces->index[out.triangle]), out.w);
        if (net || veins) out.normal = Normal(texel, out.w);
        if (veins) out.vein = veins->Find(out.p, out.normal);
        return out;
    };
    const auto noise_at = [&](const Texel& at, const Grain& grain) {
        if (grain.folds) {
            const High::Way way = m_in.high->WayAt(*grain.folds, m_under[at.i], Normal(m_texels.covered[at.i], at.w));
            Grain round = grain;
            round.cell.fill(grain.cell[0]);
            return NoiseAlong(at.p, way.along, grain.cell[2] * way.clear, round);
        }
        if (!grain.with_part) return NoiseAt(at.p, grain);
        // Each piece takes its own stretch of the noise, so no two claws are alike.
        const std::int32_t piece = pieces->strand[at.triangle];
        const double apart = 1000.0 * static_cast<double>(piece + 1);
        return NoiseAt(pieces->strands[U(piece)].Unrolled(at.p, at.place.from_root) + Vec3{apart * grain.cell[0], 0.0, 0.0}, grain);
    };
    const auto measured = [&](const Texel& at) {
        switch (spec.measure) {
            case Measure::along: {
                const double way = at.place.from_root + at.place.to_tip;
                return way > 0.0 ? at.place.from_root / way : 0.0;
            }
            case Measure::noise: return noise_at(at, *spec.grain);
            case Measure::relief: return m_in.high->At(*relief, m_under[at.i]);
            case Measure::map: return Sample(*map, m_texels.covered[at.i], m_texels.size);
            case Measure::cells: return net->ToBorder(at.p, at.normal, within);
            case Measure::veins: return at.vein.radii;
            case Measure::around: {
                const Vec3 away = at.p - (spec.centre ? vec(*spec.centre) : middles[at.triangle]), axis = Unit(vec(*spec.axis));
                return Length(away - axis * Dot(away, axis));
            }
            case Measure::near:
            case Measure::rim: break;
        }
        const NearestPoint::Hit hit = target->Find(at.p, within);
        return hit.triangle >= 0 ? hit.distance : kInfinity;
    };

    double zero = spec.zero.value, one = spec.one.value;
    if (spec.zero.percent || spec.one.percent) {
        std::vector<float> all(m_texels.covered.size(), std::numeric_limits<float>::quiet_NaN());
        ForRanges(all.size(), [&](std::size_t first, std::size_t last) {
            for (std::size_t i = first; i < last; ++i) {
                if (Has(on, m_texels.covered[i])) all[i] = static_cast<float>(measured(texel_of(i)));
            }
        });
        std::erase_if(all, [](float v) { return std::isnan(v); });
        const auto below = [&all](double percent) {
            if (all.empty()) return 0.0;
            const auto place = all.begin() + std::lround(percent / 100.0 * static_cast<double>(all.size() - 1));
            std::ranges::nth_element(all, place);
            return static_cast<double>(*place);
        };
        if (spec.zero.percent) zero = below(spec.zero.value);
        if (spec.one.percent) one = below(spec.one.value);
    }

    std::vector<float> values(m_texels.covered.size(), 0.0f);
    std::vector<char> painted(m_texels.covered.size(), 0);
    ForRanges(values.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            if (!Has(on, m_texels.covered[i])) continue;
            painted[i] = 1;
            const Texel at = texel_of(i);
            double value = measured(at);
            if (spec.by > 0.0) value += spec.by * (2.0 * noise_at(at, *spec.grain) - 1.0);
            // Two percentages of a measure that is the same everywhere are one value: there is nothing to show.
            double mask = zero == one ? 0.0 : value < kInfinity ? std::clamp((value - zero) / (one - zero), 0.0, 1.0) : (one > zero ? 1.0 : 0.0);
            if (spec.round) {
                mask = std::sqrt(1.0 - (1.0 - mask) * (1.0 - mask));
            } else if (!spec.linear) {
                mask = mask * mask * (3.0 - 2.0 * mask);
            }
            if (veins && spec.tree->thin < 1.0 && mask > 0.0) {
                const auto share = [&](double thick) { return std::pow(thick / spec.tree->most, 0.7); };
                const double least = share(spec.tree->least);
                const double rise = least < 1.0 ? std::clamp((share(2.0 * at.vein.half) - least) / (1.0 - least), 0.0, 1.0) : 1.0;
                mask *= spec.tree->thin + (1.0 - spec.tree->thin) * rise;
            }
            if (spread && mask > 0.0 && mask < 1.0) {
                // Spots over the share of the grain that the mask is high. Their soft edge is narrower near 0 and 1,
                // where a wider one would be cut on one side and change that share.
                const double soft = std::min({0.35, 2.0 * mask, 2.0 - 2.0 * mask});
                double spot = std::clamp((mask - (*spread)(noise_at(at, *spec.speckle))) / soft + 0.5, 0.0, 1.0);
                spot = spot * spot * (3.0 - 2.0 * spot);
                mask += (spot - mask) * spec.speckled;
            }
            if (spec.strength != 1.0) mask *= spec.strength;
            for (const auto* other : times) mask *= (*other)[i];
            for (const auto* other : minus) mask *= 1.0 - (*other)[i];
            values[i] = static_cast<float>(mask);
        }
    });
    for (const auto* other : either) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            if ((*other)[i] <= values[i]) continue;
            values[i] = (*other)[i];
            painted[i] = 1;
        }
    }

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
    if (spec.zero.percent || spec.one.percent) out.report["between"] = Array{figures(zero), figures(one)};
    if (net) out.report["cells"] = static_cast<std::int64_t>(net->Count());
    if (tree) {
        out.report["tree"] = Object{{"trunks", static_cast<std::int64_t>(tree->trunks)}, {"ends", static_cast<std::int64_t>(tree->ends)},
                                    {"length_cm", figures(tree->length)}, {"reached", figures(tree->reached)}};
    }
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
        kept.insert(spec.either.begin(), spec.either.end());
    }
    Painter painter(inputs);
    std::vector<MaskImage> out;
    for (const MaskSpec& spec : recipe) out.push_back(painter.Paint(spec, kept.contains(spec.name)));
    return out;
}

}  // namespace uzp::surface
