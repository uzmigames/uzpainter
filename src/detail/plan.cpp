#include "detail/plan.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace uzp::detail {

namespace {

using core::json::Array;
using core::json::Value;

Strength StrengthOf(const Value& value, const std::string& where) {
    Reader in(value, where);
    const Strength out{in.Number("tone", 0.0, 1.0), in.Number("relief", 0.0, 1.0), in.Number("roughness", 0.0, 1.0)};
    in.Done();
    return out;
}

std::vector<Tile> ReadLibrary(const PlanFile& file) {
    const Value value = ParseText(ReadChecked(file), file.name);
    Reader root(value, file.name + ":");
    if (const std::string schema = root.Text("schema"); schema != "uz/detail-library/1") {
        Refuse(root.At("schema"), "is '" + schema + "' and must be uz/detail-library/1");
    }
    std::vector<Tile> out;
    const Reader tiles(root.Need("tiles"), root.At("tiles"));
    for (const auto& [name, given] : tiles.object()) {
        Reader in(given, tiles.At(name));
        Tile tile;
        tile.name = name;
        tile.file = in.Own(file.path.parent_path());
        tile.size_mm = in.Number("size_mm", 1.0, 10000.0);
        tile.directional = in.Flag("directional");
        tile.strength = StrengthOf(in.Need("strength"), in.At("strength"));
        (void)in.TextIf("shows");  // for the person who picks a tile
        in.Done();
        out.push_back(std::move(tile));
    }
    root.Done();
    return out;
}

std::size_t TileIndex(const Plan& plan, const std::string& name, const std::string& where) {
    const auto found = std::ranges::find(plan.tiles, name, &Tile::name);
    if (found != plan.tiles.end()) return static_cast<std::size_t>(found - plan.tiles.begin());
    std::string known;
    for (const Tile& tile : plan.tiles) known += (known.empty() ? "" : ", ") + tile.name;
    Refuse(where, "is '" + name + "', and the library has " + known);
}

Region RegionOf(const Plan& plan, const std::string& name, const Value& value) {
    Reader in(value, "regions." + name);
    Region out;
    out.name = name;
    const auto* colour = std::get_if<Array>(&in.Need("colour").data);
    if (colour == nullptr || colour->size() != 3) Refuse(in.At("colour"), "must be [red, green, blue], as the ID map has it");
    for (std::size_t c = 0; c < 3; ++c) {
        const auto* code = std::get_if<std::int64_t>(&(*colour)[c].data);
        if (code == nullptr || *code < 0 || *code > 255) Refuse(in.At("colour"), "must be of whole numbers from 0 to 255");
        out.colour[c] = static_cast<std::uint8_t>(*code);
    }
    if (const auto tile = in.TextIf("tile")) out.tile = TileIndex(plan, *tile, in.At("tile"));
    if (in.Find("amount") != nullptr) {
        if (!out.tile) Refuse(in.At("amount"), "needs a tile");
        out.amount = in.Number("amount", 0.0, 1.0);
    }
    if (in.Find("flesh") != nullptr) out.flesh = in.Flag("flesh");
    in.Done();
    return out;
}

/// A folder of the engine's content, as the material writes it.
std::string ContentFolder(Reader& in, std::string_view key) {
    std::string text = in.Text(key);
    if (text.find_first_of("\\:") != std::string::npos || text.front() == '/' || text.back() == '/') {
        Refuse(in.At(key), "is a folder of the engine's content, such as Characters/Gargoyle/Textures: with /, and none at its ends");
    }
    return text;
}

}  // namespace

Plan ReadPlan(std::string_view text, const std::filesystem::path& folder) {
    const Value value = ParseText(text, "the plan");
    Reader root(value, "");
    if (const std::string schema = root.Text("schema"); schema != "uz/detail-plan/1") Refuse("schema", "is '" + schema + "' and must be uz/detail-plan/1");
    Plan plan;
    plan.name = root.FileWord("name");
    Reader mesh(root.Need("mesh"), "mesh");
    plan.mesh = mesh.Own(folder);
    plan.material = mesh.TextIf("material");
    if (mesh.Find("unit_cm") != nullptr) plan.unit_cm = mesh.Number("unit_cm", 1e-6, 1e6);
    mesh.Done();

    Reader maps(root.Need("maps"), "maps");
    plan.albedo = maps.File("Albedo", folder);
    plan.normal = maps.File("Normal", folder);
    plan.orm = maps.File("ORM", folder);
    if (maps.Find("Emissive") != nullptr) plan.emissive = maps.File("Emissive", folder);
    if (maps.Find("Height") != nullptr) plan.height = maps.File("Height", folder);
    maps.Done();
    if (plan.height) plan.height_cm = root.Number("height_cm", 1e-4, 1e4);
    plan.green_down = root.Word("normal_green", {"up", "down"}) == 1;
    plan.id_map = root.File("id_map", folder);
    plan.library = root.File("library", folder);
    plan.tiles = ReadLibrary(plan.library);
    if (const Value* given = root.Find("strength")) {
        const Reader strength(*given, "strength");
        for (const auto& [name, each] : strength.object()) plan.tiles[TileIndex(plan, name, strength.At(name))].strength = StrengthOf(each, strength.At(name));
    }

    const Reader regions(root.Need("regions"), "regions");
    for (const auto& [name, given] : regions.object()) {
        Region region = RegionOf(plan, name, given);
        for (const Region& other : plan.regions) {
            int apart = 0;
            for (std::size_t c = 0; c < 3; ++c) apart += std::abs(int{region.colour[c]} - int{other.colour[c]});
            if (apart <= kSameColour) Refuse(regions.At(name) + ".colour", "is too near the colour of " + other.name + " to be told from it");
        }
        plan.regions.push_back(std::move(region));
    }
    if (std::ranges::none_of(plan.regions, [](const Region& region) { return region.tile && region.amount > 0.0; })) {
        Refuse("regions", "name no tile: give at least one region a tile, or use the maps as they are");
    }

    const bool flesh = std::ranges::any_of(plan.regions, &Region::flesh);
    if (const Value* given = root.Find("thickness")) {
        Reader in(*given, "thickness");
        plan.thickness = in.Own(folder);
        plan.thin_is_white = in.Word("thin", {"black", "white"}) == 1;
        in.Done();
        if (!flesh) Refuse("thickness", "is for regions of flesh, and none is: write \"flesh\": true on those that light goes through");
    } else if (flesh) {
        Refuse("thickness", "is missing, and a region is flesh: give the thickness map, or take \"flesh\" away");
    }

    Reader engine(root.Need("engine"), "engine");
    plan.textures = ContentFolder(engine, "textures");
    plan.tile_textures = ContentFolder(engine, "tiles");
    engine.Done();
    root.Done();
    return plan;
}

}  // namespace uzp::detail
