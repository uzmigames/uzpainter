#pragma once

// Text on Linux, where Windows has GDI (decision 442): one size of the system's sans-serif font, drawn by the system's
// FreeType, which is loaded when the first font is. Empty on Windows.

#ifndef _WIN32

#include <dlfcn.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace uzp::core::posix {

/// `utf8` as code points; a byte that starts no valid sequence is U+FFFD.
[[nodiscard]] inline std::u32string CodePoints(std::string_view utf8) {
    std::u32string out;
    for (std::size_t i = 0; i < utf8.size();) {
        const auto lead = static_cast<unsigned char>(utf8[i]);
        const std::size_t size = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 0;
        char32_t code = size == 1 ? lead : lead & (0x7Fu >> size);
        bool valid = size != 0 && i + size <= utf8.size();
        for (std::size_t k = 1; valid && k < size; ++k) {
            const auto next = static_cast<unsigned char>(utf8[i + k]);
            valid = (next >> 6) == 0x2;
            code = code << 6 | (next & 0x3Fu);
        }
        out.push_back(valid ? code : U'\uFFFD');
        i += valid ? size : 1;
    }
    return out;
}

class Font {
public:
    /// The font at `pixels` per em. `UZP_FONT` names a font file; without it, the first of the usual ones that exists.
    explicit Font(unsigned pixels) {
        const FreeType& ft = Library();
        if (ft.init(&m_library) != 0) throw std::runtime_error("FreeType cannot start");
        const char* chosen = std::getenv("UZP_FONT");
        constexpr std::array<const char*, 9> kFiles{
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",          "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",            "/usr/share/fonts/google-noto-vf/NotoSans[wght].ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",              "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf",
        };
        if (chosen) {
            ft.open(m_library, chosen, 0, &m_face);
        } else {
            for (std::size_t i = 0; i < kFiles.size() && !m_face; ++i) ft.open(m_library, kFiles[i], 0, &m_face);
        }
        if (!m_face || ft.size(m_face, 0, pixels) != 0) {
            ft.done(m_library);
            throw std::runtime_error("no sans-serif font of the system can be read (UZP_FONT names a font file)");
        }
    }
    ~Font() { Library().done(m_library); }  // with the face
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    [[nodiscard]] int Ascent() const { return static_cast<int>(m_face->size->metrics.ascender >> 6); }
    [[nodiscard]] int Descent() const { return static_cast<int>(-(m_face->size->metrics.descender >> 6)); }

    /// The advance of `text` in pixels.
    [[nodiscard]] int Width(std::u32string_view text) {
        long total = 0;
        for (const char32_t letter : text) {
            if (Library().load(m_face, letter, FT_LOAD_DEFAULT) == 0) total += m_face->glyph->advance.x >> 6;
        }
        return static_cast<int>(total);
    }

    /// Draws `text` from `x` on the line `baseline`: `put(column, row, cover)` for every texel, `cover` 1 to 255.
    template <class Put>
    void Draw(std::u32string_view text, int x, int baseline, const Put& put) {
        for (const char32_t letter : text) {
            if (Library().load(m_face, letter, FT_LOAD_RENDER) != 0) continue;
            const FT_GlyphSlot glyph = m_face->glyph;
            for (int row = 0; row < static_cast<int>(glyph->bitmap.rows); ++row) {
                for (int column = 0; column < static_cast<int>(glyph->bitmap.width); ++column) {
                    const std::uint8_t cover = glyph->bitmap.buffer[row * glyph->bitmap.pitch + column];
                    if (cover != 0) put(x + glyph->bitmap_left + column, baseline - glyph->bitmap_top + row, cover);
                }
            }
            x += static_cast<int>(glyph->advance.x >> 6);
        }
    }

private:
    struct FreeType {
        decltype(&FT_Init_FreeType) init;
        decltype(&FT_New_Face) open;
        decltype(&FT_Set_Pixel_Sizes) size;
        decltype(&FT_Load_Char) load;
        decltype(&FT_Done_FreeType) done;
    };
    static const FreeType& Library() {
        static const FreeType library = [] {
            void* const file = dlopen("libfreetype.so.6", RTLD_NOW | RTLD_LOCAL);
            if (!file) throw std::runtime_error(std::string("text cannot be drawn: ") + dlerror());
            const auto find = [file]<class Function>(Function& function, const char* name) {
                function = reinterpret_cast<Function>(dlsym(file, name));
                if (!function) throw std::runtime_error(std::string("text cannot be drawn: libfreetype.so.6 has no ") + name);
            };
            FreeType loaded{};
            find(loaded.init, "FT_Init_FreeType");
            find(loaded.open, "FT_New_Face");
            find(loaded.size, "FT_Set_Pixel_Sizes");
            find(loaded.load, "FT_Load_Char");
            find(loaded.done, "FT_Done_FreeType");
            return loaded;
        }();
        return library;
    }

    FT_Library m_library = nullptr;
    FT_Face m_face = nullptr;
};

}  // namespace uzp::core::posix

#endif
