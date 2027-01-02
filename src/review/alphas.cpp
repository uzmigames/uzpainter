#include "review/alphas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>

#include "render/kernel_cache.h"
#include "review/sheet.h"
#include "surface/stamps.h"
#include "uv/files.h"
#include "uzp_core/manifest/json.h"
#include "uzp_core/types/errors.h"

namespace uzp::review {
namespace {

namespace fs = std::filesystem;
namespace json = core::json;

constexpr const char* kUsage = "usage: UzPainter.exe alphas [<word>] [--library <dir>] [--sheet <file.png>]\n";

std::string Lower(std::string text) {
    std::ranges::transform(text, text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return text;
}

struct Entry {
    fs::path folder;
    json::Object about;

    [[nodiscard]] std::string Text(const char* key) const {
        const auto found = about.find(key);
        return found != about.end() && found->second.IsString() ? std::get<std::string>(found->second.data) : std::string{};
    }
    [[nodiscard]] double Number(const char* key) const {
        const auto found = about.find(key);
        if (found == about.end() || !found->second.IsNumber()) throw core::ValueError(uv::Utf8(folder) + ": '" + key + "' is missing or no number");
        return found->second.IsInt() ? static_cast<double>(std::get<std::int64_t>(found->second.data)) : std::get<double>(found->second.data);
    }
};

/// Every alpha of `library` with `word` in its name, kind, title or use, by kind and name.
std::vector<Entry> EntriesOf(const fs::path& library, const std::string& word) {
    if (!fs::is_directory(library)) throw core::ValueError("no library of alphas " + uv::Utf8(library));
    std::vector<Entry> out;
    for (const fs::directory_entry& file : fs::recursive_directory_iterator(library)) {
        if (file.path().filename() != "alpha.json") continue;
        json::Value read = json::Parse(uv::ReadFile(file.path()));
        json::Object* const about = std::get_if<json::Object>(&read.data);
        if (about == nullptr) throw core::ValueError(uv::Utf8(file.path()) + " is no object");
        Entry entry{file.path().parent_path(), std::move(*about)};
        const std::string text = uv::Utf8(entry.folder.filename()) + ' ' + entry.Text("kind") + ' ' + entry.Text("title") + ' ' + entry.Text("use");
        if (Lower(text).find(Lower(word)) != std::string::npos) out.push_back(std::move(entry));
    }
    std::ranges::sort(out, {}, &Entry::folder);
    return out;
}

/// The alpha as relief under a light from the upper left; one that goes on is drawn two times over.
Tile TileOfAlpha(const Entry& entry) {
    const surface::Alpha alpha =
        surface::ReadAlpha(uv::ReadFile(entry.folder / "height.png"), entry.Number("width_mm"), entry.Number("length_mm"), entry.Number("low_mm"), entry.Number("high_mm"));
    const std::string tiles = entry.Text("tiles");
    const bool across = tiles == "both", along = across || tiles == "along";
    const double width = alpha.width_mm * (across ? 2 : 1), length = alpha.length_mm * (along ? 2 : 1);
    const double dot = std::max(width, length) / kTileSide;
    Tile out{uv::Utf8(entry.folder.filename()), static_cast<std::uint32_t>(std::max(1.0, std::round(width / dot))), static_cast<std::uint32_t>(std::max(1.0, std::round(length / dot))), {}};
    out.rgb.reserve(std::size_t{3} * out.width * out.height);
    const auto at = [&](double x, double y) { return alpha.At(x, y, dot, across, along); };
    constexpr std::array<double, 3> kLight{-0.5, 0.55, 0.67};
    for (std::uint32_t row = 0; row < out.height; ++row) {
        for (std::uint32_t column = 0; column < out.width; ++column) {
            const double x = (column + 0.5) * dot - width / 2, y = length / 2 - (row + 0.5) * dot;
            const double dx = (at(x + dot / 2, y).mm - at(x - dot / 2, y).mm) / dot, dy = (at(x, y + dot / 2).mm - at(x, y - dot / 2).mm) / dot;
            const double lit = std::max(0.0, (kLight[2] - dx * kLight[0] - dy * kLight[1]) / std::sqrt(1 + dx * dx + dy * dy));
            const double cover = at(x, y).cover;
            const auto shade = static_cast<std::uint8_t>(std::clamp(std::round((35 + 215 * lit) * cover + 70 * (1 - cover)), 0.0, 255.0));
            out.rgb.insert(out.rgb.end(), 3, shade);
        }
    }
    return out;
}

}  // namespace

bool IsAlphasCommand(std::string_view verb) { return verb == "alphas"; }

int RunAlphasCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    try {
        // The word may be left out; the file name of the other commands stands in its place.
        std::vector<std::string> rest = args;
        const bool named = rest.size() % 2 == 0;
        if (!named) rest.insert(rest.begin() + 1, "");
        const uv::Arguments given = uv::ParseArguments(rest, 1, {"--library", "--sheet"});
        const auto folder = given.options.find("--library"), sheet = given.options.find("--sheet");
        const fs::path library = folder != given.options.end() ? uv::FromUtf8(folder->second) : render::DefaultDxcompilerPath().parent_path() / "assets" / "alphas";
        const std::vector<Entry> entries = EntriesOf(library, uv::Utf8(given.input));
        if (sheet != given.options.end()) {
            if (entries.empty()) throw core::ValueError("no alpha has that word, so there is nothing to draw");
            std::vector<Tile> tiles;
            for (const Entry& entry : entries) tiles.push_back(TileOfAlpha(entry));
            uv::WriteFile(uv::FromUtf8(sheet->second), SheetPng(tiles));
        }
        json::Array listed;
        for (const Entry& entry : entries) {
            json::Object one{{"name", uv::Utf8(entry.folder.filename())}};
            for (const char* key : {"kind", "use", "tiles"}) one.emplace(key, entry.Text(key));
            for (const char* key : {"width_mm", "length_mm", "low_mm", "high_mm"}) one.emplace(key, entry.Number(key));
            listed.emplace_back(std::move(one));
        }
        std::fprintf(out, "%s\n", json::WriteCanonical(json::Object{{"library", uv::Utf8(library)}, {"alphas", std::move(listed)}}).c_str());
        return 0;
    } catch (const uv::UsageError& e) {
        std::fprintf(err, "%s\n%s", e.message.c_str(), kUsage);
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(err, "%s\n", json::WriteCanonical(json::Object{{"error", std::string(e.what())}}).c_str());
        return 1;
    }
}

}  // namespace uzp::review
