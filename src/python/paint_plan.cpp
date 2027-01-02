#include "python/paint_plan.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <utility>
#include <variant>

#include "evaluator/parallel.h"
#include "evaluator/production_sources.h"
#include "evaluator/profile.h"
#include "export/fixed_names.h"
#include "export/png_writer.h"
#include "export/project_export.h"
#include "mesh/mask_image.h"
#include "python/bindings.h"
#include "python/diagnostics.h"
#include "python/edits.h"
#include "python/errors.h"
#include "python/layer_maps.h"
#include "python/material_tone.h"
#include "python/plan_reader.h"
#include "python/review.h"
#include "python/session.h"
#include "python/smart_preset.h"
#include "python/stack_sync.h"
#include "render/kernel_cache.h"
#include "surface/line.h"
#include "surface/marks.h"
#include "surface/sampling.h"
#include "surface/pattern.h"
#include "surface/stamps.h"
#include "uv/files.h"
#include "uzp_core/document/nodes.h"
#include "uzp_core/manifest/sha256.h"
#include "uzp_core/transaction/transaction.h"
#include "uzp_core/types/errors.h"

#ifndef UZP_BUILD_MODE
#error "UZP_BUILD_MODE is defined by build.zig"
#endif

namespace uzp::python {

namespace {

namespace fs = std::filesystem;
namespace json = core::json;
using core::ChannelType;

constexpr const char* kBaseName = "Base";
constexpr const char* kMarksName = "Marks";
constexpr const char* kMarkLibrarySchema = "uz/mark-library/1";
constexpr const char* kGroundName = "Ground";

// ── The plan ────────────────────────────────────────────────────────────────────────────────────

/// What a layer writes to one channel: an sRGB colour, a grey, or the image of a path.
using PaintSource = std::variant<Rgb, double, std::string>;
struct Write {
    ChannelType channel = ChannelType::BaseColor;  ///< `EmissionColor` is the stack's emissive channel
    PaintSource source;
    double opacity = 1.0;
};
struct PaintLayer {
    std::string name;
    std::vector<Write> writes;
    std::optional<double> tile_cm;  ///< of images laid on the three planes; none: in the UV
    double rotation = 0.0;
    std::map<ChannelType, core::BlendingMode> modes;  ///< of the channels that do not cover what is under them
    std::optional<SmartMaskSpec> own_mask;
    std::optional<std::string> mask_image;
    bool light = false;  ///< its emissive adds to the ones below
    bool apart = false;  ///< a glow that is hidden in the project and exported as files of its own
};
struct PaintRegion {
    std::string name;
    std::optional<Rgb> id;  ///< none: the whole sheet, only when `apart`
    std::vector<PaintLayer> layers;
    bool apart = false;  ///< hidden in the project and exported as files of its own
};
/// The Height map that is exported: what was baked and what is painted, in centimetres from white to black.
struct HeightMap {
    fs::path baked;  ///< empty: only the painted one
    double baked_cm = 0.0, painted_cm = 0.0;
};

struct PaintPlan {
    std::string name;
    fs::path mesh;
    std::optional<std::string> texture_set;
    int size = 4096;
    core::NormalMapFormat normal_format = core::NormalMapFormat::OpenGL;
    std::optional<double> extent_cm;
    double tolerance = 0.05;
    std::map<core::MeshMapUsage, std::string> mesh_maps;
    std::optional<HeightMap> height;
    PaintLayer base;
    std::vector<PaintRegion> regions;  ///< bottom to top
    std::vector<PaintLayer> glow;      ///< bottom to top, above the regions
    std::optional<std::vector<surface::Mark>> marks;  ///< in the order they are laid; none: the plan does not speak of them
};

bool IsSide(double size) {
    return size >= 128 && size <= 8192 && std::floor(size) == size && std::has_single_bit(static_cast<unsigned>(size));
}

/// What a layer takes of a stamp: its relief, or a mask between two heights in millimetres.
struct StampUse {
    std::string stamp;
    std::optional<std::pair<double, double>> mask;
    std::optional<Rgb> id;  ///< the region of the layer, for a stamp laid many times
    std::optional<std::pair<double, double>> chance;  ///< of strokes: which of them, by the number each has
};

/// What the plan says of a stamp.
struct StampEntry {
    std::vector<surface::Stamp> single;           ///< at a point, and the one on the other side
    std::optional<surface::Pattern> pattern;      ///< else many times over the region of its layer
    std::optional<double> apart_mm;               ///< scattered, this far from each other; none: in a grid
    std::optional<surface::Line> line;            ///< else along lines, or strokes
    std::optional<surface::StrokeFill> fill;            ///< strokes all over the region, `apart_mm` from each other; `pattern` says where
    bool goes_on = true;                          ///< each of its pictures, from its top to its bottom
    std::pair<double, double> heights{0.0, 1.0};  ///< of black and white as laid, in millimetres
    json::Value sha256;                           ///< of its picture, or of each by its name; null for a profile

    /// The mask reads true heights: those of the picture as it is laid, `times` its own.
    void Laid(double times) {
        heights.first *= times, heights.second *= times;
        if (heights.first == heights.second) heights = {0.0, 1.0};
    }
};

/// A picture of heights as it was found.
struct AlphaFile {
    std::shared_ptr<const surface::Alpha> alpha;
    std::pair<double, double> heights;  ///< of its black and its white, in millimetres
    std::string sha256;
    bool repeats = true;  ///< on both sides; a picture of one's own is taken at its word
    bool goes_on = true;  ///< from its top to its bottom
};

/// Reads a plan; every image it names is read once, on demand.
struct Reader : PlanReader {
    fs::path swatches, masks;
    std::map<std::string, StampEntry> stamps;    ///< by name
    std::map<std::string, StampUse> stamp_uses;  ///< by the path their image gets in `images`
    std::optional<Rgb> region_id;                ///< of the region whose layers are read
    std::map<std::string, ResourceFile> images;  ///< by path

    const json::Value* Required(const json::Object& object, const std::string& key, const std::string& where) {
        const json::Value* value = Member(object, key);
        if (value == nullptr) Problem(where, "'" + key + "' is missing");
        return value;
    }
    std::string TextAt(const json::Object& object, const std::string& key, const std::string& where) {
        const json::Value* value = Required(object, key, where);
        if (value == nullptr) return {};
        if (!value->IsString() || std::get<std::string>(value->data).empty()) {
            Problem(where, "'" + key + "' must be a text");
            return {};
        }
        return std::get<std::string>(value->data);
    }
    double Or(const json::Object& object, const std::string& key, const std::string& where, double otherwise, int least, int greatest) {
        const json::Value* value = Member(object, key);
        return value == nullptr ? otherwise : NumberAt(*value, where + ": '" + key + "'", least, greatest).value_or(otherwise);
    }
    const json::Array& ListAt(const json::Object& object, const std::string& key, const std::string& where) {
        static const json::Array kNone;
        const json::Value* value = Member(object, key);
        if (value == nullptr) return kNone;
        if (value->IsArray()) return std::get<json::Array>(value->data);
        Problem(where, "'" + key + "' must be a list");
        return kNone;
    }

    fs::path PathAt(const fs::path& from, const std::string& text) const { return (from / uv::FromUtf8(text)).lexically_normal(); }

    /// The image `path`, read and kept; returns the key it is kept by.
    std::string Image(const fs::path& path, const std::string& where) {
        const std::string key = uv::Utf8(path);
        if (images.contains(key)) return key;
        try {
            images.emplace(key, ReadResourceFile(key, ResourceUsage::TEXTURE, std::nullopt));
        } catch (const std::exception& e) {
            Problem(where, e.what());
        }
        return key;
    }

    /// The image `path` as `toned` makes it, kept under a name of its own; returns the key it is kept by.
    std::string Toned(const fs::path& path, const std::string& where, const std::string& name, const std::function<std::string(const std::string&)>& toned) {
        const std::string plain = Image(path, where);
        const std::string key = plain + "|" + name;
        if (!images.contains(plain) || images.contains(key)) return key;
        ResourceFile image = images.at(plain);
        try {
            image.bytes = toned(image.bytes);
        } catch (const std::exception& e) {
            Problem(where, e.what());
        }
        image.entry += " " + name;
        images.emplace(key, std::move(image));
        return key;
    }

    /// The channels `channels` lists; none when it is absent.
    std::optional<std::set<ChannelType>> ChannelsAt(const json::Object& object, const std::string& where) {
        static const std::map<std::string, ChannelType> kNames{{"BaseColor", ChannelType::BaseColor},
                                                               {"Roughness", ChannelType::SpecularRoughness},
                                                               {"Metallic", ChannelType::BaseMetalness},
                                                               {"Height", ChannelType::Height},
                                                               {"Emissive", ChannelType::EmissionColor},
                                                               {"Opacity", ChannelType::Opacity}};
        if (Member(object, "channels") == nullptr) return std::nullopt;
        std::set<ChannelType> out;
        for (const json::Value& item : ListAt(object, "channels", where)) {
            const auto name = item.IsString() ? kNames.find(std::get<std::string>(item.data)) : kNames.end();
            if (name == kNames.end()) Problem(where, "'channels' lists BaseColor, Roughness, Metallic, Height, Emissive or Opacity");
            else out.insert(name->second);
        }
        return out;
    }

    /// Two different heights in millimetres, [from, to].
    std::optional<std::pair<double, double>> HeightsAt(const json::Object& object, const std::string& key, const std::string& where) {
        const json::Array& list = ListAt(object, key, where);
        if (list.size() == 2 && list[0].IsNumber() && list[1].IsNumber() && std::isfinite(Real(list[0])) && std::isfinite(Real(list[1])) && Real(list[0]) != Real(list[1])) {
            return std::pair{Real(list[0]), Real(list[1])};
        }
        Problem(where, "'" + key + "' must be two different heights in millimetres, [from, to]");
        return std::nullopt;
    }

    /// The image that the stamp `name` gives, made once the mesh is read; returns the key it is kept by.
    std::string Stamped(const std::string& name, std::optional<std::pair<double, double>> mask, const std::string& where, std::optional<std::pair<double, double>> chance = std::nullopt) {
        const auto stamp = stamps.find(name);
        if (stamp == stamps.end()) Problem(where, "the plan has no stamp '" + name + "'");
        const std::optional<Rgb> id = stamp != stamps.end() && stamp->second.pattern ? region_id : std::nullopt;
        std::string key = "|stamp " + name + (id ? std::format(" in {} {} {}", (*id)[0], (*id)[1], (*id)[2]) : std::string()) + (mask ? std::format(" mask {} {}", mask->first, mask->second) : std::string(" relief"));  // no file has this name
        if (chance) key += std::format(" chance {} {}", chance->first, chance->second);
        stamp_uses[key] = {name, mask, id, chance};
        return key;
    }

    void MaskAt(const json::Object& given, const std::string& where, PaintLayer& layer) {
        const json::Value* mask = Member(given, "mask");
        if (mask == nullptr) return;
        const std::string at = where + ".mask";
        const json::Object* object = ObjectAt(*mask, at, {"type", "name", "tiling", "params", "levels", "mm", "chance"});
        if (object == nullptr) return;
        if (const json::Value* type = Member(*object, "type"); type != nullptr && type->IsString() && std::get<std::string>(type->data) == "map") {
            const std::string name = TextAt(*object, "name", at);
            if (!name.empty()) layer.mask_image = Image(PathAt(masks, name), at);
            return;
        }
        if (const json::Value* type = Member(*object, "type"); type != nullptr && type->IsString() && std::get<std::string>(type->data) == "stamp") {
            ObjectAt(*mask, at, {"type", "name", "mm", "chance"});
            const std::string name = TextAt(*object, "name", at);
            const auto known = stamps.find(name);
            std::pair<double, double> between = known == stamps.end() ? std::pair{0.0, 1.0} : known->second.heights;
            if (Member(*object, "mm") != nullptr) between = HeightsAt(*object, "mm", at).value_or(between);
            std::optional<std::pair<double, double>> chance;
            if (Member(*object, "chance") != nullptr) {
                chance = HeightsAt(*object, "chance", at);
                if (known != stamps.end() && !(known->second.line && known->second.line->brush)) Problem(at, "'chance' is for 'strokes'");
            }
            if (!name.empty()) layer.mask_image = Stamped(name, between, at, chance);
            return;
        }
        try {
            layer.own_mask = ReadSmartMask(*object, at);
        } catch (const std::exception& e) {
            Problem(at, e.what());
        }
    }

    /// The uniform values `color`, `rough`, `metal`, `emissive` and `opacity` of a layer.
    void Uniforms(const json::Object& given, const std::string& where, double opacity, PaintLayer& layer) {
        const auto colour = [&](const char* key, ChannelType channel) {
            const json::Value* value = Member(given, key);
            if (value == nullptr) return;
            if (const std::optional<Rgb> rgb = ColourAt(*value, where + ": '" + key + "'")) layer.writes.push_back({channel, *rgb, opacity});
        };
        const auto grey = [&](const char* key, ChannelType channel) {
            const json::Value* value = Member(given, key);
            if (value == nullptr) return;
            if (const std::optional<double> v = NumberAt(*value, where + ": '" + key + "'", 0, 1)) layer.writes.push_back({channel, *v, opacity});
        };
        colour("color", ChannelType::BaseColor);
        grey("rough", ChannelType::SpecularRoughness);
        grey("metal", ChannelType::BaseMetalness);
        colour("emissive", ChannelType::EmissionColor);
        grey("opacity", ChannelType::Opacity);
    }

    bool FlagAt(const json::Object& object, const std::string& key, const std::string& where) {
        const json::Value* value = Member(object, key);
        if (value == nullptr) return false;
        if (value->IsBool()) return std::get<bool>(value->data);
        Problem(where, "'" + key + "' is true or false");
        return false;
    }

    PaintLayer LayerAt(const json::Value& value, const std::string& list) {
        PaintLayer layer;
        const json::Object* given = ObjectAt(value, list, {});
        if (given == nullptr) return layer;
        layer.name = TextAt(*given, "label", list);
        const std::string where = list + " \"" + layer.name + "\"";
        const std::string type = TextAt(*given, "type", where);
        const double opacity = Or(*given, "op", where, 1.0, 0, 1);
        const std::optional<std::set<ChannelType>> listed = ChannelsAt(*given, where);
        if (type == "fill") {
            ObjectAt(value, where, {"type", "label", "comment", "op", "color", "rough", "metal", "emissive", "opacity", "smooth", "channels", "mask"});
            Uniforms(*given, where, opacity, layer);
            // A level height over the painted ones: metal does not show the weave of the cloth that it lies on.
            if (const double smooth = Or(*given, "smooth", where, 0.0, 0, 1); smooth > 0.0) {
                layer.writes.push_back({ChannelType::Height, 0.0, opacity * smooth});
                layer.modes[ChannelType::Height] = core::BlendingMode::Normal;  // the default adds
            }
        } else if (type == "relief") {
            ObjectAt(value, where, {"type", "label", "comment", "op", "map", "stamp", "mask"});
            const bool stamp = Member(*given, "stamp") != nullptr;
            if (stamp && Member(*given, "map") != nullptr) Problem(where, "it has a 'map' and a 'stamp': give one of them");
            const std::string map = TextAt(*given, stamp ? "stamp" : "map", where);
            if (stamp && !map.empty()) {
                layer.writes.push_back({ChannelType::Height, Stamped(map, std::nullopt, where), opacity});
                layer.modes[ChannelType::Height] = core::BlendingMode::SignedAddition;
            } else if (!map.empty()) layer.writes.push_back({ChannelType::Height, Image(PathAt(masks, map), where), opacity});
        } else if (type == "swatch") {
            ObjectAt(value, where, {"type", "label", "comment", "op", "swatch", "tile_cm", "rot", "height_op", "channels", "base_darken", "tone", "rough", "detail", "emissive", "mask"});
            Swatch(*given, where, opacity, listed, layer);
        } else if (type == "image") {
            ObjectAt(value, where, {"type", "label", "comment", "op", "color", "rough", "metal", "height", "emissive", "channels", "mask"});
            constexpr std::array<std::pair<const char*, ChannelType>, 5> kMaps{{{"color", ChannelType::BaseColor},
                                                                                {"rough", ChannelType::SpecularRoughness},
                                                                                {"metal", ChannelType::BaseMetalness},
                                                                                {"height", ChannelType::Height},
                                                                                {"emissive", ChannelType::EmissionColor}}};
            for (const auto& [key, channel] : kMaps) {
                if (Member(*given, key) == nullptr) continue;
                const std::string map = TextAt(*given, key, where);
                if (!map.empty()) layer.writes.push_back({channel, Image(PathAt(masks, map), where), opacity});
            }
        } else if (!type.empty()) {
            Problem(where, "the type '" + type + "' is none of swatch, fill, relief and image");
        }
        if (listed) {
            for (const ChannelType channel : *listed) {
                if (std::ranges::find(layer.writes, channel, &Write::channel) == layer.writes.end()) {
                    Problem(where, "it lists a channel it gives no value for: " + std::string(core::ToString(channel)));
                }
            }
            std::erase_if(layer.writes, [&](const Write& write) { return !listed->contains(write.channel); });
        }
        if (layer.writes.empty() && !type.empty()) Problem(where, "it writes no channel");
        MaskAt(*given, where, layer);
        return layer;
    }

    /// `<name>_tile.png`, `_rough.png` and `_height.png`, laid on the three planes.
    void Swatch(const json::Object& given, const std::string& where, double opacity, const std::optional<std::set<ChannelType>>& listed,
                PaintLayer& layer) {
        const std::string name = TextAt(given, "swatch", where);
        if (const json::Value* tile = Required(given, "tile_cm", where)) {
            const double centimetres = tile->IsNumber() ? Real(*tile) : 0.0;
            if (centimetres > 0.0) layer.tile_cm = centimetres;
            else Problem(where, "'tile_cm' must be a number of centimetres above 0");
        }
        layer.rotation = Or(given, "rot", where, 0.0, -360, 360);
        if (name.empty()) return;
        const auto wanted = [&](ChannelType channel) { return !listed || listed->contains(channel); };
        const auto image = [&](const char* ending) { return Image(PathAt(swatches, name + ending), where); };
        const json::Value* darken = Member(given, "base_darken");
        const json::Value* tone = Member(given, "tone");
        const json::Value* rough = Member(given, "rough");
        const bool detailed = Member(given, "detail") != nullptr;
        const double detail = Or(given, "detail", where, 1.0, 0, 4);
        if (tone != nullptr && darken != nullptr) Problem(where, "'base_darken' paints over the tile image, which 'tone' keeps: give one of them");
        if (tone != nullptr && !wanted(ChannelType::BaseColor)) Problem(where, "it has a 'tone' and does not write BaseColor");
        if (rough != nullptr && !wanted(ChannelType::SpecularRoughness)) Problem(where, "it has a 'rough' and does not write Roughness");
        if (detailed && !wanted(ChannelType::BaseColor) && !wanted(ChannelType::SpecularRoughness)) {
            Problem(where, "'detail' is of the colour and the roughness, and it writes neither");
        }
        const auto colour = [&]() -> std::string {
            const std::optional<Rgb> mean = tone == nullptr ? std::nullopt : ColourAt(*tone, where + ": 'tone'");
            if (!mean && !detailed) return image("_tile.png");
            const std::string of = mean ? std::format("tone {:.4f} {:.4f} {:.4f}", (*mean)[0], (*mean)[1], (*mean)[2]) : "own tone";
            return Toned(PathAt(swatches, name + "_tile.png"), where, std::format("{} x{:.3f}", of, detail),
                         [&](const std::string& png) { return TonedColour(png, mean, detail); });
        };
        const auto roughness = [&]() -> std::string {
            const std::optional<double> mean = rough == nullptr ? std::nullopt : NumberAt(*rough, where + ": 'rough'", 0, 1);
            if (!mean && !detailed) return image("_rough.png");
            const std::string of = mean ? std::format("mean {:.4f}", *mean) : "own mean";
            return Toned(PathAt(swatches, name + "_rough.png"), where, std::format("{} x{:.3f}", of, detail),
                         [&](const std::string& png) { return TonedValues(png, mean, detail); });
        };
        const json::Value* lit = Member(given, "emissive");
        const bool emissive = lit != nullptr && lit->IsBool() && std::get<bool>(lit->data);
        if (wanted(ChannelType::BaseColor)) {
            if (darken == nullptr) layer.writes.push_back({ChannelType::BaseColor, colour(), opacity});
            else if (const std::optional<Rgb> rgb = ColourAt(*darken, where + ": 'base_darken'")) layer.writes.push_back({ChannelType::BaseColor, *rgb, opacity});
        }
        if (emissive && wanted(ChannelType::EmissionColor)) layer.writes.push_back({ChannelType::EmissionColor, image("_tile.png"), opacity});
        if (wanted(ChannelType::SpecularRoughness)) layer.writes.push_back({ChannelType::SpecularRoughness, roughness(), opacity});
        if (wanted(ChannelType::BaseMetalness)) layer.writes.push_back({ChannelType::BaseMetalness, 0.0, opacity});
        if (wanted(ChannelType::Height)) layer.writes.push_back({ChannelType::Height, image("_height.png"), Or(given, "height_op", where, 0.3, 0, 1)});
    }

    PaintLayer GlowAt(const json::Value& value, const std::string& list, const std::vector<std::string>& only) {
        PaintLayer layer;
        layer.light = true;
        const json::Object* given = ObjectAt(value, list, {"name", "comment", "emissive", "op", "mask", "apart"});
        if (given == nullptr) return layer;
        layer.apart = FlagAt(*given, "apart", list);
        layer.name = TextAt(*given, "name", list);
        if (!Painted(only, layer.name)) return layer;
        const std::string where = list + " \"" + layer.name + "\"";
        const double opacity = Or(*given, "op", where, 1.0, 0, 1);
        if (const json::Value* colour = Required(*given, "emissive", where)) {
            if (const std::optional<Rgb> rgb = ColourAt(*colour, where + ": 'emissive'")) layer.writes.push_back({ChannelType::EmissionColor, *rgb, opacity});
        }
        const std::string mask = TextAt(*given, "mask", where);
        if (!mask.empty()) layer.mask_image = Image(PathAt(masks, mask), where);
        return layer;
    }

    /// Whether `wanted` has a region of that name, or no region at all.
    static bool Painted(const std::vector<std::string>& wanted, const std::string& name) {
        return wanted.empty() || std::ranges::find(wanted, name) != wanted.end();
    }

    /// `document`, laid over the common plan its `over` names (PAINT.md §7). The paths of the common plan become
    /// relative to `folder`.
    json::Value OverCommon(json::Value document) {
        const json::Value* over = document.IsObject() ? Member(std::get<json::Object>(document.data), "over") : nullptr;
        if (over == nullptr) return document;
        if (!over->IsString()) throw core::ValueError("over: must be the file of a paint plan");
        const fs::path file = PathAt(folder, std::get<std::string>(over->data));
        json::Value common = json::Parse(uv::ReadFile(file));
        if (!common.IsObject()) throw core::ValueError("over: " + uv::Utf8(file) + " is not a paint plan");
        json::Object& plan = std::get<json::Object>(common.data);
        if (plan.contains("over")) throw core::ValueError("over: " + uv::Utf8(file) + " is over another plan itself");
        const auto moved = [&](json::Value& path) {
            if (!path.IsString()) return;
            const fs::path whole = PathAt(file.parent_path(), std::get<std::string>(path.data));
            const fs::path from_here = whole.lexically_relative(folder);  // none from another drive
            path = uv::Utf8(from_here.empty() ? whole : from_here);
        };
        for (const char* key : {"swatches", "masks"}) moved(plan.try_emplace(key, ".").first->second);
        for (const char* key : {"marks_library", "alphas"}) {
            if (const auto library = plan.find(key); library != plan.end()) moved(library->second);
        }
        if (const auto mesh = plan.find("mesh"); mesh != plan.end()) moved(mesh->second);
        if (const auto maps = plan.find("mesh_maps"); maps != plan.end() && maps->second.IsObject()) {
            for (auto& [usage, path] : std::get<json::Object>(maps->second.data)) moved(path);
        }
        if (const auto height = plan.find("height"); height != plan.end() && height->second.IsObject()) {
            json::Object& of = std::get<json::Object>(height->second.data);
            if (const auto baked = of.find("baked"); baked != of.end()) moved(baked->second);
        }
        const json::Object& own = std::get<json::Object>(document.data);
        for (const auto& [key, value] : own) {
            if (key == "mesh_maps" || key == "ids" || key == "base" || key == "stamps") Lay(plan[key], value);
            else if (key == "regions" || key == "glow") LayList(plan[key], value, "name", key);
            else if (key == "marks") LayList(plan[key], value, "label", key);
            else if (key != "over") plan[key] = value;
        }
        return common;
    }
    /// The members of `value` in place of the ones of `under`, or `value` itself when they are not both objects.
    static void Lay(json::Value& under, const json::Value& value) {
        if (!under.IsObject() || !value.IsObject()) {
            under = value;
            return;
        }
        for (const auto& [key, member] : std::get<json::Object>(value.data)) std::get<json::Object>(under.data)[key] = member;
    }
    /// The items of `value` over the ones of `under` with the same `key`, the others after them.
    void LayList(json::Value& under, const json::Value& value, const char* key, const std::string& where) {
        if (!under.IsArray() || !value.IsArray()) {
            under = value;
            return;
        }
        const auto name = [&](const json::Value& item) {
            const json::Value* text = item.IsObject() ? Member(std::get<json::Object>(item.data), key) : nullptr;
            return text != nullptr && text->IsString() ? std::get<std::string>(text->data) : std::string();
        };
        json::Array& items = std::get<json::Array>(under.data);
        const std::size_t common = items.size();
        for (const json::Value& item : std::get<json::Array>(value.data)) {
            const std::string own = name(item);
            const auto same = [&](const json::Value& each) { return !own.empty() && name(each) == own; };
            const auto end = items.begin() + static_cast<std::ptrdiff_t>(common);
            const auto found = std::find_if(items.begin(), end, same);
            if (found == end) {
                items.push_back(item);
                continue;
            }
            if (std::find_if(found + 1, end, same) != end) Problem(where, "the common plan has more than one '" + own + "'");
            json::Object laid = std::get<json::Object>(item.data);
            if (const auto layers = laid.find("layers"); layers != laid.end()) {
                LayList(std::get<json::Object>(found->data)["layers"], layers->second, "label", own);
                laid.erase(layers);
            }
            Lay(*found, laid);
        }
    }

    /// Three numbers, none when they are absent or wrong.
    std::optional<uv::Vec3> PointAt(const json::Object& object, const std::string& key, const std::string& where) {
        const json::Value* value = Member(object, key);
        if (value == nullptr) return std::nullopt;
        if (value->IsArray()) {
            const json::Array& numbers = std::get<json::Array>(value->data);
            if (numbers.size() == 3 && std::ranges::all_of(numbers, [](const json::Value& each) { return each.IsNumber() && std::isfinite(Real(each)); })) {
                return uv::Vec3{Real(numbers[0]), Real(numbers[1]), Real(numbers[2])};
            }
        }
        Problem(where, "'" + key + "' must be three numbers");
        return std::nullopt;
    }

    /// The pictures of a mark and its width in millimetres.
    struct Printed {
        surface::MarkPicture picture;
        std::optional<double> size_mm;
    };
    std::map<std::string, Printed> prints;  ///< by the name in the plan

    /// The mark `name`: one of `library`, or with a slash the files `<name>_colour.png`, `_skin.png` and `_relief.png`.
    Printed PrintOf(const std::string& name, const fs::path& library) {
        std::array<std::optional<std::string>, 3> files;
        constexpr std::array<const char*, 3> kParts{"colour", "skin", "relief"};
        Printed out;
        if (name.find_first_of("/\\") != std::string::npos) {
            const fs::path start = PathAt(masks, name);
            for (std::size_t i = 0; i < kParts.size(); ++i) {
                const fs::path file = uv::FromUtf8(uv::Utf8(start) + "_" + kParts[i] + ".png");
                if (fs::is_regular_file(file)) files[i] = uv::ReadFile(file);
            }
            if (std::ranges::none_of(files, [](const auto& file) { return file.has_value(); })) {
                throw core::ValueError("no picture " + uv::Utf8(start) + "_colour.png, _skin.png or _relief.png");
            }
        } else {
            if (!fs::is_regular_file(library)) throw core::ValueError("no library of marks " + uv::Utf8(library));
            const json::Value document = json::Parse(uv::ReadFile(library));
            const json::Object* const root = std::get_if<json::Object>(&document.data);
            const json::Value* const schema = root == nullptr ? nullptr : Member(*root, "schema");
            const json::Value* const marks = root == nullptr ? nullptr : Member(*root, "marks");
            if (schema == nullptr || !schema->IsString() || std::get<std::string>(schema->data) != kMarkLibrarySchema || marks == nullptr || !marks->IsObject()) {
                throw core::ValueError(uv::Utf8(library) + " is not a library of marks (" + kMarkLibrarySchema + ")");
            }
            const json::Object& all = std::get<json::Object>(marks->data);
            const auto found = all.find(name);
            if (found == all.end()) {
                std::string known;
                for (const auto& [each, ignored] : all) known += (known.empty() ? "" : ", ") + each;
                throw core::ValueError("no mark '" + name + "': the library has " + known);
            }
            const auto wrong = [&] { return core::ValueError(uv::Utf8(library) + ": the mark '" + name + "' is not written as it must be"); };
            const json::Object* const mark = std::get_if<json::Object>(&found->second.data);
            const json::Value* const size = mark == nullptr ? nullptr : Member(*mark, "size_mm");
            if (size == nullptr || !size->IsNumber() || !(Real(*size) > 0.0)) throw wrong();
            out.size_mm = Real(*size);
            for (std::size_t i = 0; i < kParts.size(); ++i) {
                const json::Value* const part = Member(*mark, kParts[i]);
                if (part == nullptr) continue;
                const json::Object* const file = std::get_if<json::Object>(&part->data);
                const json::Value* const path = file == nullptr ? nullptr : Member(*file, "file");
                const json::Value* const sha256 = file == nullptr ? nullptr : Member(*file, "sha256");
                if (path == nullptr || !path->IsString() || sha256 == nullptr || !sha256->IsString()) throw wrong();
                files[i] = uv::ReadFile(PathAt(library.parent_path(), std::get<std::string>(path->data)));
                if (core::Sha256Hex(*files[i]) != std::get<std::string>(sha256->data)) {
                    throw core::ValueError(std::get<std::string>(path->data) + " is not the file the library names: its SHA-256 is another one");
                }
            }
        }
        out.picture = surface::ReadMark(files[0], files[1], files[2]);
        return out;
    }

    /// The alpha `name`: the folder of that name in `library`, or of a kind of it, with `alpha.json` and its picture; or with a
    /// slash a picture in `masks`, whose size `given` then says.
    AlphaFile AlphaOf(const std::string& name, const fs::path& library, const json::Object& given, const std::string& where) {
        if (name.starts_with("./") || name.starts_with("../") || name.ends_with(".png")) {
            const double width = Or(given, "width_mm", where, 0.0, 0, 100000), length = Or(given, "length_mm", where, 0.0, 0, 100000);
            const std::optional<std::pair<double, double>> heights = Member(given, "heights_mm") == nullptr ? std::nullopt : HeightsAt(given, "heights_mm", where);
            if (!(width > 0.0) || !heights) throw core::ValueError("a picture of your own needs 'width_mm' and 'heights_mm', what its black and its white are");
            const std::string png = uv::ReadFile(PathAt(masks, name));
            const mesh::ImageRgba16 image = mesh::DecodePng(png);
            return {std::make_shared<const surface::Alpha>(
                        surface::ReadAlpha(png, width, length > 0.0 ? length : width * image.height / image.width, heights->first, heights->second)),
                    *heights, core::Sha256Hex(png)};
        }
        for (const char* key : {"width_mm", "length_mm", "heights_mm"}) {
            if (Member(given, key) != nullptr) throw core::ValueError(std::string("'") + key + "' is for a picture of your own; an alpha of the library has its size, and 'size' makes it larger or smaller");
        }
        if (!fs::is_directory(library)) throw core::ValueError("no library of alphas " + uv::Utf8(library));
        std::vector<fs::path> found;
        std::error_code ignored;
        if (fs::is_regular_file(library / uv::FromUtf8(name) / "alpha.json", ignored)) found.push_back(library / uv::FromUtf8(name));
        for (const fs::directory_entry& kind : fs::directory_iterator(library)) {
            if (kind.is_directory() && fs::is_regular_file(kind.path() / uv::FromUtf8(name) / "alpha.json", ignored)) found.push_back(kind.path() / uv::FromUtf8(name));
        }
        if (found.size() != 1) throw core::ValueError((found.empty() ? "no alpha '" : "several alphas '") + name + "' in " + uv::Utf8(library));
        const fs::path file = found.front() / "alpha.json";
        const json::Value document = json::Parse(uv::ReadFile(file));
        const json::Object* const alpha = std::get_if<json::Object>(&document.data);
        std::array<double, 4> numbers{};
        constexpr std::array<const char*, 4> kNumbers{"width_mm", "length_mm", "low_mm", "high_mm"};
        for (std::size_t i = 0; i < kNumbers.size(); ++i) {
            const json::Value* const number = alpha == nullptr ? nullptr : Member(*alpha, kNumbers[i]);
            if (number == nullptr || !number->IsNumber() || !std::isfinite(Real(*number))) throw core::ValueError(uv::Utf8(file) + ": '" + kNumbers[i] + "' is missing or no number");
            numbers[i] = Real(*number);
        }
        if (!(numbers[0] > 0.0) || !(numbers[1] > 0.0) || numbers[2] == numbers[3]) throw core::ValueError(uv::Utf8(file) + ": its size is not above 0, or its black and white are the same height");
        const std::string png = uv::ReadFile(found.front() / "height.png");
        const json::Value* const tiles = Member(*alpha, "tiles");
        const std::string sides = tiles != nullptr && tiles->IsString() ? std::get<std::string>(tiles->data) : "no";
        return {std::make_shared<const surface::Alpha>(surface::ReadAlpha(png, numbers[0], numbers[1], numbers[2], numbers[3])),
                {numbers[2], numbers[3]}, core::Sha256Hex(png), sides == "both", sides == "both" || sides == "along"};
    }

    void Stamps(const json::Object& given) {
        const fs::path library = Member(given, "alphas") != nullptr ? PathAt(folder, TextAt(given, "alphas", "the plan"))
                                                                     : render::DefaultDxcompilerPath().parent_path() / "assets" / "alphas";
        const json::Value* const all = Member(given, "stamps");
        const json::Object* const named = all == nullptr ? nullptr : ObjectAt(*all, "stamps", {});
        if (named == nullptr) return;
        for (const auto& [name, value] : *named) {
            const std::string where = "stamps \"" + name + "\"";
            StampEntry& entry = stamps[name];
            const json::Object* object = ObjectAt(value, where, {"alpha", "comment", "at", "repeat", "scatter", "up", "turn", "size", "depth", "bend", "flip", "both", "width_mm", "length_mm", "heights_mm", "along", "profile", "strokes"});
            if (object == nullptr) continue;
            const json::Value *const repeat = Member(*object, "repeat"), *const scatter = Member(*object, "scatter"), *const along = Member(*object, "along"), *const strokes = Member(*object, "strokes");
            const bool at_point = Member(*object, "at") != nullptr;
            if (at_point + (repeat != nullptr) + (scatter != nullptr) + (along != nullptr) + (strokes != nullptr) != 1) {
                Problem(where, "it needs one of 'at', a point, 'repeat', all over the region of its layer, 'scatter', single ones over it, 'along', lines, and 'strokes', of a brush");
                continue;
            }
            surface::Stamp stamp;
            stamp.name = where;
            if (at_point) stamp.at = PointAt(*object, "at", where).value_or(uv::Vec3{}) * 100.0;
            stamp.up = PointAt(*object, "up", where).value_or(stamp.up);
            if (!(Length(stamp.up) > 0.0)) Problem(where, "'up' has no length");
            stamp.turn = Or(*object, "turn", where, 0.0, -360, 360);
            stamp.size = Or(*object, "size", where, 1.0, 0, 1000);
            if (!(stamp.size > 0.0)) Problem(where, "'size' must be above 0: 1 is the true size");
            stamp.depth = Or(*object, "depth", where, 1.0, -10, 10);
            stamp.bend = Or(*object, "bend", where, stamp.bend, 10, 180);
            stamp.flip = FlagAt(*object, "flip", where);
            if (along != nullptr) {
                Along(*object, *along, library, where, stamp, entry);
                continue;
            }
            if (Member(*object, "profile") != nullptr) Problem(where, "'profile' is for 'along', a line");
            if (strokes != nullptr) {
                Strokes(*object, *strokes, library, where, stamp, entry);
                continue;
            }
            std::vector<std::pair<std::shared_ptr<const surface::Alpha>, double>> alphas;
            const bool repeats = Alphas(*object, library, where, alphas, entry);
            if (alphas.empty()) continue;
            entry.Laid(stamp.size * stamp.depth);
            if (at_point) {
                if (alphas.size() > 1) Problem(where, "one point takes one 'alpha'");
                stamp.alpha = alphas.front().first;
                entry.single.push_back(stamp);
                if (FlagAt(*object, "both", where)) entry.single.push_back(surface::Mirrored(std::move(stamp)));
                continue;
            }
            for (const char* key : {"flip", "both", "bend"}) {
                if (Member(*object, key) != nullptr) Problem(where, std::string("'") + key + "' is for a stamp at a point");
            }
            surface::Pattern& pattern = entry.pattern.emplace();
            pattern.name = where, pattern.alphas = std::move(alphas), pattern.up = stamp.up, pattern.turn = stamp.turn;
            pattern.size = stamp.size, pattern.depth = stamp.depth;
            if (repeat != nullptr) Repeat(*repeat, where + ": 'repeat'", repeats, pattern);
            else entry.apart_mm = Scattered(*scatter, where + ": 'scatter'", pattern);
        }
    }

    /// The `alpha` of a stamp: one name, or several with the share of each. True when all of them go on over their edges.
    bool Alphas(const json::Object& given, const fs::path& library, const std::string& where,
                std::vector<std::pair<std::shared_ptr<const surface::Alpha>, double>>& out, StampEntry& entry) {
        const json::Value* const alpha = Required(given, "alpha", where);
        if (alpha == nullptr) return false;
        std::map<std::string, double> names;
        if (alpha->IsObject()) {
            for (const auto& [name, share] : std::get<json::Object>(alpha->data)) {
                const double part = NumberAt(share, where + ": the share of '" + name + "'", 0, 1000000).value_or(0.0);
                if (part > 0.0) names[name] = part;
            }
            if (names.empty()) Problem(where, "'alpha' needs one with a share above 0");
        } else if (const std::string one = TextAt(given, "alpha", where); !one.empty()) {
            names[one] = 1.0;
        }
        json::Object hashes;
        bool repeats = true;
        try {
            for (const auto& [name, share] : names) {
                const AlphaFile file = AlphaOf(name, library, given, where);
                entry.heights = out.empty() ? file.heights
                                            : std::pair{std::min(entry.heights.first, file.heights.first), std::max(entry.heights.second, file.heights.second)};
                out.push_back({file.alpha, share});
                hashes[name] = file.sha256;
                repeats = repeats && file.repeats, entry.goes_on = entry.goes_on && file.goes_on;
            }
        } catch (const std::exception& e) {
            Problem(where, e.what());
            out.clear();
            return false;
        }
        if (alpha->IsObject()) entry.sha256 = hashes;
        else if (!hashes.empty()) entry.sha256 = hashes.begin()->second;
        return repeats;
    }

    surface::Overlap OverlapAt(const json::Object& given, const std::string& where, surface::Overlap otherwise) {
        if (Member(given, "overlap") == nullptr) return otherwise;
        const std::string rule = TextAt(given, "overlap", where);
        if (rule == "sum") return surface::Overlap::sum;
        if (rule == "later") return surface::Overlap::later;
        if (rule != "higher") Problem(where, "'overlap' is none of higher, sum and later");
        return surface::Overlap::higher;
    }

    /// A stamp along lines; `common` has what it shares with a stamp at a point.
    void Along(const json::Object& object, const json::Value& value, const fs::path& library, const std::string& where, const surface::Stamp& common, StampEntry& entry) {
        for (const char* key : {"up", "turn"}) {
            if (Member(object, key) != nullptr) Problem(where, std::string("'") + key + "' is not for a line: the top of its picture points along it");
        }
        const std::string at = where + ": 'along'";
        const json::Object* const given = ObjectAt(value, at, {"points", "file", "closed", "corner", "step_mm", "taper_mm", "fade_mm", "reach_mm", "overlap"});
        if (given == nullptr) return;
        surface::Line& line = entry.line.emplace();
        line.name = where, line.size = common.size, line.depth = common.depth, line.bend = common.bend;
        line.corner = Or(*given, "corner", at, line.corner, 0, 180), line.reach_mm = Or(*given, "reach_mm", at, line.reach_mm, 0, 1000);
        line.taper_mm = Or(*given, "taper_mm", at, 0.0, 0, 100000), line.fade_mm = Or(*given, "fade_mm", at, 0.0, 0, 100000);
        line.overlap = OverlapAt(*given, at, line.overlap);
        if (Member(*given, "step_mm") != nullptr) line.step_mm = Or(*given, "step_mm", at, 0.0, 0, 100000);
        if (const json::Value* const profile = Member(object, "profile"); profile != nullptr) {
            for (const char* key : {"alpha", "width_mm", "length_mm", "heights_mm"}) {
                if (Member(object, key) != nullptr) Problem(where, std::string("it has a 'profile', which takes no '") + key + "'");
            }
            if (line.step_mm) Problem(at, "'step_mm' is for an 'alpha': a profile is the same all the way");
            line.alpha = ProfileAt(*profile, where + ": 'profile'", entry);
        } else {
            std::vector<std::pair<std::shared_ptr<const surface::Alpha>, double>> alphas;
            Alphas(object, library, where, alphas, entry);
            if (alphas.size() > 1) Problem(where, "a line takes one 'alpha'");
            if (alphas.empty()) return;
            line.alpha = alphas.front().first;
            const double length = line.alpha->length_mm * line.size;
            if (!line.step_mm && !entry.goes_on) Problem(at, "it needs 'step_mm', from one to the next: the picture does not go on over its own ends");
            if (line.step_mm && *line.step_mm < length * 0.999) Problem(at, std::format("'step_mm' is less than the {:.4g} mm that the picture is long", length));
        }
        entry.Laid(line.size * line.depth);
        LinesAt(*given, at, line);
        for (surface::Line::Way& way : line.ways) way.flip = common.flip, way.closed = FlagAt(*given, "closed", at);
        if (!FlagAt(object, "both", where)) return;
        for (std::size_t i = 0, count = line.ways.size(); i < count; ++i) line.ways.push_back(surface::Mirrored(line.ways[i]));
    }

    /// The strokes of a brush whose tip is the `alpha`; `common` has what it shares with a stamp at a point.
    void Strokes(const json::Object& object, const json::Value& value, const fs::path& library, const std::string& where, const surface::Stamp& common, StampEntry& entry) {
        for (const char* key : {"up", "depth"}) {
            if (Member(object, key) != nullptr) Problem(where, std::string("'") + key + "' is not for strokes: the top of the tip points along them, and 'height_mm' says how thick the paint is");
        }
        const std::string at = where + ": 'strokes'";
        const json::Object* const given = ObjectAt(value, at, {"points", "file", "fill", "erase", "every", "flow", "most", "height_mm", "pressure", "vary", "seed", "taper_mm", "fade_mm", "reach_mm"});
        if (given == nullptr) return;
        surface::Line& line = entry.line.emplace();
        surface::Brush& brush = line.brush.emplace();
        line.name = where, line.size = common.size, line.bend = common.bend, line.corner = 180.0;
        line.reach_mm = Or(*given, "reach_mm", at, line.reach_mm, 0, 1000);
        line.taper_mm = Or(*given, "taper_mm", at, 0.0, 0, 100000), line.fade_mm = Or(*given, "fade_mm", at, 0.0, 0, 100000);
        brush.turn = common.turn;
        brush.every = Or(*given, "every", at, brush.every, 0, 100);
        if (brush.every < 0.01) Problem(at, "'every', from print to print in lengths of the tip, is at least 0.01");
        brush.flow = Or(*given, "flow", at, brush.flow, 0, 1), brush.most = Or(*given, "most", at, brush.most, 0, 1);
        brush.height_mm = Or(*given, "height_mm", at, brush.height_mm, -100, 100);
        if (brush.height_mm == 0.0) Problem(at, "'height_mm' is not 0; without a layer 'relief' the paint is flat");
        brush.seed = static_cast<std::int64_t>(Or(*given, "seed", at, 1.0, 0, 1000000000));
        if (const json::Value* const pressure = Member(*given, "pressure"); pressure != nullptr) {
            if (const json::Object* const by = ObjectAt(*pressure, at + ", 'pressure'", {"size", "flow"}); by != nullptr) {
                brush.press_size = Or(*by, "size", at, brush.press_size, 0, 1), brush.press_flow = Or(*by, "flow", at, brush.press_flow, 0, 1);
            }
        }
        double vary_length = 0.0;
        if (const json::Value* const vary = Member(*given, "vary"); vary != nullptr) {
            if (const json::Object* const by = ObjectAt(*vary, at + ", 'vary'", {"size", "turn", "place_mm", "flow", "length"}); by != nullptr) {
                brush.vary_size = Or(*by, "size", at, 0.0, 0, 1), brush.vary_turn = Or(*by, "turn", at, 0.0, 0, 180);
                brush.vary_place_mm = Or(*by, "place_mm", at, 0.0, 0, 1000), brush.vary_flow = Or(*by, "flow", at, 0.0, 0, 1);
                vary_length = Or(*by, "length", at, 0.0, 0, 1);
                if (brush.vary_size > 0.9 || vary_length > 0.9) Problem(at, "'size' and 'length' of 'vary' are at most 0.9, or some would have none");
            }
        }
        std::vector<std::pair<std::shared_ptr<const surface::Alpha>, double>> alphas;
        Alphas(object, library, where, alphas, entry);
        if (alphas.size() > 1) Problem(where, "a brush has one 'alpha', its tip");
        if (alphas.empty()) return;
        line.alpha = alphas.front().first;
        // What lies at the surface gives no paint, or the corners of a tip that also goes in would show.
        brush.low_mm = entry.heights.second > 0.0 ? std::max(0.0, entry.heights.first) : entry.heights.first, brush.high_mm = entry.heights.second;
        entry.heights = {0.0, brush.height_mm};
        const bool both = FlagAt(object, "both", where);
        if (const json::Value* const fill = Member(*given, "fill"); fill != nullptr) {
            for (const char* key : {"points", "file", "erase"}) {
                if (Member(*given, key) != nullptr) Problem(at, std::string("'fill' finds its own ways and takes no '") + key + "'");
            }
            if (both) Problem(where, "'both' is for strokes with points");
            FillAt(*fill, at + ", 'fill'", vary_length, line, entry);
            return;
        }
        if (vary_length > 0.0) Problem(at, "'length' of 'vary' is for 'fill'");
        LinesAt(*given, at, line);
        if (const json::Value* const erase = Member(*given, "erase"); erase != nullptr) {
            surface::Line off;
            LinesAt(json::Object{{"points", *erase}}, at + ", 'erase'", off);
            for (surface::Line::Way& way : off.ways) way.erase = true, line.ways.push_back(std::move(way));
        }
        for (surface::Line::Way& way : line.ways) way.flip = common.flip;
        if (!both) return;
        // Before what takes paint away, on both sides.
        std::vector<surface::Line::Way> ways;
        for (const bool erase : {false, true}) {
            for (const bool other : {false, true}) {
                for (const surface::Line::Way& way : line.ways) {
                    if (way.erase == erase) ways.push_back(other ? surface::Mirrored(way) : way);
                }
            }
        }
        line.ways = std::move(ways);
    }

    void FillAt(const json::Value& value, const std::string& where, double vary_length, surface::Line& line, StampEntry& entry) {
        const json::Object* const given = ObjectAt(value, where, {"apart_mm", "length_mm", "way", "turn", "wander", "amount"});
        if (given == nullptr) return;
        surface::StrokeFill& fill = entry.fill.emplace();
        line.may_miss = true;
        fill.way = PointAt(*given, "way", where).value_or(fill.way);
        if (!(Length(fill.way) > 0.0)) Problem(where, "'way' has no length");
        fill.turn = Or(*given, "turn", where, 0.0, -360, 360), fill.wander = Or(*given, "wander", where, 0.0, 0, 180);
        fill.length_mm = Or(*given, "length_mm", where, 0.0, 0, 100000), fill.vary_length = vary_length, fill.seed = line.brush->seed;
        entry.apart_mm = Or(*given, "apart_mm", where, 0.0, 0, 100000);
        if (!(fill.length_mm > 0.0) || !(*entry.apart_mm > 0.0)) Problem(where, "it needs 'apart_mm', from one stroke to the next, and 'length_mm', above 0");
        surface::Pattern& places = entry.pattern.emplace();
        places.name = line.name, places.alphas = {{line.alpha, 1.0}}, places.seed = fill.seed;
        places.amount = Or(*given, "amount", where, 1.0, 0, 1);
    }

    std::shared_ptr<const surface::Alpha> ProfileAt(const json::Value& value, const std::string& where, StampEntry& entry) {
        static const std::map<std::string, surface::ProfileShape> kShapes{
            {"round", surface::ProfileShape::round}, {"smooth", surface::ProfileShape::smooth}, {"flat", surface::ProfileShape::flat}, {"sharp", surface::ProfileShape::sharp}};
        const json::Object* const given = ObjectAt(value, where, {"shape", "width_mm", "height_mm", "edge_mm"});
        if (given == nullptr) return nullptr;
        const auto shape = kShapes.find(TextAt(*given, "shape", where));
        if (shape == kShapes.end()) Problem(where, "'shape' is none of round, smooth, flat and sharp");
        const double width = Or(*given, "width_mm", where, 0.0, 0, 100000), height = Or(*given, "height_mm", where, 0.0, -100000, 100000);
        if (!(width > 0.0) || height == 0.0) Problem(where, "it needs 'width_mm', above 0, and 'height_mm', below 0 for a groove");
        if (Member(*given, "edge_mm") != nullptr && shape != kShapes.end() && shape->second != surface::ProfileShape::flat) Problem(where, "'edge_mm' is for the shape flat");
        const double edge = Or(*given, "edge_mm", where, 0.0, 0, 100000);
        if (!(width > 0.0) || shape == kShapes.end()) return nullptr;
        entry.heights = {0.0, height / 10.0};  // all of it but its very edge
        return std::make_shared<const surface::Alpha>(surface::ProfileOf(shape->second, width, height, edge));
    }

    /// The `points` of `given`, or those of its `file`: one line, or a list of lines.
    void LinesAt(const json::Object& given, const std::string& where, surface::Line& line) {
        const json::Value* points = Member(given, "points");
        json::Value document;
        if ((points != nullptr) == (Member(given, "file") != nullptr)) {
            Problem(where, "it needs 'points' or a 'file' with them");
            return;
        }
        if (points == nullptr) {
            try {
                document = json::Parse(uv::ReadFile(PathAt(folder, TextAt(given, "file", where))));
            } catch (const std::exception& e) {
                Problem(where, e.what());
                return;
            }
            points = document.IsObject() ? Member(std::get<json::Object>(document.data), "points") : &document;
        }
        const auto list = [](const json::Value* each) { return each != nullptr && each->IsArray() ? &std::get<json::Array>(each->data) : nullptr; };
        const json::Array* const all = list(points);
        const json::Array* const first = all == nullptr || all->empty() ? nullptr : list(&all->front());
        const bool several = first != nullptr && !first->empty() && first->front().IsArray();
        const auto read = [&](const json::Value& one, const std::string& name) {
            surface::Line::Way way;
            const json::Array* const places = list(&one);
            bool good = places != nullptr;
            for (std::size_t i = 0; good && i < places->size(); ++i) {
                const json::Array* const numbers = list(&(*places)[i]);
                good = numbers != nullptr && (numbers->size() == 3 || numbers->size() == 4) &&
                       std::ranges::all_of(*numbers, [](const json::Value& each) { return each.IsNumber() && std::isfinite(Real(each)); });
                if (!good) break;
                way.points.push_back(uv::Vec3{Real((*numbers)[0]), Real((*numbers)[1]), Real((*numbers)[2])} * 100.0);
                way.widths.push_back(numbers->size() == 4 ? Real((*numbers)[3]) : 1.0);
                good = way.widths.back() >= 0.0 && way.widths.back() <= 100.0;
            }
            if (good) line.ways.push_back(std::move(way));
            else Problem(where, name + " must be a list of points, each three numbers in metres, and a fourth when the line is wider or narrower there, 0 to 100 times");
        };
        if (!several) read(points == nullptr ? json::Value{} : *points, "'points'");
        for (std::size_t i = 0; several && i < all->size(); ++i) read((*all)[i], std::format("line {} of 'points'", i));
    }

    /// What `repeat` and `scatter` share.
    void Many(const json::Object& given, const std::string& where, surface::Pattern& pattern) {
        pattern.amount = Or(given, "amount", where, 1.0, 0, 1);
        pattern.seed = static_cast<std::int64_t>(Or(given, "seed", where, 1.0, 0, 1000000000));
        pattern.overlap = OverlapAt(given, where, pattern.overlap);
        const json::Value* const vary = Member(given, "vary");
        const json::Object* const by = vary == nullptr ? nullptr : ObjectAt(*vary, where + ", 'vary'", {"size", "turn", "depth", "place_mm"});
        if (by == nullptr) return;
        pattern.vary.turn = Or(*by, "turn", where, 0.0, 0, 180), pattern.vary.place = Or(*by, "place_mm", where, 0.0, 0, 100000);
        pattern.vary.size = Or(*by, "size", where, 0.0, 0, 1), pattern.vary.depth = Or(*by, "depth", where, 0.0, 0, 1);
        if (pattern.vary.size > 0.9) Problem(where, "'size' of 'vary' is at most 0.9, or some would have no size");
    }

    void Repeat(const json::Value& value, const std::string& where, bool repeats, surface::Pattern& pattern) {
        const json::Object* const given = ObjectAt(value, where, {"even_cm", "step_mm", "shift", "whole", "amount", "vary", "seed", "overlap"});
        if (given == nullptr) return;
        Many(*given, where, pattern);
        pattern.even_cm = Or(*given, "even_cm", where, pattern.even_cm, 0, 1000);
        pattern.shift = Or(*given, "shift", where, 0.0, -1, 1);
        pattern.whole = FlagAt(*given, "whole", where);
        if (Member(*given, "step_mm") != nullptr) {
            const json::Array& step = ListAt(*given, "step_mm", where);
            const auto length = [&](std::size_t i) { return step.size() == 2 && step[i].IsNumber() && std::isfinite(Real(step[i])) ? Real(step[i]) : 0.0; };
            if (length(0) > 0.0 && length(1) > 0.0) pattern.step_mm = {length(0), length(1)};
            else Problem(where, "'step_mm' must be two lengths above 0, across and up");
        } else if (!repeats || pattern.alphas.size() > 1) {
            Problem(where, std::string("it needs 'step_mm', from one to the next: ") + (repeats ? "several pictures do not join" : "the picture does not go on over its own edges"));
        } else if (given->size() > (Member(*given, "even_cm") != nullptr ? 1u : 0u)) {
            Problem(where, "without 'step_mm' the picture goes on over its own edges, and only 'even_cm' has something to change");
        }
    }

    /// Returns how far from each other they lie, in millimetres.
    std::optional<double> Scattered(const json::Value& value, const std::string& where, surface::Pattern& pattern) {
        const json::Object* const given = ObjectAt(value, where, {"apart_mm", "amount", "vary", "seed", "overlap"});
        if (given == nullptr) return 0.0;
        Many(*given, where, pattern);
        if (pattern.vary.place > 0.0) Problem(where, "'place_mm' of 'vary' is for 'repeat': these have no places to leave");
        const double apart = Required(*given, "apart_mm", where) == nullptr ? 0.0 : Or(*given, "apart_mm", where, 0.0, 0, 100000);
        if (Member(*given, "apart_mm") != nullptr && !(apart > 0.0)) Problem(where, "'apart_mm' must be above 0");
        return apart;
    }

    void Marks(const json::Object& given, PaintPlan& plan) {
        const fs::path library = Member(given, "marks_library") != nullptr ? PathAt(folder, TextAt(given, "marks_library", "the plan"))
                                                                          : render::DefaultDxcompilerPath().parent_path() / "assets" / "marks" / "library.json";
        if (Member(given, "marks") == nullptr) return;
        plan.marks.emplace();
        std::size_t index = 0;
        for (const json::Value& item : ListAt(given, "marks", "the plan")) {
            const std::string at = "marks[" + std::to_string(index++) + "]";
            const json::Object* object = ObjectAt(item, at, {"mark", "label", "comment", "at", "up", "size", "turn", "depth", "strength", "reach", "flip", "both"});
            if (object == nullptr) continue;
            surface::Mark mark;
            mark.name = at + " \"" + TextAt(*object, "label", at) + "\"";
            const std::string where = mark.name, name = TextAt(*object, "mark", where);
            if (Required(*object, "at", where) != nullptr) mark.at = PointAt(*object, "at", where).value_or(uv::Vec3{}) * 100.0;
            mark.up = PointAt(*object, "up", where).value_or(mark.up);
            if (!(Length(mark.up) > 0.0)) Problem(where, "'up' has no length");
            mark.turn = Or(*object, "turn", where, 0.0, -360, 360);
            mark.depth = Or(*object, "depth", where, 1.0, 0, 4);
            mark.strength = Or(*object, "strength", where, 1.0, 0, 1);
            mark.reach_mm = Or(*object, "reach", where, mark.reach_mm, 1, 1000);
            mark.flip = FlagAt(*object, "flip", where);
            mark.size_mm = Or(*object, "size", where, 0.0, 1, 10000);
            if (!name.empty()) {
                try {
                    auto found = prints.find(name);
                    if (found == prints.end()) found = prints.emplace(name, PrintOf(name, library)).first;
                    mark.picture = found->second.picture;
                    if (mark.size_mm == 0.0) mark.size_mm = found->second.size_mm.value_or(0.0);
                    if (mark.size_mm == 0.0 && Member(*object, "size") == nullptr) Problem(where, "'size' is missing: the width of the picture in millimetres");
                } catch (const std::exception& e) {
                    Problem(where, e.what());
                }
            }
            const bool both = FlagAt(*object, "both", where);
            plan.marks->push_back(mark);
            if (both) plan.marks->push_back(surface::Mirrored(std::move(mark)));
        }
    }

    PaintPlan PlanAt(const json::Value& document, const std::vector<std::string>& only) {
        PaintPlan plan;
        const json::Object* given = ObjectAt(document, "the plan", {"schema", "comment", "name", "mesh", "texture_set", "size", "normal_format", "extent_cm", "mesh_maps", "height",
                                                                    "swatches", "masks", "ids", "tolerance", "base", "regions", "glow", "marks", "marks_library",
                                                                    "stamps", "alphas", "over"});
        if (given == nullptr) return plan;
        if (const std::string schema = TextAt(*given, "schema", "the plan"); !schema.empty() && schema != kPaintPlanSchema) {
            Problem("schema", std::string("must be \"") + kPaintPlanSchema + "\"");
        }
        plan.name = TextAt(*given, "name", "the plan");
        plan.mesh = PathAt(folder, TextAt(*given, "mesh", "the plan"));
        if (Member(*given, "texture_set") != nullptr) plan.texture_set = TextAt(*given, "texture_set", "the plan");
        if (const json::Value* size = Member(*given, "size")) {
            if (size->IsNumber() && IsSide(Real(*size))) plan.size = static_cast<int>(Real(*size));
            else Problem("size", "must be a power of two from 128 to 8192");
        }
        if (Member(*given, "normal_format") != nullptr) {
            const std::string format = TextAt(*given, "normal_format", "the plan");
            if (format == "directx") plan.normal_format = core::NormalMapFormat::DirectX;
            else if (!format.empty() && format != "opengl") Problem("normal_format", "is opengl or directx");
        }
        if (const json::Value* extent = Member(*given, "extent_cm")) {
            if (extent->IsNumber() && Real(*extent) > 0.0) plan.extent_cm = Real(*extent);
            else Problem("extent_cm", "must be a number of centimetres above 0");
        }
        plan.tolerance = Or(*given, "tolerance", "the plan", plan.tolerance, 0, 1);
        const auto inside = [&](const char* key) {
            return Member(*given, key) == nullptr ? folder : PathAt(folder, TextAt(*given, key, "the plan"));
        };
        swatches = inside("swatches");
        masks = inside("masks");

        if (const json::Value* maps = Required(*given, "mesh_maps", "the plan")) {
            if (const json::Object* named = ObjectAt(*maps, "mesh_maps", {})) {
                for (const auto& [name, file] : *named) {
                    const std::optional<core::MeshMapUsage> usage = core::FromString<core::MeshMapUsage>(name);
                    if (!usage) Problem("mesh_maps", "'" + name + "' is not a mesh map");
                    else if (!file.IsString()) Problem("mesh_maps", "'" + name + "' must be a file");
                    else plan.mesh_maps[*usage] = Image(PathAt(folder, std::get<std::string>(file.data)), "mesh_maps");
                }
                for (const core::MeshMapUsage usage : {core::MeshMapUsage::ID, core::MeshMapUsage::AO}) {
                    if (!plan.mesh_maps.contains(usage)) Problem("mesh_maps", "'" + std::string(core::ToString(usage)) + "' is missing");
                }
            }
        }

        if (const json::Value* height = Member(*given, "height")) {
            if (const json::Object* of = ObjectAt(*height, "height", {"baked", "baked_cm", "painted_cm"})) {
                HeightMap map;
                const auto depth = [&](const char* key) { return Member(*of, key) == nullptr ? 0.0 : Or(*of, key, "height", 0.0, 0, 1000); };
                map.baked_cm = depth("baked_cm");
                map.painted_cm = depth("painted_cm");
                if (Member(*of, "baked") != nullptr) {
                    map.baked = PathAt(folder, TextAt(*of, "baked", "height"));
                    if (!fs::is_regular_file(map.baked)) Problem("height", "there is no file " + uv::Utf8(map.baked));
                }
                if (map.baked.empty() != (map.baked_cm == 0.0)) Problem("height", "'baked' and 'baked_cm', the 'depth_cm' of its bake report, go together");
                if (map.baked_cm + map.painted_cm == 0.0) Problem("height", "give 'baked' with 'baked_cm', 'painted_cm' or both");
                plan.height = map;
            }
        }

        std::map<std::string, Rgb> ids;
        if (const json::Value* table = Member(*given, "ids")) {
            if (const json::Object* named = ObjectAt(*table, "ids", {})) {
                for (const auto& [name, value] : *named) {
                    if (const std::optional<Rgb> colour = ColourAt(value, "ids: '" + name + "'")) ids[name] = *colour;
                }
            }
        }

        plan.base.name = kBaseName;
        if (const json::Value* base = Member(*given, "base")) {
            if (const json::Object* values = ObjectAt(*base, "base", {"color", "rough", "metal", "emissive", "opacity"})) Uniforms(*values, "base", 1.0, plan.base);
        }
        const std::array<Write, 4> defaults{Write{ChannelType::BaseColor, Rgb{0.5, 0.5, 0.5}}, Write{ChannelType::SpecularRoughness, 0.7},
                                            Write{ChannelType::BaseMetalness, 0.0}, Write{ChannelType::EmissionColor, Rgb{0.0, 0.0, 0.0}}};
        for (const Write& write : defaults) {
            if (std::ranges::find(plan.base.writes, write.channel, &Write::channel) == plan.base.writes.end()) plan.base.writes.push_back(write);
        }

        Stamps(*given);  // before the layers, which name them
        std::set<std::string> names{kBaseName};
        if (Member(*given, "marks") != nullptr) names.insert(kMarksName);
        const auto unique = [&](const std::string& name, const std::string& where) {
            if (!name.empty() && !names.insert(name).second) Problem(where, "the name '" + name + "' is taken: every region and glow has its own");
        };
        for (const json::Value& item : ListAt(*given, "regions", "the plan")) {
            const std::string at = "regions[" + std::to_string(plan.regions.size()) + "]";
            PaintRegion& region = plan.regions.emplace_back();
            const json::Object* object = ObjectAt(item, at, {"name", "id", "layers", "comment", "reference_piece", "apart"});
            if (object == nullptr) continue;
            region.name = TextAt(*object, "name", at);
            unique(region.name, at);
            const std::string where = region.name.empty() ? at : region.name;
            region.apart = FlagAt(*object, "apart", where);
            if (const json::Value* id = region.apart ? Member(*object, "id") : Required(*object, "id", where)) {
                const auto named = id->IsString() ? ids.find(std::get<std::string>(id->data)) : ids.end();
                if (named != ids.end()) region.id = named->second;
                else if (id->IsString() && !std::get<std::string>(id->data).starts_with("#")) Problem(where, "'ids' has no colour named '" + std::get<std::string>(id->data) + "'");
                else region.id = ColourAt(*id, where + ": 'id'").value_or(Rgb{});
            }
            region_id = region.id;
            if (!Painted(only, region.name)) continue;  // its layers are not read: their images may not exist yet
            const json::Array& layers = ListAt(*object, "layers", where);
            if (layers.empty()) Problem(where, "it has no layers");
            for (const json::Value& layer : layers) region.layers.push_back(LayerAt(layer, where));
        }
        if (plan.regions.empty()) Problem("the plan", "it has no regions");
        for (const json::Value& item : ListAt(*given, "glow", "the plan")) {
            plan.glow.push_back(GlowAt(item, "glow[" + std::to_string(plan.glow.size()) + "]", only));
            unique(plan.glow.back().name, "glow");
        }
        Marks(*given, plan);
        for (const std::string& name : only) {
            if (name == kBaseName || name == kMarksName || !names.contains(name)) Problem("--only", "the plan has no region or glow '" + name + "'");
        }
        return plan;
    }
};

// ── Painting ────────────────────────────────────────────────────────────────────────────────────

/// Builds the nodes of a plan in one transaction.
class Painter {
public:
    Painter(core::Edit& edit, store::ProjectStore& store, const PaintPlan& plan, const std::map<std::string, ResourceFile>& images,
            const StackHandle& stack, double extent_cm)
        : edit_(edit), store_(store), plan_(plan), images_(images), stack_(stack), extent_cm_(extent_cm) {}

    /// `fresh`: the project was just made, so its layers are the template's and not the user's.
    void Setup(bool fresh) {
        while (fresh && !Roots().empty()) RemoveNode(edit_.project(), Roots().front().uid);
        core::TextureSet& set = EditSet(edit_, stack_.texture_set);
        set.resolution.width = plan_.size;
        set.resolution.height = plan_.size;
        for (const auto& [usage, path] : plan_.mesh_maps) {
            const std::string sha256 = Imported(path, "mesh_maps");
            const auto bound = EditSet(edit_, stack_.texture_set).mesh_maps.find(usage);
            if (bound != EditSet(edit_, stack_.texture_set).mesh_maps.end() && bound->second.resource == sha256) continue;
            SetMeshMapResource(edit_, stack_.texture_set, usage, ResourceIdHandle{"project", images_.at(path).entry, sha256});
        }
        std::map<ChannelType, core::Channel>& channels = EditStack(edit_, stack_).channels;
        if (!channels.contains(ChannelType::Emissive) && !channels.contains(ChannelType::EmissionColor)) {
            channels[ChannelType::Emissive] = core::Channel{core::ChannelFormat::sRGB8, "", {}};
        }
        // Only a plan that names an opacity has the channel: with it the paint has an Opacity map.
        const auto cuts = [](const PaintLayer& layer) { return std::ranges::find(layer.writes, ChannelType::Opacity, &Write::channel) != layer.writes.end(); };
        if (!channels.contains(ChannelType::Opacity) &&
            (cuts(plan_.base) || std::ranges::any_of(plan_.regions, [&](const PaintRegion& region) { return std::ranges::any_of(region.layers, cuts); }))) {
            channels[ChannelType::Opacity] = core::Channel{core::ChannelFormat::L8, "", {}};
        }
        channels_ = channels;
        if (!Root(kBaseName)) {
            const std::vector<core::Layer>& roots = Roots();
            Fill(roots.empty() ? Top() : core::InsertPosition::Below(roots.back().uid), plan_.base);
        }
    }

    /// Paints `region` where the one of its name was, else above the regions before it.
    void Region(const PaintRegion& region) {
        const core::InsertPosition at = Taken(region.name, [&] { return AboveRegionsBefore(region.name); });
        const core::Id group = edit_.Insert(at, core::NodeType::GroupLayer, region.name);
        InsertDefaults(edit_, group, true);
        EditLayer(edit_, group).visible = !region.apart;
        if (region.id) Select(group, *region.id);
        core::InsertPosition next = core::InsertPosition::Inside(group, core::NodeStack::Substack);
        // What is added to a height counts only as far as there is one below it.
        if (std::ranges::any_of(region.layers, [](const PaintLayer& layer) { return layer.modes.contains(ChannelType::Height); })) {
            PaintLayer ground;
            ground.name = kGroundName;
            ground.writes = {{ChannelType::Height, 0.0}};
            next = core::InsertPosition::Above(Fill(next, ground));
        }
        for (const PaintLayer& layer : region.layers) next = core::InsertPosition::Above(Fill(next, layer));
    }

    void Glow(const PaintLayer& glow) {
        const core::Id uid = Fill(Taken(glow.name, [&] { return Top(); }), glow);
        EditLayer(edit_, uid).visible = !glow.apart;
    }

    /// Removes the layer of the marks and gives the layer its place is above: the highest region when there was none.
    core::Id UnderMarks() {
        const std::vector<core::Layer>& roots = Roots();
        const auto old = std::ranges::find(roots, kMarksName, &core::Layer::name);
        if (old != roots.end()) {
            const std::optional<core::Id> under = old + 1 == roots.end() ? std::nullopt : std::optional((old + 1)->uid);
            RemoveNode(edit_.project(), old->uid);
            if (under) return *under;
        }
        const auto region = std::ranges::find_if(roots, [&](const core::Layer& layer) {
            return layer.name == kBaseName || std::ranges::find(plan_.regions, layer.name, &PaintRegion::name) != plan_.regions.end();
        });
        return region->uid;
    }
    void Marks(core::Id under, const PaintLayer& marks) {
        channels_ = EditStack(edit_, stack_).channels;
        // What is added to a height counts only as far as there is one below it: the base gets the height 0, which it shows anyway.
        const core::Id base = *Root(kBaseName);
        core::Layer& ground = EditLayer(edit_, base);
        if (ground.fill && ground.fill->active_channels.insert(ChannelType::Height).second) {
            ground.fill->sources[ChannelType::Height].value = StoredUniformColour(edit_.project(), base, ChannelType::Height, {0.0, 0.0, 0.0}, "Raw");
        }
        Fill(core::InsertPosition::Above(under), marks);
    }

    [[nodiscard]] std::int64_t Layers() const { return layers_; }

private:
    /// Masks `group` by the colour `id` of the ID map.
    void Select(core::Id group, const Rgb& id) {
        EditLayer(edit_, group).mask = core::Mask{core::MaskBackground::Black, true, {}, {}, {}};
        const core::NodeType type = core::NodeType::ColorSelectionEffect;
        const core::Id selector = edit_.Insert(core::InsertPosition::Inside(group, core::NodeStack::Mask), type, DefaultName(type));
        evaluator::ColourSelection selection;
        std::array<double, 3> encoded{};  // a selection decodes its colour from sRGB before it meets the map (PRODUCTION.md section 2)
        for (std::size_t c = 0; c < 3; ++c) {
            const double v = id[c];
            encoded[c] = F32(v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055);
        }
        selection.colors = {encoded};
        selection.tolerance = plan_.tolerance;
        EditEffect(edit_, selector).color_selection = selection.Write();
    }

    const std::vector<core::Layer>& Roots() { return EditStack(edit_, stack_).root_layers; }
    core::InsertPosition Top() const { return core::InsertPosition::FromStack(stack_.texture_set, stack_.stack); }

    std::optional<core::Id> Root(const std::string& name) {
        const std::vector<core::Layer>& roots = Roots();
        const auto found = std::ranges::find(roots, name, &core::Layer::name);
        return found == roots.end() ? std::nullopt : std::optional(found->uid);
    }

    /// Removes the root layer `name` and gives its place; `otherwise()` when there is none.
    template <typename Otherwise>
    core::InsertPosition Taken(const std::string& name, const Otherwise& otherwise) {
        const std::vector<core::Layer>& roots = Roots();
        const auto old = std::ranges::find(roots, name, &core::Layer::name);
        if (old == roots.end()) return otherwise();
        core::InsertPosition at = Top();
        if (old + 1 != roots.end()) at = core::InsertPosition::Above((old + 1)->uid);
        else if (old != roots.begin()) at = core::InsertPosition::Below((old - 1)->uid);
        RemoveNode(edit_.project(), old->uid);
        return at;
    }

    core::InsertPosition AboveRegionsBefore(const std::string& name) {
        core::Id below = *Root(kBaseName);
        for (const PaintRegion& region : plan_.regions) {
            if (region.name == name) break;
            if (const std::optional<core::Id> uid = Root(region.name)) below = *uid;
        }
        return core::InsertPosition::Above(below);
    }

    std::string Imported(const std::string& path, const std::string& group) {
        const auto found = imported_.find(path);
        if (found != imported_.end()) return found->second;
        return imported_[path] = ImportResourceFile(edit_, store_, images_.at(path), group);
    }

    core::Id Fill(const core::InsertPosition& at, const PaintLayer& layer) {
        const core::Id uid = edit_.Insert(at, core::NodeType::FillLayer, layer.name);
        InsertDefaults(edit_, uid, true);
        bool image = false;
        for (const Write& write : layer.writes) {
            const bool emissive = write.channel == ChannelType::EmissionColor;
            const ChannelType channel = emissive && !channels_.contains(ChannelType::EmissionColor) ? ChannelType::Emissive : write.channel;
            if (!channels_.contains(channel)) {
                throw core::ValueError("'" + layer.name + "' writes " + std::string(core::ToString(channel)) + ", which the project lacks");
            }
            core::Source source;
            if (const auto* colour = std::get_if<Rgb>(&write.source)) {
                source.value = StoredUniformColour(edit_.project(), uid, channel, *colour, "sRGB");
            } else if (const auto* grey = std::get_if<double>(&write.source)) {
                source.value = StoredUniformColour(edit_.project(), uid, channel, {*grey, *grey, *grey}, "Raw");
            } else {
                image = true;
                const std::string sha256 = Imported(std::get<std::string>(write.source), plan_.name);
                const bool coloured = emissive || channel == ChannelType::BaseColor;
                source.value = core::BitmapSource{core::ResourceBinding{sha256, std::nullopt, {}}, coloured ? "sRGB" : "Raw", {}};
            }
            core::Layer& target = EditLayer(edit_, uid);
            target.fill->active_channels.insert(channel);
            target.fill->sources[channel] = std::move(source);
            target.blending[channel].opacity = F32(write.opacity);
            if (const auto mode = layer.modes.find(write.channel); mode != layer.modes.end()) target.blending[channel].mode = mode->second;
            if (layer.light) target.blending[channel].mode = core::BlendingMode::LinearDodge;
        }
        core::Projection& projection = EditLayer(edit_, uid).fill->projection;
        if (layer.tile_cm) {
            const double scale = F32(extent_cm_ / *layer.tile_cm);
            projection.mode = core::ProjectionMode::Triplanar;
            projection.uv.uv_transformation.scale = {scale, scale};
            projection.uv.uv_transformation.rotation = F32(layer.rotation);
        } else if (image) {
            projection.mode = core::ProjectionMode::UV;
        }
        if (layer.own_mask) InsertSmartMask(edit_, uid, *layer.own_mask);
        if (layer.mask_image) {
            const std::string sha256 = Imported(*layer.mask_image, plan_.name);
            core::Mask mask = ImageMask(edit_, images_.at(*layer.mask_image).entry, sha256);
            EditLayer(edit_, uid).mask = std::move(mask);
        }
        ++layers_;
        return uid;
    }

    core::Edit& edit_;
    store::ProjectStore& store_;
    const PaintPlan& plan_;
    const std::map<std::string, ResourceFile>& images_;
    StackHandle stack_;
    double extent_cm_;
    std::map<ChannelType, core::Channel> channels_;
    std::map<std::string, std::string> imported_;  ///< SHA-256 by path
    std::int64_t layers_ = 0;
};

// ── The maps ────────────────────────────────────────────────────────────────────────────────────

constexpr const char* kPaintedHeight = "PaintedHeight";

const char* NormalMap(bool opengl) { return opengl ? "Normal_OpenGL" : "Normal_DirectX"; }

/// BaseColor, Normal, ORM, AO and Emissive, 8-bit PNG, the islands padded: the maps a game asset is delivered with.
/// With `height` also the painted height, 16 bits.
json::Object MapsConfig(bool opengl, const std::vector<std::string>& sets, const fs::path& folder, int size, bool height) {
    const auto channel = [](const char* to, const char* type, const char* map, const char* from) {
        return json::Object{{"destChannel", to}, {"srcChannel", from}, {"srcMapType", type}, {"srcMapName", map}};
    };
    const auto colour = [&](const char* type, const char* map) {
        return json::Array{channel("R", type, map, "R"), channel("G", type, map, "G"), channel("B", type, map, "B")};
    };
    const auto map = [](const char* name, json::Array channels) {
        return json::Object{{"fileName", std::string("$textureSet_") + name}, {"channels", std::move(channels)}};
    };
    json::Array maps{map("BaseColor", colour("documentMap", "baseColor")), map("Normal", colour("virtualMap", NormalMap(opengl))),
                     map("ORM", {channel("R", "meshMap", "ambient_occlusion", "L"), channel("G", "documentMap", "specularRoughness", "L"),
                                 channel("B", "documentMap", "baseMetalness", "L")}),
                     map("AO", {channel("R", "meshMap", "ambient_occlusion", "L"), channel("G", "meshMap", "ambient_occlusion", "L"),
                                channel("B", "meshMap", "ambient_occlusion", "L")}),
                     map("Emissive", colour("documentMap", "emissive")),  // EmissionColor too (EXPORT.md)
                     map("Opacity", {channel("L", "documentMap", "opacity", "L")})};  // no file without the channel
    if (height) maps.push_back(map(kPaintedHeight, {channel("L", "documentMap", "height", "L")}));
    json::Array exported;
    for (const std::string& set : sets) exported.push_back(json::Object{{"rootPath", set}});
    const json::Object parameters{{"fileFormat", "png"},
                                  {"bitDepth", "8"},
                                  {"sizeLog2", static_cast<std::int64_t>(std::countr_zero(static_cast<unsigned>(size)))},
                                  {"paddingAlgorithm", "infinite"},
                                  {"dithering", false}};
    json::Array rules{json::Object{{"parameters", parameters}}};
    if (height) {
        rules.push_back(json::Object{{"filter", json::Object{{"outputMaps", json::Array{std::string("$textureSet_") + kPaintedHeight}}}},
                                     {"parameters", json::Object{{"bitDepth", "16"}}}});
    }
    return {{"exportShaderParams", false},
            {"exportPath", uv::Utf8(folder)},
            {"defaultExportPreset", "paint"},
            {"exportPresets", json::Array{json::Object{{"name", "paint"}, {"maps", std::move(maps)}}}},
            {"exportList", std::move(exported)},
            {"exportParameters", std::move(rules)}};
}

json::Object ExportMaps(const fs::path& project, const json::Object& config, const fs::path& folder, int size) {
    std::error_code ignored;
    fs::create_directories(folder, ignored);
    exporter::ProjectExportRequest request;
    request.project = project;
    request.config = json::WriteCanonical(config);
    request.identity = {kAppVersion, std::string("uzpainter-") + UZP_BUILD_MODE};
    const auto published = exporter::ExportProject(request);
    if (!published) throw ApiError("RuntimeError", published.error().reason);
    const auto copied = exporter::CopyFixedNames(folder, folder);
    if (!copied) throw ApiError("RuntimeError", copied.error().reason);
    json::Array files;
    for (const exporter::WrittenFile& file : published->files) files.push_back(file.relativePath);
    return {{"folder", uv::Utf8(folder)}, {"generation", published->generation}, {"size", size}, {"files", std::move(files)}};
}

/// Writes `<set>_Height.png` of `folder`, 16 bits: the baked height and the painted one in centimetres, one over the other.
/// White is the sum of both whites and black that of both blacks, whatever the maps hold, so that the sets of one model
/// agree at their borders. Returns {file, depth_cm, sha256}.
json::Object WriteHeight(const HeightMap& map, const std::string& set, const fs::path& folder, int size) {
    const auto side = static_cast<std::uint32_t>(size);
    const double depth = map.baked_cm + map.painted_cm;
    std::vector<double> sum(std::size_t{side} * side, 0.0);
    const auto add = [&](const mesh::ImageRgba16& image, double share) {
        // A larger map gives the mean of the texels of each of ours, a smaller one what lies between its texels.
        const std::uint32_t steps = std::max(1u, image.width / side);
        evaluator::ForEachRange(side, [&](std::size_t first, std::size_t last) {
            for (std::size_t row = first; row < last; ++row) {
                for (std::size_t column = 0; column < side; ++column) {
                    double mean = 0.0;
                    for (std::uint32_t y = 0; y < steps; ++y) {
                        for (std::uint32_t x = 0; x < steps; ++x) {
                            mean += surface::At(image, surface::MapKind::data, (static_cast<double>(column) + (x + 0.5) / steps) / side,
                                                1.0 - (static_cast<double>(row) + (y + 0.5) / steps) / side)[0];
                        }
                    }
                    sum[row * side + column] += share * mean / (steps * steps);
                }
            }
        });
    };
    if (!map.baked.empty()) add(mesh::DecodePng(uv::ReadFile(map.baked)), map.baked_cm / depth);
    if (map.painted_cm > 0.0) {
        const fs::path painted = folder / uv::FromUtf8(set + "_" + kPaintedHeight + ".png");
        if (fs::exists(painted)) {
            add(mesh::DecodePng(uv::ReadFile(painted)), map.painted_cm / depth);
        } else {  // nothing of the set has a height: the middle
            for (double& value : sum) value += 0.5 * map.painted_cm / depth;
        }
    }
    exporter::PngImage image{side, side, 1, 16, std::vector<std::uint16_t>(sum.size())};
    for (std::size_t t = 0; t < sum.size(); ++t) image.samples[t] = static_cast<std::uint16_t>(std::lround(65535.0 * std::clamp(sum[t], 0.0, 1.0)));
    const std::string bytes = exporter::EncodePngInBlocks(image), name = set + "_Height.png";
    uv::WriteFile(folder / uv::FromUtf8(name), bytes);
    return {{"file", name}, {"depth_cm", std::round(1e4 * depth) / 1e4}, {"sha256", core::Sha256Hex(bytes)}};
}

/// The side of a PNG image.
std::uint32_t WidthOfPng(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::array<unsigned char, 20> head{};  // the signature, the first chunk's length and name, its width
    in.read(reinterpret_cast<char*>(head.data()), head.size());
    return in ? std::uint32_t{head[16]} << 24 | std::uint32_t{head[17]} << 16 | std::uint32_t{head[18]} << 8 | head[19] : 0;
}

/// The files of the newest publication in `folder` before `generation` whose maps have this size and normal format.
std::optional<fs::path> EarlierMaps(const fs::path& folder, const std::string& generation, int size, bool opengl) {
    const std::string normal = NormalMap(opengl);
    std::vector<fs::path> found;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder / "generations")) {
        const fs::path receipt = entry.path() / "receipt.json";
        if (entry.path().filename().string() < generation && fs::exists(receipt) && uv::ReadFile(receipt).contains(normal)) found.push_back(entry.path() / "files");
    }
    std::ranges::sort(found, std::greater{});
    for (const fs::path& files : found) {
        if (!fs::is_directory(files)) continue;
        for (const fs::directory_entry& entry : fs::directory_iterator(files)) {
            if (entry.path().extension() != ".png") continue;
            if (WidthOfPng(entry.path()) == static_cast<std::uint32_t>(size)) return files;
            break;
        }
    }
    return std::nullopt;
}

// ── The project ─────────────────────────────────────────────────────────────────────────────────

/// How much of a region's own material is seen where no mask lies: 1 less what every layer over the whole region
/// hides of the images below it. Empty for a region without such images.
json::Object MaterialLeft(const PaintRegion& region) {
    json::Object left;
    for (const auto& [name, channel] : {std::pair{"BaseColor", ChannelType::BaseColor}, std::pair{"Roughness", ChannelType::SpecularRoughness}}) {
        std::optional<double> seen;
        for (const PaintLayer& layer : region.layers) {
            if (layer.own_mask || layer.mask_image) continue;
            for (const Write& write : layer.writes) {
                if (write.channel != channel) continue;
                const bool image = std::holds_alternative<std::string>(write.source);
                if (image) seen = seen.value_or(0.0) * (1.0 - write.opacity) + write.opacity;
                else if (seen) *seen *= 1.0 - write.opacity;
            }
        }
        if (seen) left[name] = std::round(*seen * 1000.0) / 1000.0;
    }
    return left;
}

/// Closes the session's project at the end of a scope.
struct Closing {
    Closing() = default;
    Closing(const Closing&) = delete;
    Closing& operator=(const Closing&) = delete;
    ~Closing() {
        try {
            Session::Get().Close();
        } catch (const std::exception&) {  // The process ends: nothing is left to do with it.
        }
    }
};

const core::TextureSet& SetOf(const core::Project& project, const PaintPlan& plan) {
    if (!plan.texture_set && project.texture_sets.size() == 1) return project.texture_sets.front();
    std::string names;
    for (const core::TextureSet& set : project.texture_sets) {
        if (plan.texture_set == set.name) return set;
        names += (names.empty() ? "" : ", ") + set.name;
    }
    throw core::ValueError((plan.texture_set ? "the mesh has no texture set '" + *plan.texture_set + "'" : std::string("'texture_set' must name one")) + ": it has " + names);
}

/// The mesh of `plan`, as large as it says, and the place of the texture set `set` in its materials.
std::pair<surface::Surface, std::int32_t> MeshOf(const PaintPlan& plan, const std::string& set) {
    surface::Surface mesh = surface::ReadSurface(plan.mesh, std::nullopt);
    if (plan.extent_cm) {
        uv::Vec3 low = mesh.points.front(), high = low;
        for (const uv::Vec3& p : mesh.points) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        const double scale = *plan.extent_cm / std::max({high.x - low.x, high.y - low.y, high.z - low.z});
        for (uv::Vec3& p : mesh.points) p = p * scale;
    }
    const std::int32_t material = surface::MaterialIndex(mesh, mesh.materials.size() == 1 ? std::nullopt : std::optional(set));
    return {std::move(mesh), material};
}

/// The texels of a sheet of `size` that have the colour `id` in the ID map, as the selection of a region finds them.
surface::Ground GroundOf(const mesh::ImageRgba16& ids, const Rgb& id, double tolerance, std::uint32_t size) {
    surface::Ground out(std::size_t{size} * size);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t column = 0; column < size; ++column) {
            const std::size_t from = (2 * row + 1) * ids.height / (2 * size) * ids.width + (2 * column + 1) * ids.width / (2 * size);
            double off = 0.0;
            for (std::size_t c = 0; c < 3; ++c) off = std::max(off, std::abs(ids.rgba[4 * from + c] / 65535.0 - id[c]));
            out[row * size + column] = off <= tolerance ? 1 : 0;
        }
    }
    return out;
}

/// Lays the stamps that the layers read by `reader` use, and puts their images where those layers look for them.
/// Records the texels of each stamp in `report`.
void StampImages(const PaintPlan& plan, const std::string& set, Reader& reader, json::Object& report) {
    if (reader.stamp_uses.empty()) return;
    json::Array told;
    std::string problems;
    const auto [mesh, material] = MeshOf(plan, set);
    std::map<std::pair<std::string, std::optional<Rgb>>, std::vector<std::pair<std::string, StampUse>>> uses;
    for (const auto& [key, use] : reader.stamp_uses) uses[{use.stamp, use.id}].push_back({key, use});
    const auto size = static_cast<std::uint32_t>(plan.size);
    std::optional<mesh::ImageRgba16> ids;
    const auto rounded = [](double value, double to) { return std::round(to * value) / to; };
    for (const auto& [which, wanted] : uses) {
        const auto& [name, id] = which;
        const StampEntry& entry = reader.stamps.at(name);
        try {
            surface::StampSheet sheet;
            const auto tell = [&](std::size_t texels, json::Object more) {
                more["stamp"] = name;
                if (!entry.sha256.IsNull()) more["sha256"] = entry.sha256;
                more["texels"] = static_cast<std::int64_t>(texels), more["texel_mm"] = rounded(sheet.texel_mm, 1e3);
                told.push_back(std::move(more));
            };
            if (id && !ids) ids = mesh::DecodePng(reader.images.at(plan.mesh_maps.at(core::MeshMapUsage::ID)).bytes);
            const surface::Ground ground = id ? GroundOf(*ids, *id, plan.tolerance, size) : surface::Ground{};
            if (entry.line && entry.line->brush) {
                surface::Line line = *entry.line;
                if (entry.fill) line.ways = surface::WaysFrom(mesh, material, surface::Scatter(mesh, material, ground, *entry.pattern, *entry.apart_mm, size), *entry.fill);
                surface::LineSheet laid = surface::LayLine(mesh, material, line, size);
                sheet = std::move(laid.sheet);
                const auto strokes = std::ranges::count_if(sheet.texels, [](std::size_t texels) { return texels > 0; });
                if (strokes == 0) throw surface::SurfaceError(line.name + ": no stroke fits there");
                tell(std::accumulate(sheet.texels.begin(), sheet.texels.end(), std::size_t{0}),
                     {{"strokes", static_cast<std::int64_t>(strokes)}, {"length_cm", rounded(laid.length_cm, 10.0)}, {"placed", static_cast<std::int64_t>(laid.placed)}});
            } else if (entry.line) {
                surface::LineSheet laid = surface::LayLine(mesh, material, *entry.line, size);
                sheet = std::move(laid.sheet);
                json::Object more{{"lines", static_cast<std::int64_t>(entry.line->ways.size())}, {"length_cm", rounded(laid.length_cm, 10.0)}};
                if (!entry.sha256.IsNull()) more["placed"] = static_cast<std::int64_t>(laid.placed);
                tell(std::accumulate(sheet.texels.begin(), sheet.texels.end(), std::size_t{0}), std::move(more));
            } else if (!entry.pattern) {
                sheet = surface::LayStamps(mesh, material, entry.single, size);
                for (const std::size_t texels : sheet.texels) tell(texels, {});
            } else {
                if (entry.apart_mm) {
                    const std::vector<surface::Stamp> places = surface::Scatter(mesh, material, ground, *entry.pattern, *entry.apart_mm, size);
                    sheet = surface::LayStamps(mesh, material, places, size, entry.pattern->overlap);
                    tell(std::accumulate(sheet.texels.begin(), sheet.texels.end(), std::size_t{0}), {{"placed", static_cast<std::int64_t>(places.size())}});
                } else {
                    surface::PatternSheet laid = surface::LayPattern(mesh, material, ground, *entry.pattern, size);
                    sheet = std::move(laid.sheet);
                    json::Object more{{"parts", static_cast<std::int64_t>(laid.parts)}, {"stretch", rounded(laid.stretch, 1e3)}, {"seams_cm", rounded(laid.seams_cm, 10.0)}};
                    if (entry.pattern->step_mm) more["placed"] = static_cast<std::int64_t>(laid.placed);
                    tell(sheet.texels.front(), std::move(more));
                }
            }
            for (const auto& [key, use] : wanted) {
                const std::string file = "stamp_" + name + (use.mask ? "_mask" : "_relief");
                reader.images[key] = ResourceFile{use.mask ? sheet.MaskPng(use.mask->first, use.mask->second, use.chance ? &*use.chance : nullptr) : sheet.ReliefPng(), "TEXTURE", "image/png",
                                                  plan.name + " " + key.substr(1), "generated", file + ".png"};
            }
        } catch (const surface::SurfaceError& error) {
            problems += std::string("\n") + error.what();
        }
    }
    if (!problems.empty()) throw core::ValueError("the stamps cannot be laid" + problems);
    report["stamps"] = std::move(told);
}

/// The marks of `plan` over the paint of the layer `under` and all below it, as a layer whose images go in `images`.
/// Records the texels of each mark in `report`.
PaintLayer MarksOver(const PaintPlan& plan, const StackHandle& handle, core::Id under, std::map<std::string, ResourceFile>& images, json::Object& report) {
    DiagnosticRun run;
    core::Project project = *run.snapshot().project;
    core::TextureSet& set = *std::ranges::find(project.texture_sets, handle.texture_set, &core::TextureSet::id);
    core::Stack& stack = *std::ranges::find(set.stacks, handle.stack, &core::Stack::id);
    stack.root_layers.erase(stack.root_layers.begin(), std::ranges::find(stack.root_layers, under, &core::Layer::uid));

    surface::MarkedPaint paint;
    paint.size = static_cast<std::uint32_t>(plan.size);
    const std::size_t texels = std::size_t{paint.size} * paint.size;
    // The composite over nothing: its values are not multiplied by the coverage yet.
    const auto read = [&](ChannelType channel, const auto& put) {
        if (!stack.channels.contains(channel)) throw core::ValueError("the marks need the channel " + std::string(core::ToString(channel)) + ", which the project lacks");
        const evaluator::DiagnosticMap map = run.LayersAlone(project, set.id, stack.id, channel);
        for (std::size_t t = 0; t < texels; ++t) {
            const float* const values = &map.values[t * map.components];
            put(t, values, values[map.components - 1]);
        }
    };
    paint.colour.resize(texels), paint.rough.resize(texels), paint.height.resize(texels);
    read(ChannelType::BaseColor, [&](std::size_t t, const float* v, float alpha) { paint.colour[t] = {v[0] * alpha, v[1] * alpha, v[2] * alpha}; });
    read(ChannelType::SpecularRoughness, [&](std::size_t t, const float* v, float alpha) { paint.rough[t] = v[0] * alpha; });
    read(ChannelType::Height, [&](std::size_t t, const float* v, float alpha) { paint.height[t] = v[0] * alpha; });

    surface::MarksLayer laid;
    try {
        const auto [mesh, material] = MeshOf(plan, set.name);
        laid = surface::LayMarks(mesh, material, *plan.marks, std::move(paint));
    } catch (const surface::SurfaceError& error) {
        throw core::ValueError(std::string("the marks cannot be laid\n") + error.what());
    }
    PaintLayer layer;
    layer.name = kMarksName;
    const auto image = [&](const char* part, std::string bytes) {
        const std::string key = std::string("|marks ") + part;  // no file has this name
        images[key] = ResourceFile{std::move(bytes), "TEXTURE", "image/png", plan.name + " marks " + part, "generated", std::string("marks_") + part + ".png"};
        return key;
    };
    layer.writes = {{ChannelType::BaseColor, image("colour", std::move(laid.colour))},
                    {ChannelType::SpecularRoughness, image("rough", std::move(laid.rough))},
                    {ChannelType::Height, image("height", std::move(laid.height))}};
    layer.modes[ChannelType::Height] = core::BlendingMode::SignedAddition;
    layer.mask_image = image("mask", std::move(laid.mask));
    json::Array told;
    for (std::size_t i = 0; i < plan.marks->size(); ++i) {
        told.push_back(json::Object{{"mark", (*plan.marks)[i].name}, {"texels", static_cast<std::int64_t>(laid.texels[i])}});
    }
    report["marks"] = std::move(told);
    return layer;
}

}  // namespace

json::Object Paint(const PaintRequest& request) {
    Reader reader;
    reader.folder = fs::absolute(request.plan).parent_path();
    const json::Value document = reader.OverCommon(json::Parse(uv::ReadFile(request.plan)));
    const PaintPlan plan = reader.PlanAt(document, request.only);
    if (!plan.mesh.empty() && !fs::is_regular_file(plan.mesh)) reader.Problem("mesh", "no file " + uv::Utf8(plan.mesh));
    if (request.size && !IsSide(*request.size)) reader.Problem("--size", "must be a power of two from 128 to 8192");
    reader.Finish("the paint plan cannot be used");

    const fs::path file = fs::absolute(request.project);
    const bool fresh = !fs::exists(file);
    Session& session = Session::Get();
    json::Object report{{"schema", "uzpainter/paint-report/1"}, {"project", uv::Utf8(file)}, {"created", fresh}};
    std::string set_name;
    StackHandle stack{};
    {
        if (fresh) {
            CreateSettings settings;
            settings.normal_map_format = plan.normal_format;
            settings.tangent_space = core::TangentSpace::PerFragment;
            settings.default_texture_resolution = plan.size;
            settings.import_cameras = false;
            settings.evaluator_profile = std::string(evaluator::kProfileProduction);
            session.Create(plan.mesh, settings);
        } else {
            session.Open(file);
        }
        const Closing closing;
        const std::shared_ptr<OpenProject> open = session.Current();
        const std::shared_ptr<const core::Project> project = session.ReadProjectOf(open);
        if (project->versions.evaluator_profile != evaluator::kProfileProduction) {
            throw core::ValueError(uv::Utf8(file) + " is a project of the profile " + project->versions.evaluator_profile + ": a paint plan needs " +
                                   std::string(evaluator::kProfileProduction));
        }
        if (!project->mesh || project->mesh->resource != core::Sha256Hex(uv::ReadFile(plan.mesh))) {
            throw core::ValueError(uv::Utf8(file) + " was made from another mesh than " + uv::Utf8(plan.mesh) + ": paint a new project");
        }
        if (project->settings.normal_map_format != plan.normal_format) {
            throw core::ValueError(uv::Utf8(file) + " reads " + std::string(core::ToString(project->settings.normal_map_format)) + " normal maps, not the plan's");
        }
        const core::TextureSet& set = SetOf(*project, plan);
        stack = StackHandle{set.id, set.stacks.front().id};
        set_name = set.name;
        const double extent = plan.extent_cm ? *plan.extent_cm : ExtentCm(*project, *open->store);
        json::Object arguments{{"plan", document}};
        if (!request.only.empty()) {
            json::Array only;
            for (const std::string& name : request.only) only.push_back(name);
            arguments["only"] = std::move(only);
        }
        StampImages(plan, set_name, reader, report);
        json::Array painted;
        json::Object material;
        std::int64_t layers = 0;
        core::Id under_marks{};
        session.Mutate("layerstack.paint_plan", std::move(arguments), [&](core::Edit& edit) {
            Painter painter(edit, *open->store, plan, reader.images, stack, extent);
            painter.Setup(fresh);
            for (const PaintRegion& region : plan.regions) {
                if (!Reader::Painted(request.only, region.name)) continue;
                painter.Region(region);
                painted.push_back(region.name);
                if (json::Object left = MaterialLeft(region); !left.empty()) material[region.name] = std::move(left);
            }
            for (const PaintLayer& glow : plan.glow) {
                if (!Reader::Painted(request.only, glow.name)) continue;
                painter.Glow(glow);
                painted.push_back(glow.name);
            }
            if (plan.marks) under_marks = painter.UnderMarks();
            layers = painter.Layers();
        });
        if (plan.marks && !plan.marks->empty()) {
            // They hold a picture of the paint under them, so they are laid again with every repaint.
            const PaintLayer marks = MarksOver(plan, stack, under_marks, reader.images, report);
            session.Mutate("layerstack.paint_plan", json::Object{{"plan", document}, {"marks", true}}, [&](core::Edit& edit) {
                Painter painter(edit, *open->store, plan, reader.images, stack, extent);
                painter.Marks(under_marks, marks);
                layers += painter.Layers();
            });
        }
        if (fresh) session.SaveAs(file, store::SaveMode::full);
        else session.Save(store::SaveMode::incremental);

        std::set<std::string> named{kBaseName};
        if (plan.marks) named.insert(kMarksName);
        for (const PaintRegion& region : plan.regions) named.insert(region.name);
        for (const PaintLayer& glow : plan.glow) named.insert(glow.name);
        json::Array kept;
        const std::shared_ptr<const core::Project> after = session.ReadProjectOf(open);
        const core::Stack& result = ResolveStack(*after, stack);
        for (const core::Layer& layer : result.root_layers) {
            if (!named.contains(layer.name)) kept.push_back(layer.name);
        }
        report["painted"] = std::move(painted);
        report["layers"] = layers;
        if (!material.empty()) report["material_left"] = std::move(material);
        report["kept"] = std::move(kept);
    }
    if (request.maps) {
        const int size = request.size.value_or(plan.size);
        const fs::path folder = fs::absolute(*request.maps);
        const core::NormalMapFormat format = request.normal.value_or(plan.normal_format);
        const bool opengl = format == core::NormalMapFormat::OpenGL;
        const bool painted_height = plan.height && plan.height->painted_cm > 0.0;
        report["maps"] = ExportMaps(file, MapsConfig(opengl, {set_name}, folder, size, painted_height), folder, size);
        if (plan.height) report["height"] = WriteHeight(*plan.height, set_name, folder, size);
        const std::string generation = std::get<std::string>(std::get<json::Object>(report["maps"].data).at("generation").data);
        if (const std::optional<fs::path> earlier = EarlierMaps(folder, generation, size, opengl)) {
            std::vector<review::Region> regions;
            const auto code = [](double c) { return static_cast<std::uint8_t>(std::lround(c * 255.0)); };
            for (const PaintRegion& region : plan.regions) {
                if (!region.apart) regions.push_back({region.name, {code((*region.id)[0]), code((*region.id)[1]), code((*region.id)[2])}});
            }
            session.Open(file);
            const Closing closing;
            report["changed"] = CompareFolders(*earlier, folder / "generations" / generation / "files", regions);
        }
        LayerMapsRequest apart{stack.texture_set, stack.stack, {}, format, folder / "apart", size};
        for (const PaintRegion& region : plan.regions) {
            if (region.apart && Reader::Painted(request.only, region.name)) apart.layers.push_back(region.name);
        }
        for (const PaintLayer& glow : plan.glow) {
            if (glow.apart && Reader::Painted(request.only, glow.name)) apart.layers.push_back(glow.name);
        }
        if (!apart.layers.empty()) {
            session.Open(file);
            const Closing closing;
            report["apart"] = ExportLayerMaps(apart);
        }
    }
    return report;
}

bool IsSide(int side) { return IsSide(static_cast<double>(side)); }

json::Object ExportGameMaps(const fs::path& project, const std::vector<std::string>& sets, bool opengl, const fs::path& folder, int size) {
    return ExportMaps(project, MapsConfig(opengl, sets, folder, size, false), folder, size);
}

}  // namespace uzp::python
