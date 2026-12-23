// The cameras of a look that find their place by themselves (look.h `LookScene`).

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <utility>

#include "preview/look.h"
#include "preview/visibility.h"

namespace uzp::preview {

namespace {

using Vec = std::array<double, 3>;
constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr double kDegree = std::numbers::pi / 180.0;

Vec Add(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec Sub(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec Mul(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double Dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec Cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double Length(const Vec& a) { return std::sqrt(Dot(a, a)); }

struct Axes {
    Vec right, up, back;  ///< `back`: from the model to the camera
};
Axes AxesOf(double azimuth, double elevation) {
    const double a = azimuth * kDegree, e = elevation * kDegree;
    Axes out;
    out.right = {std::cos(a), 0.0, -std::sin(a)};
    out.back = {std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e)};
    out.up = Cross(out.back, out.right);
    return out;
}

/// What a camera sees of some points: the middle of them on its plane, and how wide it must be.
struct Frame {
    double low_x = kInfinity, low_y = kInfinity, low_z = kInfinity, high_x = -kInfinity, high_y = -kInfinity, high_z = -kInfinity;
    void Add(const Axes& axes, const Vec& p) {
        const double x = Dot(axes.right, p), y = Dot(axes.up, p), z = Dot(axes.back, p);
        low_x = std::min(low_x, x), high_x = std::max(high_x, x);
        low_y = std::min(low_y, y), high_y = std::max(high_y, y);
        low_z = std::min(low_z, z), high_z = std::max(high_z, z);
    }
    void To(LookView& view, const Axes& axes, double aspect, double margin) const {
        view.centre = preview::Add(preview::Add(Mul(axes.right, 0.5 * (low_x + high_x)), Mul(axes.up, 0.5 * (low_y + high_y))), Mul(axes.back, 0.5 * (low_z + high_z)));
        view.width = std::max(high_x - low_x, (high_y - low_y) / aspect) * margin;
    }
};

struct Box {
    Vec low{kInfinity, kInfinity, kInfinity}, high{-kInfinity, -kInfinity, -kInfinity};
    void Add(const Vec& p) {
        for (std::size_t k = 0; k < 3; ++k) low[k] = std::min(low[k], p[k]), high[k] = std::max(high[k], p[k]);
    }
    [[nodiscard]] double Size() const { return Length(Sub(high, low)); }
    [[nodiscard]] double Gap(const Box& other) const {
        Vec apart{};
        for (std::size_t k = 0; k < 3; ++k) apart[k] = std::max({0.0, other.low[k] - high[k], low[k] - other.high[k]});
        return Length(apart);
    }
};

std::uint32_t RootOf(std::vector<std::uint32_t>& of, std::uint32_t i) {
    while (of[i] != i) i = of[i] = of[of[i]];
    return i;
}

}  // namespace

CameraPose PoseOf(const LookView& view, double aspect, double behind) {
    const Axes axes = AxesOf(view.azimuth, view.elevation);
    CameraPose pose;
    pose.eye = Add(view.centre, Mul(axes.back, behind));
    pose.right = axes.right;
    pose.up = axes.up;
    pose.forward = Mul(axes.back, -1.0);
    pose.orthographic = true;
    pose.orthographicHeight = view.width * aspect;
    return pose;
}

LookScene::LookScene(const mesh::TexturingMesh& mesh) {
    const std::vector<float> corners = WorldCorners(mesh);
    m_bvh = VisibilityBvhOf(corners);
    triangles.reserve(corners.size() / 9);
    Box box;
    // The same place is one point, whichever object or corner it belongs to.
    std::map<std::array<float, 3>, std::uint32_t> places;
    std::size_t at = 0;
    for (const mesh::Object& object : mesh.objects) {
        const mesh::Matrix4& m = object.transform;
        const bool mirrored = Dot({m[0], m[1], m[2]}, Cross({m[4], m[5], m[6]}, {m[8], m[9], m[10]})) < 0.0;
        for (const mesh::Triangle& triangle : object.triangles) {
            Triangle out;
            for (std::size_t k = 0; k < 3; ++k) {
                const std::array<float, 3> p{corners[at] + 0.0f, corners[at + 1] + 0.0f, corners[at + 2] + 0.0f};
                at += 3;
                out.corners[k] = {p[0], p[1], p[2]};
                out.points[k] = places.try_emplace(p, static_cast<std::uint32_t>(places.size())).first->second;
                out.uv[k] = mesh.corners[triangle.corners[k]].uv0;
                box.Add(out.corners[k]);
            }
            out.normal = Mul(Cross(Sub(out.corners[1], out.corners[0]), Sub(out.corners[2], out.corners[0])), mirrored ? -1.0 : 1.0);
            out.material = mesh.corners[triangle.corners[0]].material;
            triangles.push_back(out);
        }
    }
    diagonal = triangles.empty() ? 0.0 : box.Size();
}

LookView LookScene::Whole(std::string name, double azimuth, double elevation, double aspect) const {
    LookView view{std::move(name), azimuth, elevation, {}, 0.0};
    const Axes axes = AxesOf(azimuth, elevation);
    Frame frame;
    for (const Triangle& t : triangles) {
        for (const Vec& p : t.corners) frame.Add(axes, p);
    }
    frame.To(view, axes, aspect, 1.05);
    return view;
}

bool LookScene::Blocked(const Vec& from, const Vec& way, std::uint32_t self) const {
    const auto real = [](std::uint32_t word) { return static_cast<double>(std::bit_cast<float>(word)); };
    std::array<std::uint32_t, kBvhMaxDepth + 1> stack{};
    std::size_t depth = 0;
    if (!m_bvh->nodes.empty()) stack[depth++] = 0;
    while (depth > 0) {
        const std::uint32_t* node = &m_bvh->nodes[std::size_t{stack[--depth]} * kBvhNodeWords];
        double near = 0.0, far = kInfinity;
        for (std::size_t k = 0; k < 3; ++k) {
            const double low = real(node[k]), high = real(node[k + 4]);
            if (way[k] == 0.0) {
                if (from[k] < low || from[k] > high) far = -1.0;
                continue;
            }
            const double one = (low - from[k]) / way[k], two = (high - from[k]) / way[k];
            near = std::max(near, std::min(one, two));
            far = std::min(far, std::max(one, two));
        }
        if (near > far * (1.0 + 1e-9)) continue;
        const std::uint32_t first = node[3], count = node[7];
        if (count == 0) {
            stack[depth++] = first;
            stack[depth++] = first + 1;
            continue;
        }
        for (std::uint32_t i = first; i < first + count; ++i) {
            const std::uint32_t* o = &m_bvh->occluders[std::size_t{i} * kOccluderWords];
            if (o[3] == self) continue;
            const Vec a{real(o[0]), real(o[1]), real(o[2])}, b{real(o[4]), real(o[5]), real(o[6])}, c{real(o[8]), real(o[9]), real(o[10])};
            const Vec ab = Sub(b, a), ac = Sub(c, a), p = Cross(way, ac), to = Sub(from, a);
            const double det = Dot(ab, p);
            if (det == 0.0) continue;
            const double u = Dot(to, p) / det;
            const Vec q = Cross(to, ab);
            const double v = Dot(way, q) / det;
            if (u >= 0.0 && v >= 0.0 && u + v <= 1.0 && Dot(ac, q) / det > 0.0) return true;
        }
    }
    return false;
}

std::vector<LookView> LookScene::Close(const std::string& name, const std::vector<std::uint32_t>& chosen, std::size_t most, double aspect) const {
    struct Piece {
        Box box;
        double area = 0.0;
        std::vector<std::uint32_t> triangles;
    };
    // The connected pieces of the triangles, the largest first.
    std::map<std::uint32_t, std::uint32_t> known;  // a point -> a triangle of `chosen` that has it
    std::vector<std::uint32_t> of(chosen.size());
    std::iota(of.begin(), of.end(), 0u);
    for (std::uint32_t i = 0; i < chosen.size(); ++i) {
        for (const std::uint32_t point : triangles[chosen[i]].points) {
            const auto [found, added] = known.try_emplace(point, i);
            if (!added) of[RootOf(of, i)] = RootOf(of, found->second);
        }
    }
    std::map<std::uint32_t, Piece> by_root;
    for (std::uint32_t i = 0; i < chosen.size(); ++i) {
        Piece& piece = by_root[RootOf(of, i)];
        const Triangle& t = triangles[chosen[i]];
        for (const Vec& p : t.corners) piece.box.Add(p);
        piece.area += 0.5 * Length(t.normal);
        piece.triangles.push_back(chosen[i]);
    }
    std::vector<Piece> pieces;
    for (auto& [root, piece] : by_root) pieces.push_back(std::move(piece));
    const auto larger = [](const Piece& a, const Piece& b) { return a.area > b.area; };
    std::ranges::stable_sort(pieces, larger);
    constexpr std::size_t kMostPieces = 2000;
    if (pieces.size() > kMostPieces) pieces.resize(kMostPieces);

    // Pieces that lie together are one group: the teeth of a jaw, the nails of a hand.
    std::vector<std::uint32_t> group(pieces.size());
    std::iota(group.begin(), group.end(), 0u);
    for (std::uint32_t i = 0; i < pieces.size(); ++i) {
        for (std::uint32_t j = i + 1; j < pieces.size(); ++j) {
            const double within = std::min(3.0 * std::max(pieces[i].box.Size(), pieces[j].box.Size()), 0.05 * diagonal);
            if (pieces[i].box.Gap(pieces[j].box) <= within) group[RootOf(group, j)] = RootOf(group, i);
        }
    }
    std::map<std::uint32_t, Piece> joined;
    for (std::uint32_t i = 0; i < pieces.size(); ++i) {
        Piece& all = joined[RootOf(group, i)];
        all.box.Add(pieces[i].box.low), all.box.Add(pieces[i].box.high);
        all.area += pieces[i].area;
        all.triangles.insert(all.triangles.end(), pieces[i].triangles.begin(), pieces[i].triangles.end());
    }
    std::vector<Piece> groups;
    for (auto& [root, piece] : joined) {
        if (piece.box.Size() <= 0.6 * diagonal && piece.area > 0.0) groups.push_back(std::move(piece));
    }
    std::ranges::stable_sort(groups, larger);
    if (groups.size() > most) groups.resize(most);

    std::vector<LookView> out;
    for (const Piece& piece : groups) {
        // Places spread evenly over the group's area.
        constexpr std::size_t kPlaces = 200;
        struct Place {
            Vec p, normal;
            std::uint32_t triangle = 0;
        };
        std::vector<Place> places;
        double passed = 0.0;
        for (const std::uint32_t t : piece.triangles) {
            const Triangle& triangle = triangles[t];
            const double area = 0.5 * Length(triangle.normal);
            if (area == 0.0) continue;
            const Vec normal = Mul(triangle.normal, 0.5 / area);
            for (passed += area; static_cast<double>(places.size()) + 0.5 <= passed / piece.area * kPlaces;) {
                const double i = static_cast<double>(places.size()), one = std::sqrt(std::fmod((i + 0.5) * 0.7548776662466927, 1.0)), two = std::fmod((i + 0.5) * 0.5698402909980532, 1.0);
                const Vec p = Add(Add(Mul(triangle.corners[0], 1.0 - one), Mul(triangle.corners[1], one * (1.0 - two))), Mul(triangle.corners[2], one * two));
                places.push_back({Add(p, Mul(normal, 1e-5 * diagonal)), normal, t});
            }
        }
        LookView view{name + "-" + std::to_string(out.size() + 1), 0.0, 10.0, {}, 0.0};
        double best = -1.0;
        for (const double elevation : {10.0, 40.0, -15.0}) {
            for (int turn = 0; turn < 12; ++turn) {
                const double azimuth = turn <= 6 ? 30.0 * turn : 30.0 * turn - 360.0;
                const Vec back = AxesOf(azimuth, elevation).back;
                double seen = 0.0;
                for (const Place& place : places) {
                    const double facing = Dot(place.normal, back);
                    if (facing > 0.0 && !Blocked(place.p, back, place.triangle)) seen += facing;
                }
                if (seen > best) best = seen, view.azimuth = azimuth, view.elevation = elevation;
            }
        }
        const Axes axes = AxesOf(view.azimuth, view.elevation);
        Frame frame;
        for (const std::uint32_t t : piece.triangles) {
            for (const Vec& p : triangles[t].corners) frame.Add(axes, p);
        }
        frame.To(view, axes, aspect, 1.2);
        view.width = std::max(view.width, 1e-3 * diagonal);
        out.push_back(std::move(view));
    }
    return out;
}

}  // namespace uzp::preview
