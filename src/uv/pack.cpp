#include "uv/pack.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>

namespace uzp::uv {

namespace {

constexpr int kGrid = 1024;
constexpr std::size_t kWords = kGrid / 64;
using Row = std::array<std::uint64_t, kWords>;

/// Cells [first, last] of one row.
struct Run {
    int row, first, last;
};

struct Mask {
    int width = 0;
    int height = 0;
    std::vector<Run> runs;
};

void Set(Row& row, int first, int last) {
    first = std::max(first, 0);
    last = std::min(last, kGrid - 1);
    for (int x = first; x <= last;) {
        const int end = std::min(last, x | 63);
        const std::uint64_t bits = (end - x == 63) ? ~std::uint64_t{0} : ((std::uint64_t{1} << (end - x + 1)) - 1);
        row[static_cast<std::size_t>(x / 64)] |= bits << (x % 64);
        x = end + 1;
    }
}

/// out |= row, moved `by` cells towards 0.
void OrShifted(Row& out, const Row& row, int by) {
    const auto words = static_cast<std::size_t>(by / 64);
    const int bits = by % 64;
    if (bits == 0) {
        for (std::size_t w = 0; w + words < kWords; ++w) out[w] |= row[w + words];
        return;
    }
    for (std::size_t w = 0; w + words < kWords; ++w) {
        std::uint64_t v = row[w + words] >> bits;
        if (w + words + 1 < kWords) v |= row[w + words + 1] << (64 - bits);
        out[w] |= v;
    }
}

/// Every cell the island touches at `scale` cells per unit, from its lower left corner.
Mask Rasterize(const std::vector<UvTri>& uv, Vec2 low, double scale) {
    Mask out;
    double wide = 0.0, high = 0.0;
    for (const UvTri& t : uv) {
        for (const Vec2 p : t) {
            wide = std::max(wide, (p.x - low.x) * scale);
            high = std::max(high, (p.y - low.y) * scale);
        }
    }
    out.width = static_cast<int>(std::floor(wide)) + 1;
    out.height = static_cast<int>(std::floor(high)) + 1;
    if (out.width > kGrid || out.height > kGrid) return out;
    std::vector<Row> rows(static_cast<std::size_t>(out.height), Row{});
    for (const UvTri& t : uv) {
        std::array<Vec2, 3> p;
        for (std::size_t k = 0; k < 3; ++k) p[k] = (t[k] - low) * scale;
        const double y0 = std::min({p[0].y, p[1].y, p[2].y}), y1 = std::max({p[0].y, p[1].y, p[2].y});
        const int last = std::min(static_cast<int>(std::floor(y1)), out.height - 1);
        for (int y = std::max(static_cast<int>(std::floor(y0)), 0); y <= last; ++y) {
            // The part of the triangle in the band [y, y + 1]: its corners there and its edges' crossings.
            double x0 = std::numeric_limits<double>::infinity(), x1 = -x0;
            const auto reach = [&](double x) {
                x0 = std::min(x0, x);
                x1 = std::max(x1, x);
            };
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec2 a = p[k], b = p[(k + 1) % 3];
                if (a.y >= y && a.y <= y + 1) reach(a.x);
                for (const double at : {static_cast<double>(y), y + 1.0}) {
                    if ((a.y < at) != (b.y < at)) reach(a.x + (b.x - a.x) * (at - a.y) / (b.y - a.y));
                }
            }
            if (x0 <= x1) {
                Set(rows[static_cast<std::size_t>(y)], static_cast<int>(std::floor(x0 - 1e-9)),
                    static_cast<int>(std::floor(x1 + 1e-9)));
            }
        }
    }
    for (int y = 0; y < out.height; ++y) {
        const Row& row = rows[static_cast<std::size_t>(y)];
        for (int x = 0; x < kGrid;) {
            const std::uint64_t on = row[static_cast<std::size_t>(x / 64)] >> (x % 64);
            if (on == 0) {
                x = (x | 63) + 1;
                continue;
            }
            x += std::countr_zero(on);
            const int first = x;
            while (x < kGrid && (row[static_cast<std::size_t>(x / 64)] >> (x % 64) & 1)) ++x;
            out.runs.push_back({y, first, x - 1});
        }
    }
    return out;
}

struct Place {
    int x = 0;
    int y = 0;
};

class Sheet {
public:
    Sheet(double gap, int border) : border_(border), taken_(static_cast<std::size_t>(kGrid), Row{}) {
        // Two cells `d` apart hold points nearer than the gap when max(d - 1, 0), per axis, is.
        for (int dy = 0; std::max(dy - 1, 0) < gap; ++dy) {
            const double y = std::max(dy - 1, 0);
            int dx = 0;
            while (std::hypot(std::max(dx, 0), y) < gap) ++dx;
            grow_.push_back(dx);
        }
    }

    std::optional<Place> Find(const Mask& mask, int rule) const {
        const int most_x = kGrid - border_ - mask.width, most_y = kGrid - border_ - mask.height;
        if (most_x < border_ || most_y < border_) return std::nullopt;
        std::vector<Row> blocked(static_cast<std::size_t>(most_y - border_ + 1), Row{});
        for (const Run& run : mask.runs) {
            const int length = run.last - run.first + 1;
            for (int y = border_; y <= most_y; ++y) {
                const std::size_t at = static_cast<std::size_t>(y + run.row);
                if (!used_[at]) continue;
                Row smear = taken_[at];
                int have = 1;
                while (have * 2 <= length) {
                    OrShifted(smear, Row(smear), have);
                    have *= 2;
                }
                if (have < length) OrShifted(smear, Row(smear), length - have);
                OrShifted(blocked[static_cast<std::size_t>(y - border_)], smear, run.first);
            }
        }
        std::optional<Place> best;
        double least = std::numeric_limits<double>::infinity();
        for (int y = border_; y <= most_y; ++y) {
            const Row& row = blocked[static_cast<std::size_t>(y - border_)];
            int x = border_;
            while (x <= most_x) {
                const std::uint64_t open = ~row[static_cast<std::size_t>(x / 64)] >> (x % 64);
                if (open != 0) {
                    x += std::countr_zero(open);
                    break;
                }
                x = (x | 63) + 1;
            }
            if (x > most_x) continue;
            const double right = x + mask.width, top = y + mask.height;
            const double cost = rule == 0   ? y * 1.0 * kGrid + x
                                : rule == 1 ? x * 1.0 * kGrid + y
                                : rule == 2 ? std::max(right, top) * kGrid + x + y
                                            : top + 0.3 * right;
            if (cost < least) {
                least = cost;
                best = Place{x, y};
            }
        }
        return best;
    }

    void Take(const Mask& mask, Place place) {
        for (const Run& run : mask.runs) {
            for (int dy = 1 - static_cast<int>(grow_.size()); dy < static_cast<int>(grow_.size()); ++dy) {
                const int y = place.y + run.row + dy;
                if (y < 0 || y >= kGrid) continue;
                const int by = grow_[static_cast<std::size_t>(std::abs(dy))];
                Set(taken_[static_cast<std::size_t>(y)], place.x + run.first - by, place.x + run.last + by);
                used_[static_cast<std::size_t>(y)] = true;
            }
        }
    }

private:
    int border_;
    std::vector<int> grow_;  // by row distance, the cells kept free on each side
    std::vector<Row> taken_;
    std::array<bool, kGrid> used_{};
};

/// A small generator whose sequence is the same everywhere.
class Random {
public:
    explicit Random(std::uint64_t seed) : state_(seed * 0x9E3779B97F4A7C15ull + 0xD1B54A32D192ED03ull) {}
    double Uniform() {
        state_ += 0x9E3779B97F4A7C15ull;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return static_cast<double>((z ^ (z >> 31)) >> 11) * 0x1.0p-53;
    }

private:
    std::uint64_t state_;
};

struct Result {
    double scale = 0.0;  // cells per unit
    std::vector<Place> place;
};

}  // namespace

Packing Pack(const std::vector<Island>& islands, const PackOptions& options, unsigned workers) {
    const double cell = static_cast<double>(options.sheet) / kGrid;
    const int border = static_cast<int>(std::ceil(options.border / cell));
    const std::size_t count = islands.size();
    std::vector<Vec2> low(count);
    std::vector<double> area(count, 0.0), height(count, 0.0);
    double total = 0.0, widest = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        Vec2 least = islands[i].uv.at(0)[0], most = least;
        for (const UvTri& t : islands[i].uv) {
            area[i] += Cross(t[1] - t[0], t[2] - t[0]) / 2.0;
            for (const Vec2 p : t) {
                least = {std::min(least.x, p.x), std::min(least.y, p.y)};
                most = {std::max(most.x, p.x), std::max(most.y, p.y)};
            }
        }
        low[i] = least;
        height[i] = most.y - least.y;
        total += area[i];
        widest = std::max({widest, most.x - least.x, most.y - least.y});
    }
    const auto lay = [&](const std::vector<std::size_t>& order, double scale, int rule) -> std::optional<Result> {
        Sheet sheet(options.gap / cell, border);
        Result out{scale, std::vector<Place>(count)};
        for (const std::size_t i : order) {
            const Mask mask = Rasterize(islands[i].uv, low[i], scale);
            const std::optional<Place> place = sheet.Find(mask, rule);
            if (!place) return std::nullopt;
            sheet.Take(mask, *place);
            out.place[i] = *place;
        }
        return out;
    };
    const double first = std::min(kGrid * std::sqrt(0.4 / total), (kGrid - 2.0 * border - 1.0) / widest);
    std::vector<Result> found(static_cast<std::size_t>(options.searches));
    ParallelFor(found.size(), workers, [&](std::size_t s) {
        Random random(s + 1);
        Result& best = found[s];
        const std::vector<double>& key = s % 2 ? height : area;
        std::vector<std::size_t> order(count);
        double start = first, grow = 1.03;
        bool fresh = true;
        int rule = 0;
        for (int tries = 0; tries < options.tries || (best.place.empty() && tries < 4 * options.tries); ++tries) {
            if (fresh) {
                std::vector<double> rank(count);
                for (std::size_t i = 0; i < count; ++i) {
                    const double noise = tries == 0 ? 0.0 : 0.6 * (random.Uniform() + random.Uniform() - 1.0);
                    rank[i] = key[i] * std::exp(noise);
                }
                std::iota(order.begin(), order.end(), std::size_t{0});
                std::stable_sort(order.begin(), order.end(), [&](std::size_t x, std::size_t y) { return rank[x] > rank[y]; });
                rule = static_cast<int>(s / 2 + static_cast<std::size_t>(tries == 0 ? 0.0 : random.Uniform() * 4.0)) % 4;
                grow = 1.03;
                fresh = false;
            }
            const double scale = best.place.empty() ? start : best.scale * grow;
            if (std::optional<Result> laid = lay(order, scale, rule)) {
                best = std::move(*laid);
            } else if (best.place.empty()) {
                start *= 0.95;
                fresh = true;
            } else {
                grow = std::sqrt(grow);
                fresh = grow < 1.004;
            }
        }
    });
    const Result* best = &found[0];
    for (const Result& r : found) {
        if (r.scale > best->scale && !r.place.empty()) best = &r;
    }
    if (best->place.empty()) throw UvError("the islands do not fit on the sheet with this gap and border");
    Packing out;
    out.scale = best->scale / kGrid;
    for (std::size_t i = 0; i < count; ++i) {
        out.offset.push_back(Vec2{best->place[i].x / static_cast<double>(kGrid), best->place[i].y / static_cast<double>(kGrid)} -
                             low[i] * out.scale);
    }
    return out;
}

}  // namespace uzp::uv
