#include "uv/sparse_solver.h"

#include "uzp_core/types/processor.h"

#include <immintrin.h>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace uzp::uv {

namespace {

constexpr std::size_t kLeaf = 24;

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

Block Transposed(const Block& m) { return {m[0], m[2], m[1], m[3]}; }

/// a -= b cᵀ
void SubtractProduct(Block& a, const Block& b, const Block& c) {
    a[0] -= b[0] * c[0] + b[1] * c[1];
    a[1] -= b[0] * c[2] + b[1] * c[3];
    a[2] -= b[2] * c[0] + b[3] * c[1];
    a[3] -= b[2] * c[2] + b[3] * c[3];
}

const bool kHasAvx2 = core::HasAvx2();

/// `SubtractProduct(x[rows[p]], b, values[p])` for each p below `count`, a block at a time: the same
/// operations in the same order, so the same bits.
__attribute__((target("avx2"))) void SubtractColumnAvx2(Block* x, const Block& b, const std::int32_t* rows,
                                                        const Block* values, std::size_t count) {
    const __m256d even = _mm256_setr_pd(b[0], b[0], b[2], b[2]);
    const __m256d odd = _mm256_setr_pd(b[1], b[1], b[3], b[3]);
    for (std::size_t p = 0; p < count; ++p) {
        double* const a = x[U(rows[p])].data();
        const __m256d c = _mm256_loadu_pd(values[p].data());
        const __m256d product = _mm256_add_pd(_mm256_mul_pd(even, _mm256_permute4x64_pd(c, 0x88)),   // c0 c2 c0 c2
                                              _mm256_mul_pd(odd, _mm256_permute4x64_pd(c, 0xDD)));  // c1 c3 c1 c3
        _mm256_storeu_pd(a, _mm256_sub_pd(_mm256_loadu_pd(a), product));
    }
}

class Dissection {
public:
    Dissection(const std::vector<Vec3>& points, const std::vector<std::pair<std::int32_t, std::int32_t>>& pairs)
        : points_(points), begin_(points.size() + 1, 0), side_(points.size(), 0) {
        for (const auto& [a, b] : pairs) {
            ++begin_[U(a) + 1];
            ++begin_[U(b) + 1];
        }
        std::partial_sum(begin_.begin(), begin_.end(), begin_.begin());
        neighbours_.resize(begin_.back());
        std::vector<std::size_t> fill(begin_.begin(), begin_.end() - 1);
        for (const auto& [a, b] : pairs) {
            neighbours_[fill[U(a)]++] = b;
            neighbours_[fill[U(b)]++] = a;
        }
    }

    std::vector<std::int32_t> Run() {
        std::vector<std::int32_t> all(points_.size());
        std::iota(all.begin(), all.end(), 0);
        order_.reserve(all.size());
        Split(all);
        return std::move(order_);
    }

private:
    double Coordinate(std::int32_t v, int axis) const {
        const Vec3& p = points_[U(v)];
        return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
    }

    void Split(std::vector<std::int32_t>& set) {
        if (set.size() <= kLeaf) {
            order_.insert(order_.end(), set.begin(), set.end());
            return;
        }
        int axis = 0;
        double widest = -1.0;
        for (int a = 0; a < 3; ++a) {
            const auto [lo, hi] = std::minmax_element(set.begin(), set.end(), [&](std::int32_t x, std::int32_t y) {
                return Coordinate(x, a) < Coordinate(y, a);
            });
            const double width = Coordinate(*hi, a) - Coordinate(*lo, a);
            if (width > widest) {
                widest = width;
                axis = a;
            }
        }
        const auto middle = set.begin() + static_cast<std::ptrdiff_t>(set.size() / 2);
        std::nth_element(set.begin(), middle, set.end(), [&](std::int32_t x, std::int32_t y) {
            return std::make_pair(Coordinate(x, axis), x) < std::make_pair(Coordinate(y, axis), y);
        });
        ++mark_;
        for (auto it = middle; it != set.end(); ++it) side_[U(*it)] = mark_;
        std::vector<std::int32_t> low, high(middle, set.end()), separator;
        for (auto it = set.begin(); it != middle; ++it) {
            bool touches = false;
            for (std::size_t p = begin_[U(*it)]; p < begin_[U(*it) + 1] && !touches; ++p) {
                touches = side_[U(neighbours_[p])] == mark_;
            }
            (touches ? separator : low).push_back(*it);
        }
        set.clear();
        set.shrink_to_fit();
        Split(low);
        Split(high);
        order_.insert(order_.end(), separator.begin(), separator.end());
    }

    const std::vector<Vec3>& points_;
    std::vector<std::size_t> begin_;
    std::vector<std::int32_t> neighbours_;
    std::vector<std::int32_t> side_;
    std::vector<std::int32_t> order_;
    std::int32_t mark_ = 0;
};

}  // namespace

std::vector<std::int32_t> DissectionOrder(const std::vector<Vec3>& points,
                                          const std::vector<std::pair<std::int32_t, std::int32_t>>& pairs) {
    return Dissection(points, pairs).Run();
}

void BlockCholesky::Analyze(std::size_t n, const std::vector<std::pair<std::int32_t, std::int32_t>>& pairs,
                            const std::vector<std::int32_t>& order) {
    n_ = n;
    order_ = order;
    inverse_.assign(n, 0);
    for (std::size_t i = 0; i < n; ++i) inverse_[U(order[i])] = static_cast<std::int32_t>(i);
    // The lower triangle by rows, in the elimination order.
    row_begin_.assign(n + 1, 0);
    for (const auto& [a, b] : pairs) ++row_begin_[U(std::max(inverse_[U(a)], inverse_[U(b)])) + 1];
    std::partial_sum(row_begin_.begin(), row_begin_.end(), row_begin_.begin());
    rows_.resize(pairs.size());
    std::vector<std::size_t> fill(row_begin_.begin(), row_begin_.end() - 1);
    for (std::size_t p = 0; p < pairs.size(); ++p) {
        const std::int32_t i = inverse_[U(pairs[p].first)];
        const std::int32_t j = inverse_[U(pairs[p].second)];
        rows_[fill[U(std::max(i, j))]++] = {std::min(i, j), static_cast<std::int32_t>(p), i < j};
    }
    // The elimination tree, then the length of every column of L.
    parent_.assign(n, -1);
    std::vector<std::int32_t> ancestor(n, -1);
    for (std::size_t k = 0; k < n; ++k) {
        for (std::size_t p = row_begin_[k]; p < row_begin_[k + 1]; ++p) {
            for (std::int32_t i = rows_[p].column; i >= 0 && U(i) < k;) {
                const std::int32_t next = ancestor[U(i)];
                ancestor[U(i)] = static_cast<std::int32_t>(k);
                if (next < 0) parent_[U(i)] = static_cast<std::int32_t>(k);
                i = next;
            }
        }
    }
    std::vector<std::size_t> length(n, 0);
    std::vector<std::int32_t> seen(n, -1);
    for (std::size_t k = 0; k < n; ++k) {
        seen[k] = static_cast<std::int32_t>(k);
        for (std::size_t p = row_begin_[k]; p < row_begin_[k + 1]; ++p) {
            for (std::int32_t i = rows_[p].column; seen[U(i)] != static_cast<std::int32_t>(k); i = parent_[U(i)]) {
                seen[U(i)] = static_cast<std::int32_t>(k);
                ++length[U(i)];
            }
        }
    }
    column_begin_.assign(n + 1, 0);
    for (std::size_t k = 0; k < n; ++k) column_begin_[k + 1] = column_begin_[k] + length[k];
    row_index_.resize(column_begin_[n]);
    values_.resize(column_begin_[n]);
    pivot_.resize(n);
}

bool BlockCholesky::Factor(const std::vector<Block>& diagonal, const std::vector<Block>& off) {
    column_end_.assign(column_begin_.begin(), column_begin_.end() - 1);
    std::vector<Block> x(n_, Block{});
    std::vector<std::int32_t> seen(n_, -1), stack(n_), path(n_);
    for (std::size_t k = 0; k < n_; ++k) {
        const auto mark = static_cast<std::int32_t>(k);
        std::size_t top = n_;
        seen[k] = mark;
        for (std::size_t p = row_begin_[k]; p < row_begin_[k + 1]; ++p) {
            const RowEntry& entry = rows_[p];
            const Block& value = off[U(entry.pair)];
            x[U(entry.column)] = entry.transposed ? Transposed(value) : value;
            std::size_t length = 0;
            for (std::int32_t i = entry.column; seen[U(i)] != mark; i = parent_[U(i)]) {
                path[length++] = i;
                seen[U(i)] = mark;
            }
            while (length > 0) stack[--top] = path[--length];
        }
        Block d = diagonal[U(order_[k])];
        for (; top < n_; ++top) {
            const std::size_t i = U(stack[top]);
            const Block& l = pivot_[i];
            // row block (k, i) = x lᵢᵢ⁻ᵀ
            Block b;
            b[0] = x[i][0] / l[0];
            b[1] = (x[i][1] - b[0] * l[2]) / l[3];
            b[2] = x[i][2] / l[0];
            b[3] = (x[i][3] - b[2] * l[2]) / l[3];
            x[i] = Block{};
            const std::size_t first = column_begin_[i], count = column_end_[i] - first;
            if (kHasAvx2) {
                SubtractColumnAvx2(x.data(), b, row_index_.data() + first, values_.data() + first, count);
            } else {
                for (std::size_t p = first; p < first + count; ++p) SubtractProduct(x[U(row_index_[p])], b, values_[p]);
            }
            SubtractProduct(d, b, b);
            row_index_[column_end_[i]] = mark;
            values_[column_end_[i]++] = b;
        }
        if (!(d[0] > 0.0)) return false;
        Block l{std::sqrt(d[0]), 0.0, 0.0, 0.0};
        l[2] = d[2] / l[0];
        const double rest = d[3] - l[2] * l[2];
        if (!(rest > 0.0)) return false;
        l[3] = std::sqrt(rest);
        pivot_[k] = l;
    }
    return true;
}

void BlockCholesky::Solve(std::vector<Vec2>& x) const {
    std::vector<Vec2> y(n_);
    for (std::size_t k = 0; k < n_; ++k) y[k] = x[U(order_[k])];
    for (std::size_t k = 0; k < n_; ++k) {
        const Block& l = pivot_[k];
        y[k].x /= l[0];
        y[k].y = (y[k].y - l[2] * y[k].x) / l[3];
        for (std::size_t p = column_begin_[k]; p < column_end_[k]; ++p) {
            const Block& v = values_[p];
            Vec2& r = y[U(row_index_[p])];
            r.x -= v[0] * y[k].x + v[1] * y[k].y;
            r.y -= v[2] * y[k].x + v[3] * y[k].y;
        }
    }
    for (std::size_t k = n_; k-- > 0;) {
        Vec2 r = y[k];
        for (std::size_t p = column_begin_[k]; p < column_end_[k]; ++p) {
            const Block& v = values_[p];
            const Vec2& s = y[U(row_index_[p])];
            r.x -= v[0] * s.x + v[2] * s.y;
            r.y -= v[1] * s.x + v[3] * s.y;
        }
        const Block& l = pivot_[k];
        r.y /= l[3];
        r.x = (r.x - l[2] * r.y) / l[0];
        y[k] = r;
    }
    for (std::size_t k = 0; k < n_; ++k) x[U(order_[k])] = y[k];
}

}  // namespace uzp::uv
