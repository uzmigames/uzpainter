#include "preview/look_input.h"

#include <algorithm>
#include <cmath>
#include <set>

#include "evaluator/arith.h"
#include "mesh/import_error.h"
#include "mesh/mask_image.h"
#include "preview/look.h"
#include "preview/preview.h"
#include "uv/files.h"
#include "uv/piece.h"
#include "uzp_core/manifest/sha256.h"
#include "uzp_core/types/errors.h"

namespace uzp::preview {

namespace {

namespace fs = std::filesystem;
namespace json = core::json;

[[noreturn]] void Refuse(const std::string& message) { throw core::ValueError(message); }

std::string Small(std::string text) {
    std::ranges::transform(text, text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return text;
}

// The PNG files of a folder, by the last word of their names (`Body_BaseColor.png`: `basecolor` of `body`).

struct NamedFile {
    std::string before, word;
    fs::path path;
};
std::vector<NamedFile> PngFiles(const fs::path& folder) {
    if (!fs::is_directory(folder)) Refuse("there is no folder " + uv::Utf8(folder));
    std::vector<NamedFile> out;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
        if (!entry.is_regular_file() || Small(uv::Utf8(entry.path().extension())) != ".png") continue;
        const std::string stem = Small(uv::Utf8(entry.path().stem()));
        const std::size_t at = stem.find_last_of("_-. ");
        out.push_back({at == std::string::npos ? "" : stem.substr(0, at), at == std::string::npos ? stem : stem.substr(at + 1), entry.path()});
    }
    std::ranges::sort(out, {}, &NamedFile::path);
    return out;
}

/// The file of `material` that ends in one of `words`; with several materials its name comes before the word.
std::optional<fs::path> FileOf(const std::vector<NamedFile>& files, const std::string& material, bool several, std::initializer_list<const char*> words) {
    std::optional<fs::path> found;
    const std::string name = Small(material);
    for (const NamedFile& file : files) {
        if (std::ranges::none_of(words, [&](const char* word) { return file.word == word; })) continue;
        const bool mine = file.before == name || (file.before.size() > name.size() && file.before.ends_with(name) &&
                                                  std::string_view("_-. ").contains(file.before[file.before.size() - name.size() - 1]));
        if (several && !mine) continue;
        if (found) Refuse("two files are the same map of " + material + ": " + uv::Utf8(found->filename()) + " and " + uv::Utf8(file.path.filename()));
        found = file.path;
    }
    return found;
}

mesh::ImageRgba16 ReadImage(const fs::path& path) {
    try {
        return mesh::DecodePng(uv::ReadFile(path));
    } catch (const mesh::ImportError& e) {
        Refuse(uv::Utf8(path) + ": " + e.what());
    }
}

const std::vector<float>& Decoded(bool colour) {
    const auto table = [](bool srgb) {
        std::vector<float> out(65536);
        for (std::size_t i = 0; i < out.size(); ++i) {
            const double v = static_cast<double>(i) / 65535.0;
            out[i] = static_cast<float>(srgb ? evaluator::arith::SrgbDecode(v) : v);
        }
        return out;
    };
    static const std::vector<float> codes = table(true), values = table(false);
    return colour ? codes : values;
}

/// `components` channels of an image from `first` on.
MaterialMap MapOfImage(const mesh::ImageRgba16& image, std::size_t first, std::uint32_t components, bool colour) {
    const std::vector<float>& decoded = Decoded(colour);
    MaterialMap out{image.width, image.height, components, {}};
    out.values.resize(std::size_t{image.width} * image.height * components);
    uv::ParallelFor(image.height, uv::Workers(), [&](std::size_t row) {
        for (std::size_t i = row * image.width; i < (row + 1) * image.width; ++i) {
            for (std::size_t c = 0; c < components; ++c) out.values[i * components + c] = decoded[image.rgba[i * 4 + first + c]];
        }
    });
    return out;
}

// JSON.

const json::Value* Find(const json::Object& object, std::string_view key) {
    const auto found = object.find(key);
    return found == object.end() || found->second.IsNull() ? nullptr : &found->second;
}
template <typename T>
const T& Need(const json::Value* value, const std::string& where, const char* kind) {
    const T* out = value == nullptr ? nullptr : std::get_if<T>(&value->data);
    if (out == nullptr) Refuse(where + " must be " + kind);
    return *out;
}
double Number(const json::Value* value, const std::string& where) {
    if (value != nullptr && value->IsInt()) return static_cast<double>(std::get<std::int64_t>(value->data));
    return Need<double>(value, where, "a number");
}
double NumberOr(const json::Object& object, std::string_view key, const std::string& where, double otherwise) {
    const json::Value* value = Find(object, key);
    return value == nullptr ? otherwise : Number(value, where + "." + std::string(key));
}
template <std::size_t N>
std::array<double, N> Numbers(const json::Value* value, const std::string& where) {
    const json::Array& list = Need<json::Array>(value, where, "a list");
    if (list.size() < N) Refuse(where + " must have " + std::to_string(N) + " numbers");
    std::array<double, N> out{};
    for (std::size_t i = 0; i < N; ++i) out[i] = Number(&list[i], where);
    return out;
}
Matrix3 MatrixOf(const json::Value* value, const std::string& where) {
    const json::Array& rows = Need<json::Array>(value, where, "a list of three rows");
    if (rows.size() != 3) Refuse(where + " must have three rows");
    return {Numbers<3>(&rows[0], where), Numbers<3>(&rows[1], where), Numbers<3>(&rows[2], where)};
}
json::Value ParseFile(const fs::path& path) {
    std::string text = uv::ReadFile(path);
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    try {
        return json::Parse(text);
    } catch (const json::ParseError& e) {
        Refuse(uv::Utf8(path) + ": byte " + std::to_string(e.offset()) + ": " + e.what());
    }
}

Matrix3 operator*(const Matrix3& a, const Matrix3& b) {
    Matrix3 out{};
    for (std::size_t i = 0; i < 3; ++i) {
        for (std::size_t j = 0; j < 3; ++j) {
            for (std::size_t k = 0; k < 3; ++k) out[i][j] += a[i][k] * b[k][j];
        }
    }
    return out;
}
// What Blender gives the environment as a direction: the shader's normal, which points from the sky to the eye, with Z
// up. `kLooked` makes it of a direction of this program, and `kMapped` takes the direction that Blender's picture
// is looked up with back to one of this program's.
constexpr Matrix3 kLooked{{{-1, 0, 0}, {0, 0, 1}, {0, -1, 0}}};
constexpr Matrix3 kMapped{{{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}};

std::shared_ptr<const EnvironmentLighting> LightingFrom(const std::string& bytes, const std::string& sha256, const std::string& name) {
    std::expected<EnvironmentLighting, std::string> lighting = LightingOf(sha256, bytes);
    if (!lighting) Refuse(name + ": " + lighting.error());
    return std::make_shared<const EnvironmentLighting>(std::move(*lighting));
}

LookLight Standard(const fs::path& file, const std::optional<std::string>& preset) {
    const std::string name = uv::Utf8(file.filename());
    const json::Value parsed = ParseFile(file);
    const json::Object* at = &Need<json::Object>(&parsed, name, "a JSON object");
    if (preset) {
        const json::Value* presets = Find(*at, "presets");
        const json::Value* found = presets == nullptr ? nullptr : Find(Need<json::Object>(presets, "presets", "an object"), *preset);
        if (found == nullptr) Refuse(name + " has no preset " + *preset);
        at = &Need<json::Object>(found, *preset, "an object");
    }
    const json::Object& blender = Need<json::Object>(Find(*at, "blender"), "blender", "an object");
    const json::Object& environment = Need<json::Object>(Find(blender, "environment"), "environment", "an object");
    const json::Object& colours = Need<json::Object>(Find(blender, "color_management"), "color_management", "an object");
    const json::Object& background = Need<json::Object>(Find(blender, "background"), "background", "an object");

    if (Need<std::string>(Find(colours, "view_transform"), "color_management.view_transform", "a text") != "Standard" ||
        Need<std::string>(Find(colours, "look"), "color_management.look", "a text") != "None" || NumberOr(colours, "gamma", "color_management", 1.0) != 1.0) {
        Refuse(name + ": only the view transform Standard is drawn, without a look and at gamma 1");
    }
    fs::path image = uv::FromUtf8(Need<std::string>(Find(environment, "path"), "environment.path", "a text"));
    if (image.is_relative()) image = file.parent_path() / image;
    const std::string bytes = uv::ReadFile(image), sha256 = core::Sha256Hex(bytes);
    if (const json::Value* expected = Find(environment, "sha256"); expected && Small(Need<std::string>(expected, "environment.sha256", "a text")) != sha256) {
        Refuse(uv::Utf8(image) + " is not the environment " + name + " names: its SHA-256 is " + sha256);
    }
    const double strength = Number(Find(environment, "strength"), "environment.strength"), ev = NumberOr(colours, "exposure_ev", "color_management", 0.0);
    if (!(strength > 0.0)) Refuse("environment.strength must be above 0");
    if (NumberOr(environment, "rotation_degrees_z", "environment", 0.0) != 0.0) Refuse("a turned environment is not drawn: environment.rotation_degrees_z must be 0");

    LookLight out;
    out.lighting = LightingFrom(bytes, sha256, uv::Utf8(image));
    out.gain = std::exp2(ev);
    out.exposure = ev + std::log2(strength / static_cast<double>(kEnvironmentIntensityScale));
    const json::Value* matrix = Find(environment, "vector_matrix_3x3");
    const Matrix3 vector = matrix == nullptr ? Matrix3{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}} : MatrixOf(matrix, "environment.vector_matrix_3x3");
    const json::Value* relative = Find(environment, "camera_relative");
    out.camera_relative = relative != nullptr && Need<bool>(relative, "environment.camera_relative", "true or false");
    out.frame = kMapped * (out.camera_relative ? vector * MatrixOf(Find(environment, "camera_frame_matrix_3x3"), "environment.camera_frame_matrix_3x3")
                                               : vector * kLooked);
    if (const json::Value* stops = Find(background, "screen_gradient_srgb8")) {
        for (const json::Value& stop : Need<json::Array>(stops, "background.screen_gradient_srgb8", "a list")) {
            const json::Array& pair = Need<json::Array>(&stop, "background.screen_gradient_srgb8", "a list of [height, [r, g, b]]");
            if (pair.size() != 2) Refuse("background.screen_gradient_srgb8 must be a list of [height, [r, g, b]]");
            std::array<double, 3> rgb = Numbers<3>(&pair[1], "background.screen_gradient_srgb8");
            for (double& c : rgb) c = evaluator::arith::SrgbDecode(c / 255.0);
            out.backdrop.emplace_back(Number(&pair[0], "background.screen_gradient_srgb8"), rgb);
        }
        if (out.backdrop.empty()) Refuse("background.screen_gradient_srgb8 is empty");
        std::ranges::sort(out.backdrop, {}, [](const auto& stop) { return stop.first; });
    } else {
        std::array<double, 3> rgb = Numbers<3>(Find(background, "color_linear"), "background.color_linear");
        for (double& c : rgb) c *= out.gain;
        out.backdrop = {{0.0, rgb}};
    }
    out.report = {{"standard", name}, {"environment_sha256", sha256}, {"camera_relative", out.camera_relative}};
    if (preset) out.report["preset"] = *preset;
    return out;
}

}  // namespace

Matrix3 LookLight::FrameOf(const CameraPose& pose) const {
    if (!camera_relative) return frame;
    // The same normal, told by the camera's axes.
    Matrix3 axes{pose.right, pose.up, pose.forward};
    for (auto& row : axes) {
        for (double& v : row) v = -v;
    }
    return frame * axes;
}

std::array<double, 3> LookLight::BackdropAt(double height) const {
    if (height <= backdrop.front().first) return backdrop.front().second;
    for (std::size_t i = 1; i < backdrop.size(); ++i) {
        const auto& [low, from] = backdrop[i - 1];
        const auto& [high, to] = backdrop[i];
        if (height > high) continue;
        const double t = high > low ? (height - low) / (high - low) : 1.0;
        return {from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t, from[2] + (to[2] - from[2]) * t};
    }
    return backdrop.back().second;
}

LookLight ReadLight(const std::optional<fs::path>& file, const std::optional<std::string>& preset) {
    if (file && Small(uv::Utf8(file->extension())) == ".json") return Standard(*file, preset);
    if (preset) Refuse("a preset is one of a render standard (JSON), which --light names");
    LookLight out;
    out.frame = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    out.backdrop = {{0.0, {0.1, 0.1, 0.1}}};
    if (file) {
        const std::string bytes = uv::ReadFile(*file), sha256 = core::Sha256Hex(bytes);
        out.lighting = LightingFrom(bytes, sha256, uv::Utf8(*file));
        out.report = {{"environment_sha256", sha256}, {"camera_relative", false}};
        return out;
    }
    const std::expected<std::shared_ptr<const std::string>, std::string> shipped = DefaultEnvironment();
    if (!shipped) Refuse(shipped.error());
    out.lighting = LightingFrom(**shipped, std::string(kDefaultEnvironmentSha256), std::string(kDefaultEnvironmentFile));
    out.report = {{"environment_sha256", std::string(kDefaultEnvironmentSha256)}, {"camera_relative", false}};
    return out;
}

std::vector<LookRow> ReadViews(const fs::path& file, const std::vector<std::string>& only) {
    const json::Value parsed = ParseFile(file);
    const std::string text = uv::ReadFile(file);
    std::vector<std::pair<std::size_t, LookRow>> rows;
    std::string known;
    for (const auto& [name, value] : Need<json::Object>(&parsed, uv::Utf8(file.filename()), "a JSON object")) {
        known += (known.empty() ? "" : ", ") + name;
        const std::string where = "view " + name;
        if (name.empty() || name.front() == '.' ||
            std::ranges::any_of(name, [](unsigned char c) { return !std::isalnum(c) && c != '_' && c != '-' && c != '.'; })) {
            Refuse(where + ": the name is the file's, so it may only have letters, digits and _ - .");
        }
        const json::Array& list = Need<json::Array>(&value, where, "[azimuth, elevation, centre, width]");
        if (list.size() != 4) Refuse(where + " must be [azimuth, elevation, centre, width]");
        LookRow row{name, Number(&list[0], where + ": the azimuth"), Number(&list[1], where + ": the elevation"), {}, {}};
        if (!list[2].IsNull()) row.centre = Numbers<3>(&list[2], where + ": the centre");
        if (!list[3].IsNull()) row.width = Number(&list[3], where + ": the width");
        if (row.width && !(*row.width > 0.0)) Refuse(where + ": the width must be above 0");
        if (row.centre && !row.width) Refuse(where + ": a centre needs a width");
        // The parser gives the names in alphabetical order; they are the only texts of the file.
        rows.emplace_back(text.find("\"" + name + "\""), std::move(row));
    }
    if (rows.empty()) Refuse(uv::Utf8(file.filename()) + " has no views");
    std::ranges::sort(rows, {}, [](const auto& row) { return row.first; });
    std::set<std::string> wanted(only.begin(), only.end());
    std::vector<LookRow> out;
    for (auto& [at, row] : rows) {
        if (only.empty() || wanted.erase(row.name) > 0) out.push_back(std::move(row));
    }
    if (!wanted.empty()) Refuse("the table has no view " + *wanted.begin() + "; it has " + known);
    return out;
}

std::vector<LookMaterial> ReadPaintedMaps(const mesh::TexturingMesh& mesh, const fs::path& folder) {
    const std::vector<NamedFile> files = PngFiles(folder);
    const bool several = mesh.materials.size() > 1;
    std::vector<LookMaterial> out(mesh.materials.size());
    bool any = false;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const std::string& name = mesh.materials[i].name;
        const std::optional<fs::path> base = FileOf(files, name, several, {"basecolor"}), orm = FileOf(files, name, several, {"orm"}),
                                      rough = FileOf(files, name, several, {"roughness"}), metal = FileOf(files, name, several, {"metallic", "metalness"}),
                                      normal = FileOf(files, name, several, {"normal"}), emissive = FileOf(files, name, several, {"emissive"});
        any = any || base || orm || rough || metal || normal || emissive;
        LookMaterial& material = out[i];
        uv::ParallelFor(6, uv::Workers(), [&](std::size_t map) {
            if (map == 0 && base) material.maps.baseColor = MapOfImage(ReadImage(*base), 0, 3, true);
            if (map == 1 && orm) {
                const mesh::ImageRgba16 image = ReadImage(*orm);
                if (!rough) material.maps.roughness = MapOfImage(image, 1, 1, false);
                if (!metal) material.maps.metalness = MapOfImage(image, 2, 1, false);
            }
            if (map == 2 && rough) material.maps.roughness = MapOfImage(ReadImage(*rough), 0, 1, false);
            if (map == 3 && metal) material.maps.metalness = MapOfImage(ReadImage(*metal), 0, 1, false);
            if (map == 4 && normal) material.maps.normal = MapOfImage(ReadImage(*normal), 0, 3, false);
            if (map == 5 && emissive) material.emissive = MapOfImage(ReadImage(*emissive), 0, 3, true);
        });
    }
    if (!any) {
        Refuse("no PNG file of " + uv::Utf8(folder) + " ends in BaseColor, ORM, Roughness, Metallic, Normal or Emissive" +
               (several ? " after the name of a material of the mesh" : ""));
    }
    return out;
}

std::map<std::string, std::vector<std::uint32_t>> ReadRegions(const mesh::TexturingMesh& mesh, const fs::path& path,
                                                              const std::vector<std::uint32_t>& material, const std::vector<mesh::Float2>& centre) {
    std::vector<std::optional<mesh::ImageRgba16>> images(mesh.materials.size());
    if (fs::is_directory(path)) {
        const std::vector<NamedFile> files = PngFiles(path);
        bool any = false;
        for (std::size_t i = 0; i < images.size(); ++i) {
            if (const std::optional<fs::path> file = FileOf(files, mesh.materials[i].name, images.size() > 1, {"id"})) images[i] = ReadImage(*file), any = true;
        }
        if (!any) Refuse("no PNG file of " + uv::Utf8(path) + " ends in ID");
    } else {
        if (images.size() != 1) Refuse("the mesh has several materials: --id must be the folder of their ID maps");
        images[0] = ReadImage(path);
    }
    constexpr const char* kDigits = "0123456789abcdef";
    std::map<std::string, std::vector<std::uint32_t>> out;
    for (std::uint32_t i = 0; i < material.size(); ++i) {
        if (material[i] >= images.size() || !images[material[i]]) continue;
        const mesh::ImageRgba16& image = *images[material[i]];
        const mesh::Texel texel = mesh::TexelAt(centre[i], image.width, image.height);
        const std::array<std::uint16_t, 4> code = image.At(texel.col, texel.row);
        std::string colour;
        for (std::size_t c = 0; c < 3; ++c) {
            const unsigned v = DisplayCode8(code[c]);
            colour += kDigits[v >> 4];
            colour += kDigits[v & 15u];
        }
        out[colour].push_back(i);
    }
    return out;
}

}  // namespace uzp::preview
