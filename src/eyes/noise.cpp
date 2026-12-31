#include "eyes/noise.h"

#include "uv/piece.h"

namespace uzp::eyes {

namespace {

std::uint64_t Scramble(std::uint64_t z) {  // SplitMix64 (public domain, S. Vigna)
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

struct Weights {
    float w[4];
};
Weights Cubic(double x) {
    constexpr double a = -0.75;
    const auto near = [](double t) { return ((a + 2.0) * t - (a + 3.0)) * t * t + 1.0; };
    const auto far = [](double t) { return ((a * t - 5.0 * a) * t + 8.0 * a) * t - 4.0 * a; };
    return {{static_cast<float>(far(1.0 + x)), static_cast<float>(near(x)), static_cast<float>(near(1.0 - x)), static_cast<float>(far(2.0 - x))}};
}

std::vector<float> Bell(double sigma) {
    const int reach = std::max(1, static_cast<int>(sigma * 3.5 + 0.5));
    std::vector<double> raw;
    double sum = 0.0;
    for (int i = -reach; i <= reach; ++i) {
        raw.push_back(Exp(-0.5 * (i / sigma) * (i / sigma)));
        sum += raw.back();
    }
    std::vector<float> out;
    for (const double w : raw) out.push_back(static_cast<float>(w / sum));
    return out;
}

}  // namespace

Random::Random(std::uint64_t seed, std::uint64_t stream) : state_(Scramble(Scramble(seed + 0x9E3779B97F4A7C15ull) ^ (stream * 0xD1B54A32D192ED03ull))) {}

double Random::Unit() {
    state_ += 0x9E3779B97F4A7C15ull;
    return static_cast<double>(Scramble(state_) >> 11) * 0x1.0p-53;
}

double Random::Normal(double middle, double spread) {
    const double size = std::sqrt(-2.0 * Log(1.0 - Unit()));
    const double angle = kTurn * Unit();
    return middle + spread * size * Sin(angle);
}

void ForRows(std::size_t rows, const std::function<void(std::size_t)>& body) { uv::ParallelFor(rows, uv::Workers(), body); }

Lattice::Lattice(Random& random, std::size_t columns, std::size_t rows, bool wraps) : columns_(columns), rows_(rows), wraps_(wraps) {
    const std::size_t wide = columns + 3;
    points_.resize(wide * (rows + 3));
    std::vector<float> plain(columns * rows);
    for (float& p : plain) p = static_cast<float>(random.Normal() * 0.72);
    const auto held = [](std::ptrdiff_t i, std::size_t count) {
        return static_cast<std::size_t>(std::clamp(i, std::ptrdiff_t{0}, static_cast<std::ptrdiff_t>(count) - 1));
    };
    for (std::size_t r = 0; r < rows + 3; ++r) {
        const std::size_t from = held(static_cast<std::ptrdiff_t>(r) - 1, rows) * columns;
        for (std::size_t c = 0; c < wide; ++c) {
            const std::size_t column = wraps ? (c + columns - 1) % columns : held(static_cast<std::ptrdiff_t>(c) - 1, columns);
            points_[r * wide + c] = plain[from + column];
        }
    }
}

float Lattice::At(double x, double y) const {
    const double last_x = static_cast<double>(columns_) - (wraps_ ? 0.0 : 1.0), last_y = static_cast<double>(rows_) - 1.0;
    x = Clip(x, 0.0, last_x);
    y = Clip(y, 0.0, last_y);
    const double fx = std::min(std::floor(x), static_cast<double>(columns_) - 1.0), fy = std::floor(y);
    const Weights across = Cubic(x - fx), down = Cubic(y - fy);
    const std::size_t wide = columns_ + 3;
    const float* row = points_.data() + static_cast<std::size_t>(fy) * wide + static_cast<std::size_t>(fx);
    float sum = 0.0f;
    for (std::size_t j = 0; j < 4; ++j) {
        const float* p = row + j * wide;
        sum += down.w[j] * (across.w[0] * p[0] + across.w[1] * p[1] + across.w[2] * p[2] + across.w[3] * p[3]);
    }
    return sum;
}

Field::Field(Random& random, int around, double along)
    : around_(around), along_(along), rows_(static_cast<std::size_t>(std::ceil(along * 1.6)) + 8),
      lattice_(random, static_cast<std::size_t>(around), rows_, true), start_(random.Unit()) {}

float Field::operator()(double turns, double depth) const {
    turns += start_;
    return lattice_.At((turns - std::floor(turns)) * around_, (depth + 0.3) * along_ + 3.0);
}

Spots::Spots(Random& random, double size) : side_(static_cast<std::size_t>(4.0 / size)) {
    // White noise blurred over 4 points, on a grid that closes to a ring both ways.
    std::vector<float> raw(side_ * side_);
    for (float& p : raw) p = static_cast<float>(random.Normal());
    const std::vector<float> bell = Bell(4.0);
    const std::size_t reach = bell.size() / 2;
    std::vector<float> across(raw.size());
    points_.resize(raw.size());
    ForRows(side_, [&](std::size_t r) {
        for (std::size_t c = 0; c < side_; ++c) {
            float sum = 0.0f;
            for (std::size_t i = 0; i < bell.size(); ++i) sum += bell[i] * raw[r * side_ + (c + side_ * 2 + i - reach) % side_];
            across[r * side_ + c] = sum;
        }
    });
    ForRows(side_, [&](std::size_t r) {
        for (std::size_t c = 0; c < side_; ++c) {
            float sum = 0.0f;
            for (std::size_t i = 0; i < bell.size(); ++i) sum += bell[i] * across[(r + side_ * 2 + i - reach) % side_ * side_ + c];
            points_[r * side_ + c] = sum;
        }
    });
    double square = 0.0;
    for (const float p : points_) square += double{p} * p;
    const auto scale = static_cast<float>(0.5 / std::sqrt(square / static_cast<double>(points_.size())));
    for (float& p : points_) p *= scale;
}

float Spots::At(double u, double v) const {
    const double x = u * static_cast<double>(side_), y = v * static_cast<double>(side_), fx = std::floor(x), fy = std::floor(y);
    const auto ax = static_cast<float>(x - fx), ay = static_cast<float>(y - fy);
    const std::size_t c = static_cast<std::size_t>(fx) % side_, r = static_cast<std::size_t>(fy) % side_;
    const std::size_t c1 = (c + 1) % side_, r1 = (r + 1) % side_;
    const float top = points_[r * side_ + c] * (1.0f - ax) + points_[r * side_ + c1] * ax;
    const float bottom = points_[r1 * side_ + c] * (1.0f - ax) + points_[r1 * side_ + c1] * ax;
    return top * (1.0f - ay) + bottom * ay;
}

void Blur(std::vector<float>& picture, std::size_t side, std::size_t channels, double sigma) {
    const std::vector<float> bell = Bell(sigma);
    const auto reach = static_cast<std::ptrdiff_t>(bell.size() / 2), last = static_cast<std::ptrdiff_t>(side) - 1;
    const std::size_t wide = side * channels;
    std::vector<float> across(picture.size());
    const auto held = [&](std::ptrdiff_t i) { return static_cast<std::size_t>(std::clamp(i, std::ptrdiff_t{0}, last)); };
    ForRows(side, [&](std::size_t r) {
        std::vector<float> line((side + 2 * static_cast<std::size_t>(reach)) * channels);
        for (std::size_t i = 0; i < line.size() / channels; ++i) {
            const std::size_t from = (r * side + held(static_cast<std::ptrdiff_t>(i) - reach)) * channels;
            for (std::size_t m = 0; m < channels; ++m) line[i * channels + m] = picture[from + m];
        }
        float* out = across.data() + r * wide;
        for (std::size_t i = 0; i < bell.size(); ++i) {
            const float w = bell[i];
            const float* in = line.data() + i * channels;
            for (std::size_t c = 0; c < wide; ++c) out[c] += w * in[c];
        }
    });
    ForRows(side, [&](std::size_t r) {
        float* out = picture.data() + r * wide;
        std::fill(out, out + wide, 0.0f);
        for (std::size_t i = 0; i < bell.size(); ++i) {
            const float w = bell[i];
            const float* in = across.data() + held(static_cast<std::ptrdiff_t>(r + i) - reach) * wide;
            for (std::size_t c = 0; c < wide; ++c) out[c] += w * in[c];
        }
    });
}

std::vector<double> Winding(Random& random, std::size_t count, double sigma) {
    const std::vector<float> bell = Bell(sigma);
    std::vector<double> raw(count + bell.size() - 1), out(count, 0.0);
    for (double& v : raw) v = random.Normal();
    const double scale = std::sqrt(std::max(sigma * 3.545, 1.0));
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t k = 0; k < bell.size(); ++k) out[i] += double{bell[k]} * raw[i + k];
        out[i] *= scale;
    }
    return out;
}

}  // namespace uzp::eyes
