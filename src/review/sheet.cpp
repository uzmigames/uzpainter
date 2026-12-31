#include "review/sheet.h"

#ifdef _WIN32
#include <windows.h>
#else
#include "platform/linux/posix_text.h"
#endif

#include <algorithm>
#include <memory>
#include <stdexcept>

#include "export/png_writer.h"

namespace uzp::review {

namespace {

constexpr std::uint32_t kColumns = 8, kGap = 8, kLabel = 22;
constexpr std::uint8_t kPaper = 24, kInk = 230;

#ifdef _WIN32
struct Delete {
    using pointer = HGDIOBJ;
    void operator()(HGDIOBJ object) const { DeleteObject(object); }
};
struct DeleteContext {
    using pointer = HDC;
    void operator()(HDC context) const { DeleteDC(context); }
};

/// Draws lines of text on a bitmap of its own.
class Lettering {
public:
    explicit Lettering(std::uint32_t width) : m_width(width), m_context(CreateCompatibleDC(nullptr)) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = static_cast<LONG>(width);
        info.bmiHeader.biHeight = -static_cast<LONG>(kLabel);  // rows top first
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        m_bitmap.reset(CreateDIBSection(m_context.get(), &info, DIB_RGB_COLORS, &bits, nullptr, 0));
        m_font.reset(CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI"));
        if (!m_context || !m_bitmap || !m_font) throw std::runtime_error("the names of the contact sheet cannot be drawn");
        m_bits = static_cast<const std::uint8_t*>(bits);
        SelectObject(m_context.get(), m_bitmap.get());
        SelectObject(m_context.get(), m_font.get());
        SetTextColor(m_context.get(), RGB(kInk, kInk, kInk));
        SetBkMode(m_context.get(), TRANSPARENT);
    }
    ~Lettering() { m_context.reset(); }  // before what is selected in it
    Lettering(const Lettering&) = delete;
    Lettering& operator=(const Lettering&) = delete;

    /// The line of `text`: `width` x `kLabel` greys.
    std::vector<std::uint8_t> Line(const std::string& text) {
        RECT box{0, 0, static_cast<LONG>(m_width), static_cast<LONG>(kLabel)};
        const std::unique_ptr<HGDIOBJ, Delete> paper(CreateSolidBrush(RGB(kPaper, kPaper, kPaper)));
        FillRect(m_context.get(), &box, static_cast<HBRUSH>(paper.get()));
        std::wstring wide(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size()));
        DrawTextW(m_context.get(), wide.data(), static_cast<int>(wide.size()), &box, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        GdiFlush();
        std::vector<std::uint8_t> out(std::size_t{m_width} * kLabel);
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = m_bits[4 * i + 1];
        return out;
    }

private:
    std::uint32_t m_width;
    std::unique_ptr<HGDIOBJ, Delete> m_bitmap, m_font;
    std::unique_ptr<HDC, DeleteContext> m_context;
    const std::uint8_t* m_bits = nullptr;
};
#else
/// Draws lines of text on a bitmap of its own.
class Lettering {
public:
    explicit Lettering(std::uint32_t width) : m_width(width), m_font(14) {}

    /// The line of `text`: `width` x `kLabel` greys.
    std::vector<std::uint8_t> Line(const std::string& text) {
        std::u32string line = core::posix::CodePoints(text);
        if (m_font.Width(line) > static_cast<int>(m_width)) {
            while (!line.empty() && m_font.Width(line + U"…") > static_cast<int>(m_width)) line.pop_back();
            line += U"…";
        }
        std::vector<std::uint8_t> out(std::size_t{m_width} * kLabel, kPaper);
        const int baseline = (static_cast<int>(kLabel) - m_font.Ascent() - m_font.Descent()) / 2 + m_font.Ascent();
        m_font.Draw(line, 0, baseline, [&](int x, int y, std::uint8_t cover) {
            if (x < 0 || y < 0 || x >= static_cast<int>(m_width) || y >= static_cast<int>(kLabel)) return;
            std::uint8_t& texel = out[static_cast<std::size_t>(y) * m_width + static_cast<std::size_t>(x)];
            texel = static_cast<std::uint8_t>(texel + (kInk - texel) * cover / 255);
        });
        return out;
    }

private:
    std::uint32_t m_width;
    core::posix::Font m_font;
};
#endif

/// `image` at most `kTileSide` on a side, each texel the mean of the ones it covers that `taken` takes.
template <class Taken>
Tile Shrunk(std::string label, const mesh::ImageRgba16& image, const Taken& taken) {
    const std::uint32_t longest = std::max(image.width, image.height);
    const auto shrunk = [&](std::uint32_t side) {
        return longest <= kTileSide ? side : std::max<std::uint32_t>(static_cast<std::uint32_t>(std::uint64_t{side} * kTileSide / longest), 1);
    };
    Tile out{std::move(label), shrunk(image.width), shrunk(image.height), {}};
    out.rgb.reserve(std::size_t{out.width} * out.height * 3);
    const auto from = [](std::uint32_t i, std::uint32_t whole, std::uint32_t parts) { return static_cast<std::size_t>(std::uint64_t{i} * whole / parts); };
    for (std::uint32_t y = 0; y < out.height; ++y) {
        for (std::uint32_t x = 0; x < out.width; ++x) {
            std::uint64_t sum[3]{}, count = 0;
            for (std::size_t row = from(y, image.height, out.height); row < from(y + 1, image.height, out.height); ++row) {
                for (std::size_t column = from(x, image.width, out.width); column < from(x + 1, image.width, out.width); ++column) {
                    if (!taken(row * image.width + column)) continue;
                    ++count;
                    for (std::size_t c = 0; c < 3; ++c) sum[c] += image.rgba[4 * (row * image.width + column) + c];
                }
            }
            for (const std::uint64_t each : sum) out.rgb.push_back(count > 0 ? static_cast<std::uint8_t>((each / count + 128) / 257) : kPaper);
        }
    }
    return out;
}

}  // namespace

Tile TileOf(std::string label, const mesh::ImageRgba16& image) {
    return Shrunk(std::move(label), image, [](std::size_t) { return true; });
}

Tile TileOfRegion(std::string label, const mesh::ImageRgba16& image, const std::vector<std::int16_t>& labels, std::int16_t region) {
    return Shrunk(std::move(label), image, [&](std::size_t texel) { return labels[texel] == region; });
}

std::string SheetPng(const std::vector<Tile>& tiles) {
    const std::size_t rows = (tiles.size() + kColumns - 1) / kColumns;
    const auto columns = static_cast<std::uint32_t>(std::min<std::size_t>(tiles.size(), kColumns));
    exporter::PngImage sheet;
    sheet.width = columns * (kTileSide + kGap) + kGap;
    sheet.height = static_cast<std::uint32_t>(rows) * (kTileSide + kLabel + kGap) + kGap;
    sheet.channels = 3;
    sheet.bitDepth = 8;
    sheet.samples.assign(std::size_t{sheet.width} * sheet.height * 3, kPaper);
    Lettering lettering(kTileSide);
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const Tile& tile = tiles[i];
        const std::size_t left = kGap + i % kColumns * (kTileSide + kGap), top = kGap + i / kColumns * (kTileSide + kLabel + kGap);
        for (std::size_t y = 0; y < tile.height; ++y) {
            std::copy_n(tile.rgb.begin() + static_cast<std::ptrdiff_t>(y * tile.width * 3), std::size_t{tile.width} * 3,
                        sheet.samples.begin() + static_cast<std::ptrdiff_t>(((top + y) * sheet.width + left) * 3));
        }
        const std::vector<std::uint8_t> line = lettering.Line(tile.label);
        for (std::size_t y = 0; y < kLabel; ++y) {
            for (std::size_t x = 0; x < kTileSide; ++x) {
                std::fill_n(sheet.samples.begin() + static_cast<std::ptrdiff_t>(((top + kTileSide + y) * sheet.width + left + x) * 3), 3, line[y * kTileSide + x]);
            }
        }
    }
    return exporter::EncodePng(sheet);
}

}  // namespace uzp::review
