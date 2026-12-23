#include "python/palette.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

#include "evaluator/parallel.h"
#include "export/png_writer.h"
#include "mesh/mask_image.h"
#include "python/errors.h"
#include "uv/files.h"
#include "uzp_core/document/nodes.h"
#include "uzp_core/types/errors.h"

namespace uzp::python {

namespace {

namespace json = core::json;
using core::ChannelType;

constexpr double kFullChroma = 0.32;  // the largest OKLab chroma of an sRGB colour, rounded down

const json::Value* Member(const json::Object& object, const std::string& key) {
    const auto found = object.find(key);
    return found == object.end() || found->second.IsNull() ? nullptr : &found->second;
}

double Real(const json::Value& value) {
    return value.IsInt() ? static_cast<double>(std::get<std::int64_t>(value.data)) : std::get<double>(value.data);
}

// ── Colours ─────────────────────────────────────────────────────────────────────────────────────

double Decoded(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }
double Encoded(double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055; }

/// Lightness, a and b of an sRGB colour in OKLab (Björn Ottosson, 2020; public domain).
std::array<double, 3> ToOklab(const Rgb& colour) {
    const double r = Decoded(colour[0]), g = Decoded(colour[1]), b = Decoded(colour[2]);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
}
Rgb FromOklab(const std::array<double, 3>& lab) {
    const auto cube = [](double v) { return v * v * v; };
    const double l = cube(lab[0] + 0.3963377774 * lab[1] + 0.2158037573 * lab[2]);
    const double m = cube(lab[0] - 0.1055613458 * lab[1] - 0.0638541728 * lab[2]);
    const double s = cube(lab[0] - 0.0894841775 * lab[1] - 1.2914855480 * lab[2]);
    const Rgb linear{4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s, -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
                     -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s};
    Rgb out{};
    for (std::size_t i = 0; i < 3; ++i) out[i] = std::clamp(Encoded(std::max(linear[i], 0.0)), 0.0, 1.0);
    return out;
}

Rgb Shifted(const PaletteShift& shift, const Rgb& colour) {
    const auto [l, a, b] = ToOklab(colour);
    const double turn = shift.hue * std::numbers::pi / 180.0, cosine = std::cos(turn) * shift.chroma, sine = std::sin(turn) * shift.chroma;
    return FromOklab({std::clamp(l * shift.lightness, 0.0, 1.0), a * cosine - b * sine, a * sine + b * cosine});
}

Rgb Ramped(const PaletteRamp& ramp, const Rgb& colour) {
    const auto [l, a, b] = ToOklab(colour);
    const double at = ramp.by_chroma ? std::hypot(a, b) / kFullChroma : l;
    const auto& stops = ramp.stops;
    if (at <= stops.front().first) return stops.front().second;
    for (std::size_t i = 1; i < stops.size(); ++i) {
        if (at > stops[i].first) continue;
        const double t = (at - stops[i - 1].first) / (stops[i].first - stops[i - 1].first);
        Rgb out{};
        for (std::size_t c = 0; c < 3; ++c) out[c] = std::lerp(stops[i - 1].second[c], stops[i].second[c], t);
        return out;
    }
    return stops.back().second;
}

/// The image `bytes` with `rule` on every texel, at its own depth and with its own opacity.
std::string RecolouredPng(const PaletteRule& rule, const std::string& bytes, bool encoded) {
    const mesh::ImageRgba16 image = mesh::DecodePng(bytes);
    const bool deep = image.bit_depth == 16;
    const double most = deep ? 65535.0 : 255.0;
    exporter::PngImage out{image.width, image.height, image.color_type == 4 || image.color_type == 6 ? 4u : 3u, deep ? 16u : 8u, {}};
    const std::size_t texels = std::size_t{image.width} * image.height;
    out.samples.resize(texels * out.channels);
    evaluator::ForEachRange(texels, [&](std::size_t first, std::size_t last) {
        std::array<std::uint16_t, 3> seen{};
        Rgb made{};
        for (std::size_t t = first; t < last; ++t) {
            const std::array<std::uint16_t, 3> texel{image.rgba[4 * t], image.rgba[4 * t + 1], image.rgba[4 * t + 2]};
            if (t == first || texel != seen) {
                Rgb colour{texel[0] / 65535.0, texel[1] / 65535.0, texel[2] / 65535.0};
                if (!encoded) for (double& v : colour) v = Encoded(v);
                made = Recoloured(rule, colour);
                if (!encoded) for (double& v : made) v = Decoded(v);
                seen = texel;
            }
            for (std::size_t c = 0; c < 3; ++c) out.samples[t * out.channels + c] = static_cast<std::uint16_t>(std::lround(made[c] * most));
            if (out.channels == 4) out.samples[t * 4 + 3] = static_cast<std::uint16_t>(deep ? image.rgba[4 * t + 3] : image.rgba[4 * t + 3] / 257);
        }
    });
    return exporter::EncodePng(out);
}

// ── The file ────────────────────────────────────────────────────────────────────────────────────

struct Entry {
    std::optional<PaletteRule> color, emissive;
    std::string color_text, emissive_text;  ///< the rules as written, by which images are made once
    std::optional<double> opacity;
    std::map<std::string, double> opacities;
    std::optional<bool> visible;
};
struct Scope {
    std::optional<PaletteShift> shift;
    std::string shift_text;
    std::map<std::string, Scope> groups;
    std::map<std::string, Entry> layers;
};

/// Reads a palette, keeping what is wrong with it.
struct Reader {
    std::filesystem::path folder;
    std::vector<std::string> problems;

    void Problem(const std::string& where, const std::string& what) { problems.push_back(where + ": " + what); }

    const json::Object* ObjectAt(const json::Value& value, const std::string& where, std::initializer_list<std::string_view> known) {
        if (!value.IsObject()) {
            Problem(where, "must be an object");
            return nullptr;
        }
        const json::Object& object = std::get<json::Object>(value.data);
        for (const auto& [key, ignored] : object) {
            if (known.size() != 0 && std::ranges::find(known, key) == known.end()) Problem(where, "unknown key '" + key + "'");
        }
        return &object;
    }

    std::optional<double> NumberAt(const json::Value& value, const std::string& where, int least, int greatest) {
        const double number = value.IsNumber() ? Real(value) : std::nan("");
        if (!(number >= least && number <= greatest)) {
            Problem(where, "must be a number from " + std::to_string(least) + " to " + std::to_string(greatest));
            return std::nullopt;
        }
        return number;
    }

    std::optional<Rgb> ColourAt(const json::Value& value, const std::string& where) {
        Rgb out{};
        if (value.IsString()) {
            const std::string& text = std::get<std::string>(value.data);
            const bool hex = text.size() == 7 && text[0] == '#' && std::all_of(text.begin() + 1, text.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
            if (hex) {
                for (std::size_t i = 0; i < 3; ++i) out[i] = std::stoi(text.substr(1 + 2 * i, 2), nullptr, 16) / 255.0;
                return out;
            }
        } else if (value.IsArray() && std::get<json::Array>(value.data).size() == 3) {
            const json::Array& codes = std::get<json::Array>(value.data);
            bool good = true;
            for (std::size_t i = 0; i < 3; ++i) {
                const double code = codes[i].IsNumber() ? Real(codes[i]) : -1.0;
                good = good && code >= 0.0 && code <= 255.0;
                out[i] = code / 255.0;
            }
            if (good) return out;
        }
        Problem(where, "a colour is \"#RRGGBB\" or three codes from 0 to 255");
        return std::nullopt;
    }

    std::optional<PaletteShift> ShiftAt(const json::Value& value, const std::string& where) {
        const json::Object* object = ObjectAt(value, where, {"hue", "chroma", "lightness"});
        if (!object) return std::nullopt;
        PaletteShift out;
        const auto read = [&](const char* key, int least, int greatest, double& into) {
            if (const json::Value* given = Member(*object, key)) into = NumberAt(*given, where + "." + key, least, greatest).value_or(into);
        };
        read("hue", -360, 360, out.hue);
        read("chroma", 0, 10, out.chroma);
        read("lightness", 0, 10, out.lightness);
        return out;
    }

    std::optional<PaletteRamp> RampAt(const json::Object& object, const std::string& where) {
        PaletteRamp out;
        if (const json::Value* by = Member(object, "by")) {
            const std::string text = by->IsString() ? std::get<std::string>(by->data) : "";
            if (text != "lightness" && text != "chroma") Problem(where, "by is \"lightness\" or \"chroma\"");
            out.by_chroma = text == "chroma";
        }
        const json::Value& stops = object.at("ramp");
        if (!stops.IsArray() || std::get<json::Array>(stops.data).size() < 2) {
            Problem(where, "a ramp is a list of two stops or more, [[0, \"#000000\"], [1, \"#38F06E\"]]");
            return std::nullopt;
        }
        for (const json::Value& stop : std::get<json::Array>(stops.data)) {
            if (!stop.IsArray() || std::get<json::Array>(stop.data).size() != 2) {
                Problem(where, "a stop of a ramp is [position, colour]");
                return std::nullopt;
            }
            const json::Array& pair = std::get<json::Array>(stop.data);
            const auto at = NumberAt(pair[0], where, 0, 1);
            const auto colour = ColourAt(pair[1], where);
            if (!at || !colour) return std::nullopt;
            if (!out.stops.empty() && *at <= out.stops.back().first) {
                Problem(where, "the positions of a ramp rise");
                return std::nullopt;
            }
            out.stops.emplace_back(*at, *colour);
        }
        return out;
    }

    std::optional<PaletteRule> RuleAt(const json::Value& value, const std::string& where) {
        if (!value.IsObject()) {
            const auto colour = ColourAt(value, where);
            return colour ? std::optional<PaletteRule>(*colour) : std::nullopt;
        }
        const json::Object* object = ObjectAt(value, where, {"shift", "ramp", "by", "image"});
        const bool shift = object->contains("shift"), ramp = object->contains("ramp"), image = object->contains("image");
        if (int{shift} + int{ramp} + int{image} != 1) {
            Problem(where, "takes a colour, or one of shift, ramp and image");
            return std::nullopt;
        }
        if (shift) {
            const auto read = ShiftAt(object->at("shift"), where + ".shift");
            return read ? std::optional<PaletteRule>(*read) : std::nullopt;
        }
        if (ramp) {
            auto read = RampAt(*object, where);
            return read ? std::optional<PaletteRule>(std::move(*read)) : std::nullopt;
        }
        const json::Value& file = object->at("image");
        if (!file.IsString()) {
            Problem(where, "image is the path of a PNG file");
            return std::nullopt;
        }
        try {
            const std::filesystem::path path = folder / uv::FromUtf8(std::get<std::string>(file.data));
            return PaletteImage{ReadResourceFile(uv::Utf8(path), ResourceUsage::TEXTURE, std::nullopt)};
        } catch (const std::exception& error) {
            Problem(where, error.what());
            return std::nullopt;
        }
    }

    Entry EntryAt(const json::Value& value, const std::string& where) {
        Entry out;
        const json::Object* object = ObjectAt(value, where, {"color", "emissive", "opacity", "visible"});
        if (!object) return out;
        const auto rule = [&](const char* key, std::optional<PaletteRule>& into, std::string& text) {
            if (const json::Value* given = Member(*object, key)) {
                into = RuleAt(*given, where + "." + key);
                text = json::WriteCanonical(*given);
            }
        };
        rule("color", out.color, out.color_text);
        rule("emissive", out.emissive, out.emissive_text);
        if (const json::Value* opacity = Member(*object, "opacity")) {
            if (opacity->IsObject()) {
                for (const auto& [channel, given] : std::get<json::Object>(opacity->data)) {
                    if (const auto number = NumberAt(given, where + ".opacity." + channel, 0, 1)) out.opacities[channel] = *number;
                }
            } else {
                out.opacity = NumberAt(*opacity, where + ".opacity", 0, 1);
            }
        }
        if (const json::Value* visible = Member(*object, "visible")) {
            if (visible->IsBool()) out.visible = std::get<bool>(visible->data);
            else Problem(where + ".visible", "must be true or false");
        }
        return out;
    }

    Scope ScopeAt(const json::Object& object, const std::string& where) {
        Scope out;
        const auto within = [&where](const std::string& name) { return where.empty() ? name : where + "/" + name; };
        if (const json::Value* shift = Member(object, "shift")) {
            out.shift = ShiftAt(*shift, within("shift"));
            out.shift_text = json::WriteCanonical(json::Object{{"shift", *shift}});
        }
        if (const json::Value* groups = Member(object, "groups")) {
            if (const json::Object* named = ObjectAt(*groups, within("groups"), {})) {
                for (const auto& [name, scope] : *named) {
                    if (const json::Object* inner = ObjectAt(scope, within(name), {"shift", "groups", "layers"})) out.groups[name] = ScopeAt(*inner, within(name));
                }
            }
        }
        if (const json::Value* layers = Member(object, "layers")) {
            if (const json::Object* named = ObjectAt(*layers, within("layers"), {})) {
                for (const auto& [name, entry] : *named) out.layers[name] = EntryAt(entry, within(name));
            }
        }
        return out;
    }
};

// ── The project ─────────────────────────────────────────────────────────────────────────────────

struct Inherited {
    PaletteShift shift;
    std::string text;
};

/// Walks one stack beside its scope of the palette.
struct Planner {
    const core::Project& project;
    store::ProjectStore& store;
    Reader& reader;
    PalettePlan plan;
    const std::map<ChannelType, core::Channel>* channels = nullptr;
    json::Array changed, kept;
    std::map<std::pair<std::string, std::string>, ResourceFile> made;  ///< by SHA-256 and rule

    /// The channel a palette calls `name`: a stack has either of the two names of three channels.
    std::optional<ChannelType> Named(const std::string& name) const {
        static const std::map<ChannelType, ChannelType> kOther{{ChannelType::Emissive, ChannelType::EmissionColor},
                                                               {ChannelType::Roughness, ChannelType::SpecularRoughness},
                                                               {ChannelType::Metallic, ChannelType::BaseMetalness}};
        std::optional<ChannelType> channel = core::FromString<ChannelType>(name);
        if (channel && !channels->contains(*channel) && kOther.contains(*channel)) channel = kOther.at(*channel);
        return channel && channels->contains(*channel) ? channel : std::nullopt;
    }
    ChannelType Emissive() const { return channels->contains(ChannelType::Emissive) ? ChannelType::Emissive : ChannelType::EmissionColor; }

    /// The entry of the resource `sha256` the project binds as `alias`.
    const core::ResourceMeta& Meta(const core::ResourceBinding& bound) const {
        const std::vector<core::ResourceMeta>& entries = project.resources.at(bound.sha256);
        const auto named = std::ranges::find_if(entries, [&](const core::ResourceMeta& meta) { return bound.alias && meta.name == *bound.alias; });
        return named == entries.end() ? entries.front() : *named;
    }

    /// `rule` on `from`, the source it reads: false when that source has no colour to change.
    bool Change(PaletteChange& change, const PaletteRule& rule, const std::string& text, const core::Source* from) {
        if (const auto* colour = std::get_if<Rgb>(&rule)) {
            change.source = *colour;
            return true;
        }
        if (const auto* image = std::get_if<PaletteImage>(&rule)) {
            change.source = image->file;
            change.group = plan.name;
            change.color_space = "sRGB";
            return true;
        }
        if (from == nullptr) return false;
        if (const auto* uniform = std::get_if<core::UniformColorSource>(&from->value)) {
            Rgb colour = uniform->rgb;
            if (DecodesColour(*channels, change.channel)) for (double& v : colour) v = std::clamp(Encoded(v), 0.0, 1.0);
            change.source = Recoloured(rule, colour);
            return true;
        }
        const auto* bitmap = std::get_if<core::BitmapSource>(&from->value);
        if (bitmap == nullptr) return false;
        const std::string& space = bitmap->color_space;
        const bool encoded = space != "Raw" && space != "Linear" && space != "Working" && space != "Data";
        const auto [found, fresh] = made.try_emplace({bitmap->resource.sha256, text});
        const core::ResourceMeta& meta = Meta(bitmap->resource);
        if (fresh) {
            ResourceFile& file = found->second;
            file.bytes = RecolouredPng(rule, store.ReadResource(bitmap->resource.sha256), encoded);
            file.kind = "TEXTURE";
            file.mime = "image/png";
            file.entry = meta.name + "_" + plan.name;
            file.origin = "palette:" + plan.name;
            file.file_name = file.entry + ".png";
        }
        change.source = found->second;
        if (const json::Value* group = Member(meta.extra, "group"); group != nullptr && group->IsString()) change.group = std::get<std::string>(group->data);
        change.color_space = space;
        return true;
    }

    void Fill(const core::FillContent& fill, core::Id uid, const std::string& where, const Entry* entry, const std::optional<Inherited>& shift,
              json::Array& written) {
        for (const ChannelType channel : {ChannelType::BaseColor, Emissive()}) {
            const bool colour = channel == ChannelType::BaseColor;
            const std::optional<PaletteRule>* own = entry == nullptr ? nullptr : colour ? &entry->color : &entry->emissive;
            const bool active = fill.active_channels.contains(channel);
            const auto source = fill.sources.find(channel);
            const core::Source* from = active && source != fill.sources.end() ? &source->second : nullptr;
            PaletteChange change;
            change.uid = uid;
            change.name = where;
            change.channel = channel;
            if (own != nullptr && *own) {
                if (fill.source_mode == core::SourceMode::Material) {
                    reader.Problem(where, "its colour comes from a material source");
                    continue;
                }
                if (!active && colour) {
                    reader.Problem(where, "the layer does not write BaseColor");
                    continue;
                }
                if (!active) {
                    if (!channels->contains(channel)) {
                        reader.Problem(where, "the stack has no emissive channel");
                        continue;
                    }
                    change.activate = true;
                    const auto base = fill.sources.find(ChannelType::BaseColor);  // light made from the layer's own colour
                    from = fill.active_channels.contains(ChannelType::BaseColor) && base != fill.sources.end() ? &base->second : nullptr;
                }
                if (!Change(change, **own, colour ? entry->color_text : entry->emissive_text, from)) {
                    reader.Problem(where, "a shift or a ramp needs a colour or an image to read");
                    continue;
                }
            } else if (shift && active) {
                if (fill.source_mode == core::SourceMode::Material || !Change(change, shift->shift, shift->text, from)) {
                    kept.push_back(where);
                    continue;
                }
            } else {
                continue;
            }
            written.push_back(std::string(core::ToString(channel)));
            plan.changes.push_back(std::move(change));
        }
    }

    void Opacity(const core::Layer& layer, const Entry& entry, const std::string& where) {
        std::map<ChannelType, double> out;
        if (entry.opacity) {
            for (const auto& [channel, ignored] : *channels) {
                if (!layer.fill || layer.fill->active_channels.contains(channel)) out[channel] = *entry.opacity;
            }
        }
        for (const auto& [name, value] : entry.opacities) {
            if (const std::optional<ChannelType> channel = Named(name)) out[*channel] = value;
            else reader.Problem(where, "the stack has no " + name + " channel");
        }
        if (!out.empty()) plan.opacities.emplace_back(layer.uid, std::move(out));
        if (entry.visible) plan.visible.emplace_back(layer.uid, *entry.visible);
    }

    void Layers(const std::vector<core::Layer>& layers, const Scope* scope, const std::string& where, std::optional<Inherited> shift) {
        if (scope != nullptr && scope->shift) {
            const PaletteShift& own = *scope->shift;
            const bool none = own.hue == 0.0 && own.chroma == 1.0 && own.lightness == 1.0;
            shift = none ? std::nullopt : std::optional(Inherited{own, scope->shift_text});
        }
        const auto within = [&where](const std::string& name) { return where.empty() ? name : where + "/" + name; };
        const auto check = [&](const auto& named, bool group, const char* what) {
            for (const auto& [name, ignored] : named) {
                const auto found = std::ranges::count_if(layers, [&](const core::Layer& l) { return l.name == name && (!group || l.kind == core::LayerKind::group); });
                if (found == 0) reader.Problem(within(name), std::string("no such ") + what);
                if (found > 1) reader.Problem(within(name), std::to_string(found) + " of that name: give each its own");
            }
        };
        if (scope != nullptr) {
            check(scope->groups, true, "group");
            check(scope->layers, false, "layer");
        }
        for (const core::Layer& layer : layers) {
            const std::string at = within(layer.name);
            const Entry* entry = nullptr;
            if (scope != nullptr) {
                if (const auto found = scope->layers.find(layer.name); found != scope->layers.end()) entry = &found->second;
            }
            json::Array written;
            if (layer.fill) {
                Fill(*layer.fill, layer.uid, at, entry, shift, written);
            } else {
                if (entry != nullptr && (entry->color || entry->emissive)) reader.Problem(at, "only a fill layer has a colour");
                if (shift && layer.kind == core::LayerKind::paint && !core::IsEmptyPaintLayer(layer)) kept.push_back(at);
            }
            for (const core::Effect& effect : layer.content_effects) {
                if (effect.fill) Fill(*effect.fill, effect.uid, at + "/" + effect.name, nullptr, shift, written);
            }
            if (entry != nullptr) Opacity(layer, *entry, at);
            if (!written.empty()) changed.push_back(json::Object{{"layer", at}, {"channels", std::move(written)}});
            if (layer.kind == core::LayerKind::group) {
                const Scope* inner = nullptr;
                if (scope != nullptr) {
                    if (const auto found = scope->groups.find(layer.name); found != scope->groups.end()) inner = &found->second;
                }
                Layers(layer.children, inner, at, shift);
            }
        }
    }
};

}  // namespace

Rgb Recoloured(const PaletteRule& rule, const Rgb& colour) {
    if (const auto* fixed = std::get_if<Rgb>(&rule)) return *fixed;
    if (const auto* shift = std::get_if<PaletteShift>(&rule)) return Shifted(*shift, colour);
    if (const auto* ramp = std::get_if<PaletteRamp>(&rule)) return Ramped(*ramp, colour);
    return colour;
}

PalettePlan PlanPalette(const json::Value& palette, const std::filesystem::path& folder, const core::Project& project, store::ProjectStore& store) {
    if (OcioColourProfile(project)) throw core::NotYetSupported("a palette needs a project of the legacy colour management");
    Reader reader{folder, {}};
    std::vector<std::pair<const core::TextureSet*, Scope>> scopes;
    std::string name;
    const auto finish = [&reader] {
        if (reader.problems.empty()) return;
        std::string text = "the palette does not fit the project";
        for (const std::string& problem : reader.problems) text += "\n  " + problem;
        throw core::ValueError(text);
    };
    if (const json::Object* object = reader.ObjectAt(palette, "the palette", {"schema", "name", "texture_sets", "shift", "groups", "layers"})) {
        const json::Value* schema = Member(*object, "schema");
        if (schema == nullptr || !schema->IsString() || std::get<std::string>(schema->data) != kPaletteSchema) {
            reader.Problem("schema", std::string("must be \"") + kPaletteSchema + "\"");
        }
        const json::Value* given = Member(*object, "name");
        if (given != nullptr && given->IsString()) name = std::get<std::string>(given->data);
        const bool plain = !name.empty() && std::ranges::all_of(name, [](unsigned char c) { return std::isalnum(c) != 0 || c == '_' || c == '-' || c == ' '; });
        if (!plain) reader.Problem("name", "the name of the variant: letters, digits, spaces, _ and -");
        if (const json::Value* sets = Member(*object, "texture_sets")) {
            if (object->contains("shift") || object->contains("groups") || object->contains("layers")) {
                reader.Problem("texture_sets", "shift, groups and layers go inside each texture set");
            }
            if (const json::Object* named = reader.ObjectAt(*sets, "texture_sets", {})) {
                for (const auto& [set_name, scope] : *named) {
                    const auto set = std::ranges::find(project.texture_sets, set_name, &core::TextureSet::name);
                    if (set == project.texture_sets.end()) reader.Problem(set_name, "no such texture set");
                    else if (const json::Object* inner = reader.ObjectAt(scope, set_name, {"shift", "groups", "layers"})) scopes.emplace_back(&*set, reader.ScopeAt(*inner, ""));
                }
            }
        } else if (project.texture_sets.size() != 1) {
            reader.Problem("texture_sets", "the project has " + std::to_string(project.texture_sets.size()) + " texture sets: name them");
        } else {
            scopes.emplace_back(&project.texture_sets.front(), reader.ScopeAt(*object, ""));
        }
    }
    finish();

    Planner planner{project, store, reader, {}, nullptr, {}, {}, {}};
    planner.plan.name = name;
    for (const auto& [set, scope] : scopes) {
        const core::Stack& stack = set->stacks.front();
        planner.channels = &stack.channels;
        planner.Layers(stack.root_layers, &scope, scopes.size() > 1 ? set->name : "", std::nullopt);
    }
    finish();
    json::Array images;
    for (const auto& [from, file] : planner.made) images.push_back(file.entry);
    planner.plan.report = {{"schema", "uzpainter/palette-report/1"}, {"name", name},           {"changed", std::move(planner.changed)},
                           {"kept", std::move(planner.kept)},        {"images", std::move(images)}};
    return std::move(planner.plan);
}

void ApplyPalette(core::Edit& edit, store::ProjectStore& store, const PalettePlan& plan) {
    for (const PaletteChange& change : plan.changes) {
        core::Source source;
        if (const auto* colour = std::get_if<Rgb>(&change.source)) {
            source.value = StoredUniformColour(edit.project(), change.uid, change.channel, *colour, "sRGB");
        } else {
            const std::string sha256 = ImportResourceFile(edit, store, std::get<ResourceFile>(change.source), change.group);
            source.value = core::BitmapSource{core::ResourceBinding{sha256, std::nullopt, {}}, change.color_space, {}};
        }
        core::FillContent& fill = EditFill(edit, change.uid);
        if (change.activate) fill.active_channels.insert(change.channel);
        fill.sources[change.channel] = std::move(source);
    }
    for (const auto& [uid, channels] : plan.opacities) {
        core::Layer& layer = *core::FindLayer(edit.project(), uid);
        for (const auto& [channel, value] : channels) layer.blending[channel].opacity = F32(value);
    }
    for (const auto& [uid, visible] : plan.visible) core::FindLayer(edit.project(), uid)->visible = visible;
    edit.returned()["palette"] = plan.report;
}

}  // namespace uzp::python
