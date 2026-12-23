#pragma once

// The texels of a tile an evaluation computes, one bit per texel (evaluate.cpp `TileEvaluation`): a
// layer counts only where its mask, and the masks of the groups around it, are above zero, so an
// export evaluates it there and nowhere else. No area (null) is the whole tile.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace uzp::evaluator {

class TileArea {
public:
    TileArea(uint32_t width, uint32_t height)
        : m_width(width), m_words((width + 63) / 64), m_bits(size_t{m_words} * height) {}

    /// The bits of row `y`, texel x in bit x % 64 of word x / 64. Rows may be written side by side.
    [[nodiscard]] uint64_t* Row(uint32_t y) { return &m_bits[size_t{y} * m_words]; }
    [[nodiscard]] const uint64_t* Row(uint32_t y) const { return &m_bits[size_t{y} * m_words]; }
    [[nodiscard]] uint32_t Words() const { return m_words; }

    [[nodiscard]] size_t Count() const {
        size_t count = 0;
        for (const uint64_t word : m_bits) count += static_cast<size_t>(std::popcount(word));
        return count;
    }

    /// `body(first, last)` for every run of texels of row `y`, left to right.
    template <typename Body>
    void ForEachRun(uint32_t y, const Body& body) const {
        const uint64_t* const row = Row(y);
        uint32_t first = 0;
        bool open = false;
        for (uint32_t word = 0; word < m_words; ++word) {
            const uint32_t base = word * 64;
            uint32_t bit = 0;
            while (bit < 64) {
                const uint64_t rest = row[word] >> bit;
                // The texels until the state changes; a shift brings in zeros, texels of no run.
                const uint32_t same = open ? static_cast<uint32_t>(std::countr_one(rest))
                                           : static_cast<uint32_t>(std::countr_zero(rest));
                if (bit + same >= 64) break;
                bit += same;
                if (open) body(first, base + bit);
                else first = base + bit;
                open = !open;
            }
        }
        if (open) body(first, m_width);
    }

private:
    uint32_t m_width;
    uint32_t m_words;
    std::vector<uint64_t> m_bits;
};

/// `body(first, last)` for every run of row `y` of `area`, or the whole row of `width` texels
/// without one.
template <typename Body>
void ForEachRun(const TileArea* area, uint32_t width, uint32_t y, const Body& body) {
    if (area == nullptr) body(uint32_t{0}, width);
    else area->ForEachRun(y, body);
}

}  // namespace uzp::evaluator
