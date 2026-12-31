#include "surface/merge_plan.h"

#include <algorithm>
#include <bit>
#include <map>
#include <set>

#include "surface/surface.h"
#include "uv/files.h"
#include "uzp_core/manifest/sha256.h"

namespace uzp::surface {

namespace {

using core::json::Array;
using core::json::Object;
using core::json::Value;

constexpr std::uint32_t kLargest = 4096, kLargestAllowed = 8192;
constexpr std::uint32_t kLeastGutter = 4;  ///< a block of BC7: with less, one block holds the paint of two islands

[[noreturn]] void Refuse(const std::string& where, const std::string& why) { throw SurfaceError(where + " " + why); }

/// An object of the plan and its place in it. `Done` refuses the names nobody asked for.
class Reader {
public:
    Reader(const Value& value, std::string where) : where_(std::move(where)) {
        object_ = std::get_if<Object>(&value.data);
        if (object_ == nullptr) Refuse(where_, "must be a JSON object");
    }

    std::string At(std::string_view key) const { return where_.empty() ? std::string(key) : where_ + "." + std::string(key); }

    const Value* Find(std::string_view key) {
        const auto found = object_->find(key);
        if (found == object_->end()) return nullptr;
        read_.insert(found->first);
        return found->second.IsNull() ? nullptr : &found->second;
    }
    const Value& Need(std::string_view key) {
        const Value* found = Find(key);
        if (found == nullptr) Refuse(At(key), "is missing");
        return *found;
    }

    std::string Text(std::string_view key) { return Text(Need(key), At(key)); }
    std::optional<std::string> TextIf(std::string_view key) {
        const Value* found = Find(key);
        return found == nullptr ? std::nullopt : std::optional(Text(*found, At(key)));
    }
    static std::string Text(const Value& value, const std::string& where) {
        const auto* text = std::get_if<std::string>(&value.data);
        if (text == nullptr || text->empty()) Refuse(where, "must be a text");
        return *text;
    }

    std::int64_t Whole(std::string_view key, std::int64_t low, std::int64_t high) { return Whole(Need(key), At(key), low, high); }
    static std::int64_t Whole(const Value& value, const std::string& where, std::int64_t low, std::int64_t high) {
        const auto* number = std::get_if<std::int64_t>(&value.data);
        if (number == nullptr || *number < low || *number > high) {
            Refuse(where, "must be a whole number from " + std::to_string(low) + " to " + std::to_string(high));
        }
        return *number;
    }

    /// One of `words`: its index.
    std::size_t Word(std::string_view key, const std::vector<std::string>& words) { return Word(Need(key), At(key), words); }
    static std::size_t Word(const Value& value, const std::string& where, const std::vector<std::string>& words) {
        const std::string text = Text(value, where);
        const auto found = std::ranges::find(words, text);
        if (found == words.end()) {
            std::string known;
            for (const std::string& word : words) known += (known.empty() ? "" : ", ") + word;
            Refuse(where, "is '" + text + "' and can be " + known);
        }
        return static_cast<std::size_t>(found - words.begin());
    }

    const Array& List(std::string_view key) { return List(Need(key), At(key)); }
    static const Array& List(const Value& value, const std::string& where) {
        const auto* list = std::get_if<Array>(&value.data);
        if (list == nullptr) Refuse(where, "must be a list");
        return *list;
    }

    void Done() const {
        for (const auto& [key, value] : *object_) {
            if (!read_.contains(key)) Refuse(At(key), "is not known");
        }
    }

    const Object& object() const { return *object_; }

private:
    const Object* object_ = nullptr;
    std::string where_;
    std::set<std::string, std::less<>> read_;
};

std::string Item(const std::string& list, std::size_t i) { return list + "[" + std::to_string(i) + "]"; }

double Share(const Value& value, const std::string& where) {
    const double number = value.IsInt() ? static_cast<double>(std::get<std::int64_t>(value.data)) : value.IsDouble() ? std::get<double>(value.data) : -1.0;
    if (!(number >= 0.0 && number <= 1.0)) Refuse(where, "must be a number from 0 to 1, which is what a map can hold");
    return number;
}
std::optional<double> ShareIf(Reader& in, std::string_view key) {
    const Value* found = in.Find(key);
    return found == nullptr ? std::nullopt : std::optional(Share(*found, in.At(key)));
}
std::optional<std::array<double, 3>> ColourIf(Reader& in, std::string_view key) {
    const Value* found = in.Find(key);
    if (found == nullptr) return std::nullopt;
    const Array& list = Reader::List(*found, in.At(key));
    if (list.size() != 3) Refuse(in.At(key), "must be [red, green, blue]");
    std::array<double, 3> out{};
    for (std::size_t c = 0; c < 3; ++c) out[c] = Share(list[c], Item(in.At(key), c));
    return out;
}

/// A name that becomes part of the name of a file.
std::string FileWord(Reader& in, std::string_view key) {
    std::string text = in.Text(key);
    const bool plain = std::ranges::all_of(text, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-';
    });
    if (!plain) Refuse(in.At(key), "names files, so it is of letters without accents, digits, _ and -");
    return text;
}

PlanFile FileOf(Reader& in, std::string_view key, const std::filesystem::path& folder) {
    PlanFile out;
    out.name = in.Text(key);
    out.path = folder / uv::FromUtf8(out.name);
    out.sha256 = in.Text("sha256");
    if (!core::IsSha256Hex(out.sha256)) Refuse(in.At("sha256"), "must be the 64 small hexadecimal digits of a SHA-256");
    return out;
}
PlanFile FileOf(const Value& value, const std::string& where, const std::filesystem::path& folder) {
    Reader in(value, where);
    PlanFile out = FileOf(in, "file", folder);
    in.Done();
    return out;
}

PlanMaps MapsOf(const Value& value, const std::string& where, const std::filesystem::path& folder) {
    PlanMaps out;
    for (const auto& [key, file] : Reader(value, where).object()) {
        std::size_t role = 0;
        while (role < kRoles && key != NameOf(static_cast<Role>(role))) ++role;
        const std::string at = where + "." + key;
        if (role == kRoles) Refuse(at, "is not a map this function knows: BaseColor, Normal, ORM, Emissive");
        if (static_cast<Role>(role) == Role::dye_mask) Refuse(at, "has its place in dye_areas, which name the channel of each area");
        out[role] = FileOf(file, at, folder);
    }
    return out;
}

PlanSource SourceOf(const std::string& name, const Value& value, const std::filesystem::path& folder) {
    Reader in(value, "sources." + name);
    PlanSource out;
    out.name = name;
    out.material = in.TextIf("material").value_or(name);
    const Array& size = in.List("size");
    if (size.size() != 2) Refuse(in.At("size"), "must be [width, height]");
    for (std::size_t i = 0; i < 2; ++i) out.size[i] = static_cast<std::uint32_t>(Reader::Whole(size[i], Item(in.At("size"), i), 1, 16384));
    out.repeat = in.Word("address", {"clamp", "repeat"}) == 1;
    if (const Value* bake = in.Find("bake_repeat")) {
        if (!bake->IsBool()) Refuse(in.At("bake_repeat"), "must be true or false");
        out.bake_repeat = std::get<bool>(bake->data);
    }
    if (const Value* given = in.Find("factors")) {
        Reader factors(*given, in.At("factors"));
        out.base_color = ColourIf(factors, "base_color");
        out.emissive = ColourIf(factors, "emissive");
        out.roughness = ShareIf(factors, "roughness");
        out.metallic = ShareIf(factors, "metallic");
        factors.Done();
    }
    if (const Value* maps = in.Find("maps")) out.maps = MapsOf(*maps, in.At("maps"), folder);
    if (const Value* given = in.Find("orm")) {
        Reader orm(*given, in.At("orm"));
        const std::vector<std::string> channels{"r", "g", "b", "a"};
        for (std::size_t c = 0; c < channels.size(); ++c) {
            const Value* meaning = orm.Find(channels[c]);
            if (meaning == nullptr) continue;
            int& place = out.orm[Reader::Word(*meaning, orm.At(channels[c]), {"occlusion", "roughness", "metallic"})];
            if (place >= 0) Refuse(orm.At(channels[c]), "says the same as another channel");
            place = static_cast<int>(c);
        }
        orm.Done();
    }
    in.Done();
    return out;
}

/// An ORM map says nothing without the meaning of its channels.
void NeedChannels(const PlanSource& source, const PlanMaps& maps, const std::string& where) {
    if (maps[static_cast<std::size_t>(Role::orm)] && std::ranges::all_of(source.orm, [](int channel) { return channel < 0; })) {
        Refuse(where + ".maps.ORM", "needs sources." + source.name + ".orm, which says what each channel holds");
    }
}

std::size_t SourceIndex(const MergePlan& plan, const std::string& name, const std::string& where) {
    const auto found = std::ranges::find(plan.sources, name, &PlanSource::name);
    if (found == plan.sources.end()) Refuse(where, "is '" + name + "', which is not in sources");
    return static_cast<std::size_t>(found - plan.sources.begin());
}

PlanLevel LevelOf(const MergePlan& plan, const Value& value, const std::string& where, const std::filesystem::path& folder) {
    Reader in(value, where);
    PlanLevel out;
    out.mesh = FileOf(in, "mesh", folder);
    const Array& ranges = in.List("ranges");
    if (ranges.empty()) Refuse(in.At("ranges"), "is empty");
    constexpr std::int64_t kMost = 1'000'000'000;
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        Reader range(ranges[i], Item(in.At("ranges"), i));
        PlanRange each;
        each.first = static_cast<std::size_t>(range.Whole("first", 0, kMost));
        each.count = static_cast<std::size_t>(range.Whole("count", 1, kMost));
        each.source = SourceIndex(plan, range.Text("source"), range.At("source"));
        each.piece = range.Text("piece");
        each.region = range.TextIf("region").value_or("");
        range.Done();
        out.ranges.push_back(std::move(each));
    }
    std::ranges::stable_sort(out.ranges, {}, &PlanRange::first);
    std::size_t next = 0;
    for (const PlanRange& range : out.ranges) {
        if (range.first != next) {
            const std::string triangles = std::to_string(std::min(range.first, next)) + " to " + std::to_string(std::max(range.first, next) - 1);
            Refuse(in.At("ranges"), (range.first > next ? "leave out the triangles " : "name more than once the triangles ") + triangles);
        }
        next = range.first + range.count;
    }
    in.Done();
    return out;
}

/// The pieces of `list` that a hue changes.
std::vector<PlanHues> HuesOf(const MergePlan& plan, const Array& list, const std::string& where) {
    std::vector<PlanHues> out;
    for (std::size_t i = 0; i < list.size(); ++i) {
        Reader in(list[i], Item(where, i));
        PlanHues hues;
        hues.piece = in.Text("id");
        const Array& numbers = in.List("hues");
        if (numbers.size() != hues.numbers.size()) Refuse(in.At("hues"), "must be four numbers, one for each channel of the mask");
        if (std::ranges::count(out, hues.piece, &PlanHues::piece) > 0) Refuse(in.At("id"), "is given twice");
        for (std::size_t c = 0; c < numbers.size(); ++c) {
            const std::string at = Item(in.At("hues"), c);
            hues.numbers[c] = static_cast<std::size_t>(Reader::Whole(numbers[c], at, 0, 65535));
            const bool area = std::ranges::any_of(plan.dye_areas, [&](const DyeArea& each) { return each.piece == hues.piece && each.from == c; });
            if (hues.numbers[c] > 0 && !area) Refuse(at, "is a hue, and piece '" + hues.piece + "' has no dye area on channel " + std::string(1, "rgba"[c]));
        }
        in.Done();
        if (std::ranges::any_of(hues.numbers, [](std::size_t number) { return number > 0; })) out.push_back(std::move(hues));
    }
    if (!out.empty() && plan.dye_in_mask) Refuse(where, "are for dye 'applied'; a set with a dye mask is dyed in the game");
    if (!out.empty() && !plan.hue_strips) Refuse("hue_strips", "is needed: the numbers of the hues mean nothing without their colours");
    return out;
}

PlanVariant VariantOf(const MergePlan& plan, const Value& value, const std::string& where, const std::filesystem::path& folder) {
    Reader in(value, where);
    PlanVariant out;
    out.name = FileWord(in, "name");
    out.maps.resize(plan.sources.size());
    if (const Value* maps = in.Find("maps")) {
        for (const auto& [source, files] : Reader(*maps, in.At("maps")).object()) {
            const std::string at = in.At("maps") + "." + source;
            const std::size_t index = SourceIndex(plan, source, at);
            out.maps[index] = MapsOf(files, at, folder);
            NeedChannels(plan.sources[index], out.maps[index], at);
        }
    }
    if (const Value* hues = in.Find("hues")) out.hues = HuesOf(plan, Reader::List(*hues, in.At("hues")), in.At("hues"));
    const bool maps = std::ranges::any_of(out.maps, [](const PlanMaps& of) { return std::ranges::any_of(of, [](const auto& file) { return file.has_value(); }); });
    if (!maps && out.hues.empty()) Refuse(where, "changes nothing: it names no map and no hue");
    in.Done();
    return out;
}

/// The dye areas. For a mask, one without `to` takes the next channel that no area names.
std::vector<DyeArea> AreasOf(const MergePlan& plan, const Array& list, const std::filesystem::path& folder) {
    const std::vector<std::string> channels{"r", "g", "b", "a"};
    std::vector<DyeArea> out;
    std::vector<bool> named;
    std::set<std::size_t> taken;
    for (std::size_t i = 0; i < list.size(); ++i) {
        Reader in(list[i], Item("dye_areas", i));
        DyeArea area;
        area.piece = in.Text("piece");
        area.id = in.Text("id");
        area.source = SourceIndex(plan, in.Text("source"), in.At("source"));
        if (const Value* parts = in.Find("parts")) {
            const Array& regions = Reader::List(*parts, in.At("parts"));
            for (std::size_t p = 0; p < regions.size(); ++p) area.parts.push_back(Reader::Text(regions[p], Item(in.At("parts"), p)));
        }
        const auto shown = [&](const std::string* region) {
            return std::ranges::any_of(plan.levels, [&](const PlanLevel& level) {
                return std::ranges::any_of(level.ranges, [&](const PlanRange& range) {
                    return range.source == area.source && range.piece == area.piece && (region == nullptr || range.region == *region);
                });
            });
        };
        if (!shown(nullptr)) Refuse(in.At("piece"), "is '" + area.piece + "', and no range has that piece with this source");
        for (const std::string& part : area.parts) {
            if (!shown(&part)) Refuse(in.At("parts"), "names '" + part + "', and no range of the piece has that region");
        }
        area.mask = FileOf(in.Need("mask"), in.At("mask"), folder);
        area.from = in.Word("channel", channels);
        if (const Value* middle = in.Find("middle")) {
            area.middle = Share(*middle, in.At("middle"));
            if (!(*area.middle > 0.0)) Refuse(in.At("middle"), "must be over 0");
        }
        named.push_back(in.Find("to") != nullptr);
        if (named.back()) taken.insert(area.to = in.Word("to", channels));
        in.Done();
        out.push_back(std::move(area));
    }
    for (std::size_t i = 0; plan.dye_in_mask && i < out.size(); ++i) {
        if (named[i]) continue;
        while (taken.contains(out[i].to)) ++out[i].to;
        if (out[i].to >= channels.size()) {
            std::string all;
            for (const DyeArea& area : out) all += (all.empty() ? "" : ", ") + area.piece + "/" + area.id;
            Refuse("dye_areas", "need more than the four channels of a mask: " + all + ". Give areas that are dyed together the same 'to'");
        }
        taken.insert(out[i].to);
    }
    return out;
}

void ReadSheet(Reader& root, MergePlan& plan) {
    Reader in(root.Need("sheet"), "sheet");
    const auto side = [&](std::string_view key) {
        const auto size = static_cast<std::uint32_t>(in.Whole(key, 16, 65536));
        if (!std::has_single_bit(size)) Refuse(in.At(key), "must be a power of two");
        return size;
    };
    plan.size = side("size");
    plan.allow_8192 = in.TextIf("allow_8192").value_or("");
    if (plan.size > kLargestAllowed) Refuse(in.At("size"), "is over 8192, the largest there is");
    if (plan.size > kLargest && plan.allow_8192.empty()) {
        Refuse(in.At("size"), "is over 4096: 8192 is for a display model or a very large creature, and needs its reason in sheet.allow_8192");
    }
    plan.gutter = static_cast<std::uint32_t>(in.Whole("gutter_texels", kLeastGutter, 256));
    if (in.Find("far_size") != nullptr) {
        plan.far_size = side("far_size");
        if (plan.far_size >= plan.size) Refuse(in.At("far_size"), "must be smaller than sheet.size");
        const std::uint32_t gutter = plan.gutter / (plan.size / plan.far_size);
        if (gutter < kLeastGutter) {
            Refuse(in.At("gutter_texels"), "is " + std::to_string(plan.gutter) + ", which is " + std::to_string(gutter) + " on the far sheet; it takes " +
                                               std::to_string(kLeastGutter) + " there, the side of a block of BC7, to keep two islands apart");
        }
        plan.far_from_level = static_cast<std::size_t>(in.Whole("far_from_level", 1, 64));
    } else if (in.Find("far_from_level") != nullptr) {
        Refuse(in.At("far_from_level"), "needs sheet.far_size");
    }
    in.Done();
}

}  // namespace

const char* NameOf(Role role) {
    switch (role) {
        case Role::base_color: return "BaseColor";
        case Role::normal: return "Normal";
        case Role::orm: return "ORM";
        case Role::emissive: return "Emissive";
        case Role::dye_mask: break;
    }
    return "DyeMask";
}

MergePlan ReadMergePlan(std::string_view text, const std::filesystem::path& folder) {
    Value value;
    try {
        value = core::json::Parse(text);
    } catch (const core::json::ParseError& e) {
        Refuse("the plan", "is not JSON: byte " + std::to_string(e.offset()) + ": " + e.what());
    }
    if (!value.IsObject()) Refuse("the plan", "must be a JSON object");
    Reader root(value, "");
    if (const std::string schema = root.Text("schema"); schema != "uz/merge-plan/1") Refuse("schema", "is '" + schema + "' and must be uz/merge-plan/1");
    MergePlan plan;
    plan.name = FileWord(root, "name");
    ReadSheet(root, plan);

    Reader tangents(root.Need("tangents"), "tangents");
    tangents.Word("basis", {"mikktspace"});
    plan.green_down_in = tangents.Word("normal_green_in", {"up", "down"}) == 1;
    plan.green_down_out = tangents.Word("normal_green_out", {"up", "down"}) == 1;
    tangents.Done();

    Reader layers(root.Need("uv"), "uv");
    plan.uv_new = layers.Text("new");
    plan.uv_old = layers.Text("old");
    if (plan.uv_new == plan.uv_old) Refuse("uv.old", "is the same layer as uv.new");
    layers.Done();

    for (const auto& [name, source] : Reader(root.Need("sources"), "sources").object()) {
        plan.sources.push_back(SourceOf(name, source, folder));
        NeedChannels(plan.sources.back(), plan.sources.back().maps, "sources." + name);
    }

    const Array& levels = root.List("levels");
    if (levels.empty()) Refuse("levels", "is empty");
    for (std::size_t i = 0; i < levels.size(); ++i) plan.levels.push_back(LevelOf(plan, levels[i], Item("levels", i), folder));
    if (plan.far_size == 0) {
        plan.far_from_level = plan.levels.size();
    } else if (plan.far_from_level >= plan.levels.size()) {
        Refuse("sheet.far_from_level", "is " + std::to_string(plan.far_from_level) + " and the last level is " + std::to_string(plan.levels.size() - 1) +
                                           ": nothing would show the far set");
    }
    for (std::size_t s = 0; s < plan.sources.size(); ++s) {
        const bool used = std::ranges::any_of(plan.levels, [&](const PlanLevel& level) { return std::ranges::count(level.ranges, s, &PlanRange::source) > 0; });
        if (!used) Refuse("sources." + plan.sources[s].name, "is in no range");
    }

    if (const Value* dye = root.Find("dye")) plan.dye_in_mask = Reader::Word(*dye, "dye", {"applied", "mask"}) == 1;
    if (const Value* areas = root.Find("dye_areas")) plan.dye_areas = AreasOf(plan, Reader::List(*areas, "dye_areas"), folder);
    if (const Value* strips = root.Find("hue_strips")) plan.hue_strips = FileOf(*strips, "hue_strips", folder);
    if (plan.dye_in_mask && plan.dye_areas.empty()) Refuse("dye_areas", "are needed for dye 'mask'");

    if (const Value* variants = root.Find("variants")) {
        const Array& list = Reader::List(*variants, "variants");
        for (std::size_t i = 0; i < list.size(); ++i) {
            PlanVariant variant = VariantOf(plan, list[i], Item("variants", i), folder);
            if (std::ranges::count(plan.variants, variant.name, &PlanVariant::name) > 0) Refuse(Item("variants", i) + ".name", "is given twice");
            plan.variants.push_back(std::move(variant));
        }
    }
    if (const Value* left_out = root.Find("left_out")) {
        plan.left_out = Reader::List(*left_out, "left_out");
        for (std::size_t i = 0; i < plan.left_out.size(); ++i) {
            Reader each(plan.left_out[i], Item("left_out", i));
            each.Text("piece");
            each.Find("material");
            each.Text("reason");
            each.Done();
        }
    }
    root.Done();
    return plan;
}

}  // namespace uzp::surface
