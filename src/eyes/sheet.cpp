#include "eyes/sheet.h"

namespace uzp::eyes {

namespace {

constexpr std::size_t kBand = 32;  ///< rows that one processor thread draws at a time

struct Piece {
    float x, y, dx, dy, over_length;
    float wide, wider, strong, stronger, high, higher;
    float colour[3], change[3];
    float dent, shine;
    bool soft;
    std::uint32_t thread;
    std::uint32_t top, bottom, left, right;
};

/// The place on a thread that is nearest to a texel, by its width there: `q` is 0 on its line and 1 at its side.
struct Nearest {
    float q = 1.0f, u = 0.0f;
    std::uint32_t piece = 0;
};

/// The rows of one band. A thread's pieces are first compared, then the thread is laid once.
class Band {
public:
    Band(Sheet& sheet, std::span<const Piece> pieces, std::size_t from)
        : sheet_(sheet), pieces_(pieces), from_(from), to_(std::min(from + kBand, sheet.side)), nearest_((to_ - from_) * sheet.side) {}

    void Compare(std::uint32_t i) {
        const Piece& p = pieces_[i];
        for (std::size_t r = std::max<std::size_t>(p.top, from_); r < std::min<std::size_t>(p.bottom, to_); ++r) {
            for (std::size_t c = p.left; c < p.right; ++c) {
                const std::size_t at = r * sheet_.side + c;
                const float ex = sheet_.x[at] - p.x, ey = sheet_.y[at] - p.y;
                const float u = std::clamp((ex * p.dx + ey * p.dy) * p.over_length, 0.0f, 1.0f);
                const float gx = ex - u * p.dx, gy = ey - u * p.dy, wide = p.wide + p.wider * u;
                const float q = (gx * gx + gy * gy) / (wide * wide);
                Nearest& best = nearest_[at - from_ * sheet_.side];
                if (q >= best.q) continue;
                if (best.q == 1.0f) touched_.push_back(at);
                best = {q, u, i};
            }
        }
    }

    void Lay() {
        for (const std::size_t at : touched_) {
            Nearest& best = nearest_[at - from_ * sheet_.side];
            const Piece& p = pieces_[best.piece];
            const float q = best.q, u = best.u, in = 1.0f - q, up = std::sqrt(in);
            const float k = (p.strong + p.stronger * u) * std::min(1.0f, (p.soft ? in : up) * 1.5f);
            const float lit = 1.0f - p.dent * (1.0f - up) + p.shine * in * in * in;
            for (std::size_t m = 0; m < 3; ++m) {
                float& colour = sheet_.colour[at * 3 + m];
                colour += ((p.colour[m] + p.change[m] * u) * lit - colour) * k;
            }
            const float top = p.high + p.higher * u + (p.wide + p.wider * u) * up;
            float& high = sheet_.high[at];
            if (top > high) high += (top - high) * std::min(1.0f, k * 1.3f);
            sheet_.cover[at] += (1.0f - sheet_.cover[at]) * k;
            best = {};
        }
        touched_.clear();
    }

private:
    Sheet& sheet_;
    std::span<const Piece> pieces_;
    std::size_t from_, to_;
    std::vector<Nearest> nearest_;
    std::vector<std::size_t> touched_;
};

}  // namespace

void Lay(Sheet& sheet, std::span<const Thread> threads, const Warp* warp) {
    const double middle = static_cast<double>(sheet.side) / 2.0;
    const auto shown = [&](double x, double y) {
        double k = 1.0;
        if (const double r = Hypot(x, y); warp != nullptr && r > 1e-9) k = warp->ToPicture(r) / r;
        return Point{middle + x * k * sheet.scale, middle - y * k * sheet.scale};
    };
    // Below about a texel a thread would come out as dots: it is drawn that wide, and so much weaker.
    const auto seen = [&](Knot knot) {
        const double r = Hypot(knot.x, knot.y), slope = warp != nullptr && r > 1e-9 ? std::min(warp->Slope(r), warp->ToPicture(r) / r) : 1.0;
        const double least = 1.1 / (sheet.scale * slope);
        if (knot.wide > 0.0 && knot.wide < least) {
            knot.strong *= knot.wide / least;
            knot.wide = least;
        }
        return knot;
    };
    const auto bound = [&](double v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0, static_cast<double>(sheet.side))); };
    const auto f = [](double v) { return static_cast<float>(v); };

    std::vector<Piece> pieces;
    std::vector<std::vector<std::uint32_t>> bands((sheet.side + kBand - 1) / kBand);
    for (std::size_t t = 0; t < threads.size(); ++t) {
        const Thread& thread = threads[t];
        for (std::size_t i = 0; i + 1 < thread.knots.size(); ++i) {
            const Knot a = seen(thread.knots[i]), b = seen(thread.knots[i + 1]);
            const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
            if (length < 1e-14 || std::max(a.strong, b.strong) < 0.004 || std::min(a.wide, b.wide) <= 0.0) continue;
            const Point p = shown(a.x, a.y), q = shown(b.x, b.y);
            const double edge = std::max(a.wide, b.wide) * sheet.scale * 1.03 + 1.5;
            const Rgb change = b.colour - a.colour;
            const Piece piece{f(a.x), f(a.y), f(dx), f(dy), f(1.0 / length), f(a.wide), f(b.wide - a.wide), f(a.strong), f(b.strong - a.strong),
                              f(a.high), f(b.high - a.high), {f(a.colour.r), f(a.colour.g), f(a.colour.b)}, {f(change.r), f(change.g), f(change.b)},
                              f(thread.dent), f(thread.shine), thread.soft, static_cast<std::uint32_t>(t), bound(std::min(p.y, q.y) - edge), bound(std::max(p.y, q.y) + edge + 1.0),
                              bound(std::min(p.x, q.x) - edge), bound(std::max(p.x, q.x) + edge + 1.0)};
            if (piece.top >= piece.bottom || piece.left >= piece.right) continue;
            for (std::size_t band = piece.top / kBand; band * kBand < piece.bottom; ++band) bands[band].push_back(static_cast<std::uint32_t>(pieces.size()));
            pieces.push_back(piece);
        }
    }
    ForRows(bands.size(), [&](std::size_t band) {
        Band rows(sheet, pieces, band * kBand);
        for (std::size_t n = 0; n < bands[band].size(); ++n) {
            if (n > 0 && pieces[bands[band][n]].thread != pieces[bands[band][n - 1]].thread) rows.Lay();
            rows.Compare(bands[band][n]);
        }
        rows.Lay();
    });
}

}  // namespace uzp::eyes
