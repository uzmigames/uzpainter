#include "detail/detail.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "detail/material.h"
#include "detail/plan.h"
#include "detail/regions.h"
#include "detail/turn.h"
#include "export/png_writer.h"
#include "mesh/mask_image.h"
#include "surface/sampling.h"
#include "surface/surface.h"
#include "uv/files.h"
#include "uzp_core/manifest/sha256.h"

namespace uzp::detail {

namespace {

using core::json::Array;
using core::json::Object;
using surface::SurfaceError;
namespace fs = std::filesystem;

constexpr std::size_t kMostTiles = 4;  ///< the channels of the weights
constexpr std::uint32_t kSmaller = 4;  ///< the weights have a quarter of the side of the base

double Rounded(double v) { return std::round(v * 1e4) / 1e4; }
std::int64_t Whole(std::size_t n) { return static_cast<std::int64_t>(n); }

mesh::ImageRgba16 ReadMap(const PlanFile& file) {
    mesh::ImageRgba16 image = mesh::DecodePng(ReadChecked(file));
    if (image.width != image.height || !std::has_single_bit(image.width) || image.width < 16) {
        throw SurfaceError(file.name + " is " + std::to_string(image.width) + " x " + std::to_string(image.height) +
                           ", and must be square, with a power of two from 16 up as its side");
    }
    return image;
}

/// The tiles that cover the most of the surface, the widest first, and those left out.
struct Chosen {
    std::vector<std::size_t> kept, left;
    std::vector<double> area_cm2;  ///< by tile of the library
};
Chosen Choose(const Plan& plan, const RegionMap& map) {
    Chosen out;
    out.area_cm2.assign(plan.tiles.size(), 0.0);
    for (std::size_t r = 0; r < plan.regions.size(); ++r) {
        if (plan.regions[r].tile && plan.regions[r].amount > 0.0) out.area_cm2[*plan.regions[r].tile] += map.area_cm2[r];
    }
    std::vector<std::size_t> order(plan.tiles.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return out.area_cm2[a] > out.area_cm2[b]; });
    for (const std::size_t tile : order) {
        if (out.area_cm2[tile] > 0.0) (out.kept.size() < kMostTiles ? out.kept : out.left).push_back(tile);
    }
    if (out.kept.empty()) throw SurfaceError("no region with a tile is on the mesh: check the colours of regions against the ID map, and mesh.material");
    return out;
}

/// The ORM as it was, with the light that goes through the flesh in its alpha.
exporter::PngImage LightThrough(const Plan& plan, const mesh::ImageRgba16& orm, const mesh::ImageRgba16& thickness, const RegionMap& map) {
    std::vector<double> flesh;
    for (const Region& region : plan.regions) flesh.push_back(region.flesh ? 1.0 : 0.0);
    exporter::PngImage out;
    out.width = out.height = orm.width;
    out.channels = 4;
    out.bitDepth = orm.bit_depth == 16 ? 16 : 8;
    out.samples.assign(std::size_t{orm.width} * orm.width * 4, 0);
    surface::ForRanges(std::size_t{orm.width} * orm.width, [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            const auto column = static_cast<std::uint32_t>(i % orm.width), row = static_cast<std::uint32_t>(i / orm.width);
            const double code = surface::At(thickness, surface::MapKind::data, (column + 0.5) / orm.width, 1.0 - (row + 0.5) / orm.width)[0];
            const std::uint16_t* const from = orm.rgba.data() + i * 4;
            surface::Put(out, i, {from[0] / 65535.0, from[1] / 65535.0, from[2] / 65535.0,
                                  (plan.thin_is_white ? code : 1.0 - code) * map.Mean(flesh, orm.width, column, row)});
        }
    });
    return out;
}

/// A map of the set, for `<name>_surface.json`.
Object MapEntry(const Plan& plan, const std::string& role, const std::string& file, const std::string& sha256, std::uint32_t side, bool written) {
    return Object{{"role", role},
                  {"texture", plan.name + "_" + role},
                  {"file", file},
                  {"sha256", sha256},
                  {"side", static_cast<std::int64_t>(side)},
                  {"colour_space", role == "Albedo" || role == "Emissive" ? "sRGB" : "linear"},
                  {"written", written}};
}

}  // namespace

Object MakeDetail(const DetailFiles& files) {
    const std::string text = uv::ReadFile(files.plan);
    const Plan plan = ReadPlan(text, files.plan.parent_path());
    const mesh::ImageRgba16 albedo = ReadMap(plan.albedo), normal = ReadMap(plan.normal), orm = ReadMap(plan.orm), id = ReadMap(plan.id_map);
    const std::uint32_t base = albedo.width, quarter = base / kSmaller;
    const auto same = [&](const PlanFile& file, const mesh::ImageRgba16& image) {
        if (image.width == base) return;
        throw SurfaceError(file.name + " has " + std::to_string(image.width) + " texels a side and the Albedo " + std::to_string(base) + ": Albedo, Normal and ORM have one size");
    };
    same(plan.normal, normal);
    same(plan.orm, orm);
    if (id.width < quarter) {
        throw SurfaceError(plan.id_map.name + " has " + std::to_string(id.width) + " texels a side, and the weights need " + std::to_string(quarter) + ": bake a larger ID map");
    }
    std::optional<mesh::ImageRgba16> emissive, thickness, height;
    if (plan.height) height = ReadMap(*plan.height);
    if (plan.emissive) emissive = ReadMap(*plan.emissive);
    if (plan.thickness) thickness = ReadMap(*plan.thickness);
    ReadChecked(plan.mesh);
    const surface::Surface surface = surface::ReadSurface(plan.mesh.path, plan.unit_cm);
    const std::int32_t set = surface::MaterialIndex(surface, plan.material);
    const surface::Area area = surface::AreaOf(surface, [&](std::size_t t) { return surface.material[t] == set; });
    if (!(area.space > 0.0 && area.sheet > 0.0)) throw SurfaceError(plan.mesh.name + " has no area on the sheet, so the size of a tile there is not known");
    const double sheet_mm = 10.0 * std::sqrt(area.space / area.sheet);

    const RegionMap map = MapRegions(plan, id, surface, set);
    const Chosen chosen = Choose(plan, map);
    Material material{.name = plan.name, .textures = plan.textures, .tile_textures = plan.tile_textures, .tiles = {}, .turn = false,
                      .emissive = plan.emissive.has_value(), .opacity = false, .green_down = plan.green_down};
    material.height_cm = plan.height_cm;
    for (std::size_t i = 3; i < albedo.rgba.size() && !material.opacity; i += 4) material.opacity = albedo.rgba[i] != 65535;
    const auto regions_of = [&](std::size_t tile) {
        Array names;
        for (const Region& region : plan.regions) {
            if (region.tile == tile && region.amount > 0.0) names.push_back(region.name);
        }
        return names;
    };
    Array laid, left;
    for (const std::size_t index : chosen.kept) {
        const Tile& tile = plan.tiles[index];
        ReadChecked(tile.file);  // a name keeps its picture
        const std::size_t channel = material.tiles.size();
        material.tiles.push_back({&tile, Rounded(sheet_mm / tile.size_mm)});
        material.turn = material.turn || tile.directional;
        laid.push_back(Object{{"name", tile.name},
                              {"channel", std::string(1, "rgba"[channel])},
                              {"texture", TileTexture(plan.tile_textures, tile)},
                              {"sha256", tile.file.sha256},
                              {"size_mm", tile.size_mm},
                              {"repeats", material.tiles.back().repeats},
                              {"directional", tile.directional},
                              {"strength", Object{{"tone", tile.strength.tone}, {"relief", tile.strength.relief}, {"roughness", tile.strength.roughness}}},
                              {"regions", regions_of(index)},
                              {"surface_cm2", Rounded(chosen.area_cm2[index])}});
    }
    for (const std::size_t index : chosen.left) {
        left.push_back(Object{{"name", plan.tiles[index].name}, {"regions", regions_of(index)}, {"surface_cm2", Rounded(chosen.area_cm2[index])}});
    }

    std::vector<std::pair<std::string, std::string>> written;
    Array maps;
    const auto keep = [&](const char* role, const PlanFile& file, const mesh::ImageRgba16& image) {
        maps.push_back(MapEntry(plan, role, file.name, file.sha256, image.width, false));
    };
    const auto write = [&](const char* role, const exporter::PngImage& image) {
        written.emplace_back(plan.name + "_" + role + ".png", exporter::EncodePngInBlocks(image));
        maps.push_back(MapEntry(plan, role, written.back().first, core::Sha256Hex(written.back().second), image.width, true));
    };
    keep("Albedo", plan.albedo, albedo);
    keep("Normal", plan.normal, normal);
    if (thickness) {
        write("ORM", LightThrough(plan, orm, *thickness, map));
    } else {
        keep("ORM", plan.orm, orm);
    }
    write("Detail", Weights(plan, map, chosen.kept, quarter));
    Object turn;
    if (material.turn) {
        std::vector<bool> turned;
        for (const Region& region : plan.regions) {
            turned.push_back(region.tile && region.amount > 0.0 && plan.tiles[*region.tile].directional && std::ranges::count(chosen.kept, *region.tile) > 0);
        }
        const Turns turns = TurnIslands(surface, set, map, turned, quarter);
        write("DetailTurn", turns.image);
        Array degrees;
        for (const double each : turns.degrees) degrees.push_back(std::round(each * 100.0) / 100.0);
        turn = Object{{"islands", Whole(turns.degrees.size())}, {"degrees", std::move(degrees)}, {"islands_without_a_texel", Whole(turns.islands_unseen)}};
    }
    if (emissive) keep("Emissive", *plan.emissive, *emissive);
    if (height) keep("Height", *plan.height, *height);

    const std::size_t textures = maps.size() + material.tiles.size();
    Object described{{"schema", "uz/surface/1"},
                     {"name", plan.name},
                     {"material", plan.name + ".uzmat"},
                     {"light_through", thickness.has_value()},
                     {"opacity", material.opacity},
                     {"normal_green", plan.green_down ? "down" : "up"},
                     {"sheet_mm", Rounded(sheet_mm)},
                     {"maps", std::move(maps)},
                           {"tiles", laid}};
    if (height) described["height_cm"] = plan.height_cm;
    written.emplace_back(plan.name + ".uzmat", core::json::WriteCanonical(GraphOf(material)) + "\n");
    written.emplace_back(plan.name + "_surface.json", core::json::WriteCanonical(described) + "\n");
    Array listed;
    for (const auto& [name, bytes] : written) listed.push_back(Object{{"file", name}, {"sha256", core::Sha256Hex(bytes)}});
    Object regions;
    for (std::size_t r = 0; r < plan.regions.size(); ++r) regions[plan.regions[r].name] = Rounded(map.area_cm2[r]);
    Object report{{"schema", "uz/detail-report/1"},
                  {"name", plan.name},
                  {"plan_sha256", core::Sha256Hex(text)},
                  {"sheet_mm", Rounded(sheet_mm)},
                  {"mm_a_texel", Rounded(sheet_mm / base)},
                  {"regions_cm2", std::move(regions)},
                  {"tiles", std::move(laid)},
                  {"left_out", std::move(left)},
                  {"textures", Whole(textures)},
                  {"files", std::move(listed)}};
    if (material.turn) report["turn"] = std::move(turn);
    written.emplace_back(plan.name + "_detail-report.json", core::json::WriteCanonical(report) + "\n");

    std::vector<fs::path> inputs{files.plan, plan.mesh.path, plan.albedo.path, plan.normal.path, plan.orm.path, plan.id_map.path, plan.library.path};
    if (plan.emissive) inputs.push_back(plan.emissive->path);
    if (plan.thickness) inputs.push_back(plan.thickness->path);
    if (plan.height) inputs.push_back(plan.height->path);
    const fs::path turns = files.out / (plan.name + "_DetailTurn.png");
    const auto guard = [&](const fs::path& file) {
        for (const fs::path& input : inputs) {
            std::error_code ignored;
            if (fs::equivalent(file, input, ignored)) {
                throw SurfaceError(uv::Utf8(file.filename()) + " would be written over a file of the plan, which is only read: give another --out");
            }
        }
    };
    for (const auto& [name, bytes] : written) guard(files.out / name);
    guard(turns);
    fs::create_directories(files.out);
    for (const auto& [name, bytes] : written) uv::WriteFile(files.out / name, bytes);
    // The angles of an earlier run are no part of a set whose tiles have no direction.
    if (!material.turn) fs::remove(turns);
    return report;
}

}  // namespace uzp::detail
