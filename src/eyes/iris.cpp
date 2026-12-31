#include "eyes/iris.h"

#include <array>
#include <optional>

namespace uzp::eyes {

namespace {

/// The streams of chance (`Random`), one for each thing.
enum Stream : std::uint64_t { kRing = 100, kHollows, kBack, kWreath, kNet, kFinish, kFlecks, kEdge, kLumps, kLayers = 1000, kTissue = 2000 };

struct Hollow {
    double at, depth, length, width;
};

class Strands {
public:
    Strands(const Settings& settings, const Rings& rings, const Ground& ground, Sheet& sheet)
        : s_(settings), rings_(rings), ground_(ground), sheet_(sheet) {
        Random chance = Chance(kRing);
        const Field slow(chance, 7, 1), middle(chance, 23, 1), quick(chance, 61, 1);
        for (std::size_t i = 0; i <= kRound; ++i) {
            const double turns = static_cast<double>(i) / kRound;
            ring_.push_back(s_.collar * (1.0 + 0.20 * slow(turns, 0) + 0.16 * middle(turns, 0) + 0.10 * quick(turns, 0)));
        }
        // Places that are evenly spread along the ring half way, whatever the shape of the pupil.
        Point last = rings_.Place(0, 0.45);
        way_.push_back(0);
        for (std::size_t i = 1; i <= kRound; ++i) {
            const Point next = rings_.Place(kTurn * static_cast<double>(i) / kRound, 0.45);
            way_.push_back(way_.back() + Hypot(next.x - last.x, next.y - last.y));
            last = next;
        }
        Random hollows = Chance(kHollows);
        for (std::int64_t i = 0; i < s_.crypts + s_.slits; ++i) {
            const bool big = i < s_.crypts;
            Hollow h{};
            h.at = big ? Spread(hollows, i, s_.crypts) : Spread(hollows, i - s_.crypts, s_.slits);
            h.depth = s_.collar + (big ? hollows.Between(0.08, 0.40) : hollows.Between(-0.05, 0.60));
            h.length = big ? hollows.Between(0.10, 0.22) : hollows.Between(0.05, 0.13);
            h.width = big ? hollows.Between(0.035, 0.095) : hollows.Between(0.008, 0.026);
            hollows_.push_back(h);
        }
    }

    void Paint() {
        Back();
        //    many  wide    begins             ends          round  height strong tone   dent  alone
        Layer({420, 0.0130, {0.02, 0.03, 0.0}, {1.02, 0.02}, 0.25, 0.000, 0.75, -0.30, 0.50, 0.010});
        Layer({850, 0.0062, {0.00, 0.02, 0.0}, {1.02, 0.02}, 0.55, 0.006, 0.75, 0.05, 0.45, 0.012});
        Tissue(0.0085, 0.95, 0.012);
        Layer({700, 0.0042, {0.00, 0.01, 0.0}, {0.30, 0.08}, 0.20, 0.010, 0.85, 0.35, 0.42, 0.004});
        Layer({150, 0.0190, {0.02, 0.06, 0.8}, {0.96, 0.08}, 0.90, 0.006, 0.60, 0.20, 0.35, 0.014});
        Layer({360, 0.0095, {0.02, 0.05, 0.9}, {0.98, 0.08}, 0.95, 0.013, 0.80, 0.24, 0.48, 0.016});
        Tissue(0.0055, 0.80, 0.020);
        // The pale and thin ones on top. Much soft flesh leaves few of them, or they lie on it like hair; they begin spread out, so that
        // their tips draw no line at the ring.
        const double bare = Clip(1.6 - s_.tissue * 1.35, 0.25, 1.0);
        Layer({420 * bare, 0.0058, {0.02, 0.10, 0.9}, {0.94, 0.10}, 1.05, 0.022, 0.80, 0.42, 0.38, 0.018, 0.55, 0.30});
        Layer({600 * bare, 0.0024, {0.04, 0.14, 0.8}, {0.92, 0.12}, 1.00, 0.024, 0.50, 0.42, 0.18, 0.018, 0.65, 0.35});
        if (s_.wreath > 0.0) Wreath();
        Tissue(0.0036, 0.52, 0.024);
        Layer({150 * bare, 0.0042, {0.10, 0.12, 1.0}, {0.82, 0.16}, 1.10, 0.028, 0.70, 0.62, 0.32, 0.024, 0.75, 0.40});
        if (s_.net > 0.0) Net();
    }

private:
    static constexpr std::size_t kRound = 4000;
    static constexpr std::size_t kPoints = 46;

    struct Kind {
        double many, wide;
        std::array<double, 3> begins;  ///< depth, its spread, and how much of the ring's depth is added
        std::array<double, 2> ends;    ///< depth and its spread
        double round;                  ///< how much they part round the hollows
        double high, strong, tone, dent, alone;
        double sinks = 0.35;  ///< how much of them goes under in places
        double comes = 0.10;  ///< the part of their length over which they come up
    };

    Random Chance(std::uint64_t stream) const { return {static_cast<std::uint64_t>(s_.seed), stream}; }

    double Spread(Random& chance, std::int64_t i, std::int64_t count) const {
        const double k = (static_cast<double>(i) + chance.Between(-0.5, 0.5)) / static_cast<double>(count);
        const double want = (k - std::floor(k)) * way_.back();
        const auto at = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(std::ranges::upper_bound(way_, want) - way_.begin(), 1, kRound));
        const double step = way_[at] - way_[at - 1];
        return kTurn * (static_cast<double>(at - 1) + (step > 0 ? (want - way_[at - 1]) / step : 0.0)) / kRound;
    }
    double Ring(double angle) const {
        const double turns = angle / kTurn, x = (turns - std::floor(turns)) * kRound, k = std::min(std::floor(x), kRound - 1.0);
        const auto i = static_cast<std::size_t>(k);
        return ring_[i] + (ring_[i + 1] - ring_[i]) * (x - k);
    }

    /// Strands go round the hollows and gather at their sides. `sides` holds the side of each hollow on which the strand came to it,
    /// 0 before that. A strand that bends over to the other side meanwhile is pushed no further than one on the hollow's middle
    /// line, so that it is never thrown across where the hollow ends.
    double Part(double angle, double depth, double much, std::vector<double>& sides) const {
        sides.resize(hollows_.size(), 0.0);
        for (std::size_t i = 0; i < hollows_.size(); ++i) {
            const Hollow& h = hollows_[i];
            const double off = Turned(angle - h.at);
            const double along = (depth - h.depth) / h.length, q = off / (h.width * 5.0);
            if (along * along >= 1.0) continue;
            if (sides[i] == 0.0) sides[i] = off < 0.0 ? -1.0 : 1.0;
            if (q * q > 20.0) continue;
            const double room = Pow(1.0 - along * along, 1.2) * h.width * much;
            angle += sides[i] * std::min(std::sqrt(off * off + room * room) - sides[i] * off, room) * Exp(-q * q);
        }
        return angle;
    }

    /// From the back (-0.35) over the middle colour (0) to the palest (1).
    Rgb Tone(double tone) const {
        tone = Clip(tone, -0.35, 1.15);
        return tone < 0.0 ? s_.mid + (s_.mid - s_.deep) * tone : Mix(s_.mid, s_.light, tone);
    }

    void Back() {
        Random chance = Chance(kBack);
        const Field slow(chance, 26, 1.4), quick(chance, 90, 2.5);
        EachTexel([&](std::size_t at, double turns, double depth) {
            const Rgb colour = s_.deep * (0.42 + 0.53 * Clip(0.5 + 0.30 * slow(turns, depth) + 0.22 * quick(turns, depth)));
            Put(at, colour);
        });
    }

    void Layer(const Kind& kind) {
        const std::uint64_t stream = kLayers + layers_++ * 3;
        Random shared = Chance(stream), dealt = Chance(stream + 1);
        const Field bend7(shared, 7, 1.2), bend19(shared, 19, 2.2), bend48(shared, 48, 3.6), swell(shared, 90, 7), sink(shared, 60, 3),
            sink_long(shared, 170, 2.2), tone9(shared, 9, 1.6), tone31(shared, 31, 2.6), second13(shared, 13, 2), second70(shared, 70, 2),
            level(shared, 40, 3);
        const auto count = static_cast<std::int64_t>(kind.many * s_.strands);
        std::vector<double> places;
        for (std::int64_t i = 0; i < count; ++i) places.push_back(Spread(dealt, i, count));
        for (std::size_t i = places.size(); i > 1; --i) std::swap(places[i - 1], places[dealt.Below(i)]);
        const std::uint64_t own = dealt.Below(std::size_t{1} << 40);

        std::vector<Thread> threads(places.size());
        ForRows(places.size(), [&](std::size_t i) {
            Random chance(own + i, stream + 2);
            const double start = places[i], ring = Ring(start);
            const double begins = std::max(kind.begins[0] + ring * kind.begins[2] + chance.Normal(0, kind.begins[1]), -0.02);
            const double ends = std::min(kind.ends[0] + chance.Normal(0, kind.ends[1]), 1.04);
            const std::vector<double> alone = Winding(chance, kPoints, 6.0);
            // Not without end: one strand of five times the width stands over all others as a round plate.
            const double size = std::min(Exp(chance.Normal(-0.06, 0.50)), 2.2) * kind.wide * s_.thick;
            const double tone = kind.tone + s_.contrast * chance.Normal(0, 0.20);
            Thread& thread = threads[i];
            thread.dent = kind.dent * chance.Between(0.35, 1.1);
            thread.soft = true;
            std::vector<double> sides;
            for (std::size_t j = 0; j < kPoints; ++j) {
                const double x = static_cast<double>(j) / (kPoints - 1), depth = begins + (ends - begins) * x, from = start / kTurn;
                const double bend = 0.075 * bend7(from, depth) + 0.030 * bend19(from, depth) + 0.016 * bend48(from, depth) + alone[j] * kind.alone;
                const double angle = Part(start + bend * s_.wander * Smooth(depth, -0.05, 0.35), depth, kind.round, sides), turns = angle / kTurn;
                const double thins = Smooth(x, 0, kind.comes) * (1.0 - Smooth(x, 0.80, 1.0) * 0.75);
                Knot knot;
                const Point place = rings_.Place(angle, depth);
                knot.x = place.x;
                knot.y = place.y;
                knot.wide = size * (0.35 + 0.65 * thins) * (1.0 + 0.30 * swell(turns, depth)) * (0.55 + 0.45 * Smooth(depth, 0, 0.5));
                const double sinks = kind.sinks * Smooth(sink(turns, depth) * 0.6 + sink_long(turns, depth) * 0.7, -0.6, 0.9);
                knot.strong = Clip(kind.strong * thins * (1.0 - sinks));
                knot.high = kind.high + 0.004 * level(turns, depth);
                const double k = tone + s_.contrast * (0.26 * tone9(turns, depth) + 0.18 * tone31(turns, depth));
                const double inner = 1.0 - Smooth(depth + 0.09 * second13(turns, depth) + 0.05 * second70(turns, depth), ring * 0.75, ring * 0.75 + s_.inner_width);
                knot.colour = Mix(Tone(k), s_.inner * (0.70 + 0.55 * Clip(k, -0.3, 1.2)), inner * 0.85);
                thread.knots.push_back(knot);
            }
        });
        Lay(sheet_, threads);
    }

    /// Soft flesh over what is there: the strands below turn to a blur in it, more in one place and less in another, and the
    /// gaps between them fill. `spread` is how far it blurs, in half widths of the iris.
    void Tissue(double spread, double much, double level) {
        Random chance = Chance(kTissue + tissues_++);
        if (s_.tissue <= 0.0) return;
        const Field where(chance, 13, 1.5), streaks(chance, 48, 1.8), fine(chance, 210, 2.6), tone11(chance, 11, 1.3), tone70(chance, 70, 2.2);
        std::vector<float> colour = sheet_.colour;
        Plane high = sheet_.high;
        Blur(colour, sheet_.side, 3, std::max(spread * sheet_.scale, 0.3));
        Blur(high, sheet_.side, 1, std::max(spread * sheet_.scale, 0.3));
        EachTexel([&](std::size_t at, double turns, double depth) {
            const double k = Clip(s_.tissue * much * Smooth(0.6 * where(turns, depth) + 0.45 * streaks(turns, depth) + 0.2 * fine(turns, depth), -1.0, 0.7));
            const double tone = 1.05 + 0.10 * tone11(turns, depth) + 0.07 * tone70(turns, depth);
            for (std::size_t m = 0; m < 3; ++m) {
                float& c = sheet_.colour[at * 3 + m];
                c += (colour[at * 3 + m] * static_cast<float>(tone) - c) * static_cast<float>(k);
            }
            const auto to = static_cast<float>(high[at] + 0.25 * level * (0.6 + 0.4 * streaks(turns, depth)));
            sheet_.high[at] += (to - sheet_.high[at]) * static_cast<float>(k);
        });
    }

    /// How much a place lies over a hollow.
    double Over(double angle, double depth) const {
        double most = 0.0;
        for (const Hollow& h : hollows_) {
            const double along = (depth - h.depth) / (h.length * 0.9), q = Turned(angle - h.at) / (h.width * 1.2);
            if (along * along < 1.0 && q * q < 20.0) most = std::max(most, (1.0 - along * along) * Exp(-q * q));
        }
        return most;
    }

    /// The ring: a low soft band whose outer side hangs in lobes, and threads that run in it. All follow the one line of the band and
    /// lie side by side: threads with a slope of their own cross one another like hay. They fade over a hollow: a thread that parts
    /// there as the strands do stands still in its angle while its depth goes on, and ties itself into a knot.
    void Wreath() {
        constexpr std::size_t kCount = 90, kKnots = 60;
        Random chance = Chance(kWreath);
        const Field lobes(chance, 17, 1), wave(chance, 9, 1), broad(chance, 14, 1), sink(chance, 11, 1), grain(chance, 60, 6), tone(chance, 25, 2), frays(chance, 150, 1);
        const auto line = [&](double turns) {
            return Ring(turns * kTurn) * (0.92 + 0.12 * wave(turns, 0) + 0.34 * std::abs(double{lobes(turns, 0)}) + 0.05 * frays(turns, 0));
        };
        const auto shows = [&](double turns) { return Clip(0.62 + 0.55 * sink(turns, 0), 0.12, 1.0) * std::min(s_.wreath, 1.5); };
        EachTexel([&](std::size_t at, double turns, double depth) {
            const double off = depth - line(turns), wide = 0.034 * (1.0 + 0.35 * broad(turns, 0));
            // Steep to the pupil, long and flat to the rim: it is the edge of the upper layer.
            const double q = off / (off < 0.0 ? wide * 0.7 : wide * 1.7);
            if (q * q > 12.0) return;
            const double band = Exp(-q * q) * shows(turns) * (1.0 - 0.8 * Over(turns * kTurn, depth)), under = (off + wide * 1.6) / wide;
            const Rgb below = Get(at);
            const Rgb colour = Mix(below, Mix(below, s_.mid, 0.45) * (1.12 + 0.12 * grain(turns, depth)), band * 0.40);
            Put(at, colour * (1.0 - 0.10 * shows(turns) * Exp(-under * under)));
            sheet_.high[at] += static_cast<float>(0.012 * band);
        });
        std::vector<Thread> threads(kCount);
        for (std::size_t i = 0; i < kCount; ++i) {
            const double start = Spread(chance, static_cast<std::int64_t>(i), kCount), length = chance.Between(0.25, 0.80);
            const double row = 0.022 * chance.Normal() + 0.008, strong = chance.Between(0.15, 0.45), pale = chance.Between(-0.05, 0.40);
            const double size = 0.0078 * Exp(chance.Normal(0, 0.40)) * s_.thick;
            threads[i].dent = 0.22;
            threads[i].soft = true;
            for (std::size_t j = 0; j < kKnots; ++j) {
                const double x = static_cast<double>(j) / (kKnots - 1), a = start + x * length, turns = a / kTurn, depth = std::max(line(turns) + row, 0.03);
                const double much = Pow(Sin(kPi * x), 1.2) * strong * shows(turns) * (1.0 - 0.9 * Over(a, depth));
                const Point place = rings_.Place(a, depth);
                const Rgb colour = Mix(Tone(pale + 0.15 * tone(turns, depth)), s_.inner, 0.30);
                threads[i].knots.push_back({place.x, place.y, size, Clip(much), 0.024, colour});
            }
        }
        Lay(sheet_, threads);
    }

    /// The borders between scattered points, bent by noise.
    void Net() {
        Random chance = Chance(kNet);
        const Field x34(chance, 34, 5), x90(chance, 90, 11), y34(chance, 34, 5), y90(chance, 90, 11), fades(chance, 8, 2);
        struct Mesh {
            double cell, wide, much;
            std::size_t side;
            std::vector<std::vector<Point>> cells;
        };
        // Freely scattered, not one point a cell: that gives meshes of one size, like cracked mud.
        std::array<Mesh, 2> meshes{{{0.150, 0.0070, 1.0, 0, {}}, {0.062, 0.0036, 0.60, 0, {}}}};
        for (Mesh& mesh : meshes) {
            mesh.side = static_cast<std::size_t>(2.8 / mesh.cell) + 1;
            mesh.cells.resize(mesh.side * mesh.side);
            for (std::size_t i = 0; i < mesh.cells.size(); ++i) {
                const double x = chance.Unit() * static_cast<double>(mesh.side), y = chance.Unit() * static_cast<double>(mesh.side);
                mesh.cells[static_cast<std::size_t>(y) * mesh.side + static_cast<std::size_t>(x)].push_back({x * mesh.cell - 1.4, y * mesh.cell - 1.4});
            }
        }
        EachTexel([&](std::size_t at, double turns, double depth) {
            const double x = sheet_.x[at] + 0.022 * x34(turns, depth) + 0.010 * x90(turns, depth);
            const double y = sheet_.y[at] + 0.022 * y34(turns, depth) + 0.010 * y90(turns, depth);
            double line = 0.0;
            for (const Mesh& mesh : meshes) {
                double nearest = 1e9, next = 1e9;
                const auto row = static_cast<std::ptrdiff_t>(std::floor((y + 1.4) / mesh.cell)), column = static_cast<std::ptrdiff_t>(std::floor((x + 1.4) / mesh.cell));
                const auto last = static_cast<std::ptrdiff_t>(mesh.side) - 1;
                for (std::ptrdiff_t r = std::max<std::ptrdiff_t>(row - 3, 0); r <= std::min(row + 3, last); ++r) {
                    for (std::ptrdiff_t c = std::max<std::ptrdiff_t>(column - 3, 0); c <= std::min(column + 3, last); ++c) {
                        for (const Point& p : mesh.cells[static_cast<std::size_t>(r) * mesh.side + static_cast<std::size_t>(c)]) {
                            const double d = (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y);
                            if (d < nearest) {
                                next = nearest;
                                nearest = d;
                            } else {
                                next = std::min(next, d);
                            }
                        }
                    }
                }
                line = std::max(line, mesh.much * (1.0 - Smooth(std::sqrt(next) - std::sqrt(nearest), mesh.wide * 0.4, mesh.wide * 2.2)));
            }
            line *= Smooth(depth, 0.12, 0.55) * Smooth(fades(turns, depth), -0.25, 1.1) * s_.net;
            Put(at, Mix(Get(at), s_.deep * 0.35, line * 0.85));
            sheet_.high[at] -= static_cast<float>(line * 0.012);
        });
    }

    template <typename Body>
    void EachTexel(const Body& body) const {
        ForRows(sheet_.side, [&](std::size_t r) {
            for (std::size_t at = r * sheet_.side; at < (r + 1) * sheet_.side; ++at) {
                if (Hypot(sheet_.x[at], sheet_.y[at]) < kOuter) body(at, ground_.turns[at], ground_.depth[at]);
            }
        });
    }
    Rgb Get(std::size_t at) const { return {sheet_.colour[at * 3], sheet_.colour[at * 3 + 1], sheet_.colour[at * 3 + 2]}; }
    void Put(std::size_t at, Rgb c) {
        sheet_.colour[at * 3] = static_cast<float>(c.r);
        sheet_.colour[at * 3 + 1] = static_cast<float>(c.g);
        sheet_.colour[at * 3 + 2] = static_cast<float>(c.b);
    }

    const Settings& s_;
    const Rings& rings_;
    const Ground& ground_;
    Sheet& sheet_;
    std::vector<double> ring_, way_;
    std::vector<Hollow> hollows_;
    std::uint64_t layers_ = 0, tissues_ = 0;
};

}  // namespace

void PaintStrands(const Settings& settings, const Rings& rings, const Ground& ground, Sheet& sheet) { Strands(settings, rings, ground, sheet).Paint(); }

void FinishIris(const Settings& s, const Rings& rings, const Ground& ground, Sheet& sheet, Plane& hole, Plane& dark) {
    const auto seed = static_cast<std::uint64_t>(s.seed);
    Random chance(seed, kFinish);
    const Field bends(chance, 40, 3), hair420(chance, 420, 4), hair230(chance, 230, 3), slow(chance, 4, 1.4);
    const Field warm5(chance, 5, 1.6), warm13(chance, 13, 3), quick(chance, 31, 1), spot(chance, 150, 5);
    const Field rim5(chance, 5, 1.2), rim40(chance, 40, 1.5), rim130(chance, 130, 2);
    std::vector<Field> waves, breaks;
    for (int k = 0; k < 4; ++k) {
        waves.emplace_back(chance, 6 + k, 1.0);
        breaks.emplace_back(chance, 5 + k, 1.0);
    }
    Random edge(seed, kEdge);
    const Field edge9(edge, 9, 1), edge27(edge, 27, 1), edge80(edge, 80, 1), bead64(edge, 64, 1), bead120(edge, 120, 1), beads(edge, 90, 14);

    struct Fleck {
        Point at;
        double wide, much;
    };
    std::vector<Fleck> flecks;
    Random spots(seed, kFlecks);
    for (std::int64_t i = 0; i < s.flecks; ++i) {
        const double angle = spots.Between(0, kTurn), depth = spots.Between(0.25, 0.85), wide = spots.Between(0.018, 0.060);
        flecks.push_back({rings.Place(angle, depth), wide, spots.Between(0.45, 0.85)});
    }
    struct Lump {
        Point at;
        double wide, squeeze, tone;
    };
    std::vector<Lump> lumps;
    Random hangs(seed, kLumps);
    for (std::int64_t i = 0; i < s.granules; ++i) {
        const bool above = hangs.Unit() < 0.66;
        const double angle = (above ? kPi / 2 : -kPi / 2) + hangs.Normal(0, 0.52), wide = hangs.Between(0.020, 0.052) * (above ? 1.15 : 0.8);
        const double depth = hangs.Normal(above ? -0.02 : 0.01, 0.045);
        const double squeeze = hangs.Between(0.8, 1.2), tone = hangs.Between(0.70, 1.20);
        lumps.push_back({rings.Place(angle, depth), wide, squeeze, tone});
    }
    const Rgb warm = s.inner * (0.6 / std::max({s.inner.r, s.inner.g, s.inner.b, 0.01})) + Rgb{0.5, 0.5, 0.5};

    ForRows(sheet.side, [&](std::size_t row) {
        for (std::size_t at = row * sheet.side; at < (row + 1) * sheet.side; ++at) {
            const double x = sheet.x[at], y = sheet.y[at], r = Hypot(x, y);
            if (r >= kOuter) continue;
            const double a = ground.turns[at], t = ground.depth[at], middle = ground.middle[at], fine = ground.fine[at];
            Rgb c{sheet.colour[at * 3], sheet.colour[at * 3 + 1], sheet.colour[at * 3 + 2]};
            double high = sheet.high[at];

            const double hair = 0.5 * hair420(a + 0.02 / kTurn * bends(a, t), t) + 0.4 * hair230(a, t);
            c = c * (1.0 + 0.09 * hair + 0.12 * slow(a, t) + 0.08 * ground.slow[at] + 0.05 * middle);
            c = Mix(c, c * warm, Smooth(warm5(a, t) * 0.7 + warm13(a, t) * 0.45, -0.1, 1.0) * s.mottle);

            constexpr std::array<double, 4> kFurrows{0.60, 0.72, 0.83, 0.91};
            double furrow = 0.0;
            for (std::size_t k = 0; k < 4; ++k) {
                const double q = (t - kFurrows[k] - 0.030 * waves[k](a, 0) - 0.008 * quick(a, 0)) / 0.022;
                if (q * q < 20.0) furrow += Exp(-q * q) * Smooth(breaks[k](a, 0), -0.25, 0.6);
            }
            c = c * (1.0 - 0.30 * s.furrows * furrow);
            high -= 0.010 * s.furrows * furrow;

            for (const Fleck& fleck : flecks) {
                const double q = Hypot(x - fleck.at.x, y - fleck.at.y) / fleck.wide;
                if (q > 6.0) continue;
                c = Mix(c, c * (s.deep * 0.7 + Rgb{0.12, 0.12, 0.12}), (1.0 - Smooth(q + 0.9 * middle + 0.5 * fine + 0.7 * spot(a, t), 0.2, 1.7)) * fleck.much);
            }

            const double wide = s.rim_width * (1.0 + 0.30 * rim5(a, t) + 0.22 * rim40(a, t) + 0.16 * rim130(a, t));
            const double shade = Pow(Smooth(r, 1.0 - std::max(wide, 0.0) * 2.0, 1.0), 1.6) * 0.88;
            c = Mix(c, s.rim, shade);
            dark[at] = static_cast<float>(shade);

            const double t0 = t - s.ragged * (1.2 * edge9(a, 0) + edge27(a, 0) + 0.8 * edge80(a, 0));
            const double bead = s.ruff * Clip(0.75 + 0.7 * bead64(a, 0) + 0.5 * bead120(a, 0), 0.15, 1.8);
            const double ruff = 1.0 - Smooth(t0, bead * 0.55, bead * 1.5);
            c = Mix(c, s.rim * (0.85 + 0.5 * beads(a, t)), ruff * 0.92);
            c = c * (1.0 - 0.35 * Exp(-std::max(t0, 0.0) / 0.06));
            high += 0.020 * ruff * Smooth(t0, -0.005, bead * 0.5);
            double open = 1.0 - Smooth(t0, -0.010, 0.012);

            double lump = 0.0, crest = 0.0, tone = 1.0;  // the height of the highest one, and how near its top this is, 0 to 1
            for (const Lump& each : lumps) {
                const double ex = x - each.at.x, ey = (y - each.at.y) * each.squeeze;
                if (std::abs(ex) > each.wide * 1.8 || std::abs(ey) > each.wide * 1.8) continue;
                const double q = (ex * ex + ey * ey) / (each.wide * each.wide) * (1.0 + 0.22 * middle) + 0.05 * fine;
                const double up = std::sqrt(Clip(1.0 - q));
                if (up * each.wide > lump) {
                    lump = up * each.wide;
                    crest = up;
                    tone = each.tone;
                }
            }
            if (lump > 0.0) {
                const double on = Smooth(lump, 0.0, 0.010);
                c = Mix(c, (s.rim * 1.2 + s.deep * 0.30) * (tone * (1.0 + 0.30 * fine + 0.12 * middle) * (0.35 + 0.95 * crest * crest + 0.45 * Pow(crest, 8.0))), on);
                if (on > 0.5) high = lump * 1.3 + 0.03;
                open *= 1.0 - on;
            }
            c = Mix(c, s.hole, open);
            hole[at] = static_cast<float>(open);
            sheet.high[at] = static_cast<float>(high);
            sheet.colour[at * 3] = static_cast<float>(c.r);
            sheet.colour[at * 3 + 1] = static_cast<float>(c.g);
            sheet.colour[at * 3 + 2] = static_cast<float>(c.b);
        }
    });
}

}  // namespace uzp::eyes
