#include "surface/tools.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#include "surface/ids.h"
#include "surface/masks.h"
#include "surface/transfer.h"
#include "uv/files.h"
#include "uv/unwrap.h"
#include "uzp_core/manifest/sha256.h"

namespace uzp::surface {

namespace {

using core::json::Array;
using core::json::Object;
namespace fs = std::filesystem;

void Check(const char* name, double value, double low, double high) {
    if (value >= low && value <= high) return;
    throw SurfaceError(std::string(name) + " must be from " + core::json::FormatDouble(low) + " to " + core::json::FormatDouble(high));
}
void CheckSheet(std::uint32_t size, std::uint32_t padding) {
    Check("size", size, 16, 16384);
    Check("padding", padding, 0, 256);
}
void CheckUnit(const std::optional<double>& unit_cm) {
    if (unit_cm) Check("unit_cm", *unit_cm, 1e-6, 1e6);
}

/// The parts a file names (`uv/UV.md` §1), or the objects of the mesh.
Parts PartsOf(const Surface& surface, const std::optional<fs::path>& file) {
    Parts out;
    if (!file) {
        out.names = surface.objects;
        out.of = surface.object;
        return out;
    }
    uv::PartsFile parts = uv::ReadPartsFile(uv::ReadFile(*file));
    if (parts.face_part.size() != surface.triangles.size()) {
        throw SurfaceError("the parts file is of " + std::to_string(parts.face_part.size()) + " faces and the mesh has " +
                           std::to_string(surface.triangles.size()));
    }
    for (uv::PartSpec& part : parts.parts) out.names.push_back(std::move(part.name));
    out.of = std::move(parts.face_part);
    return out;
}

const std::string& MaterialName(const Surface& surface, std::int32_t material) {
    return surface.materials[static_cast<std::size_t>(material)];
}

double Diagonal(const Surface& surface) {
    Vec3 low = surface.points.front(), high = low;
    for (const Vec3& p : surface.points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    return Length(high - low);
}

/// The baked maps `recipe` reads: the one file of the folder whose name ends in the word each mask gives.
std::map<std::string, mesh::ImageRgba16> BakedMaps(const std::vector<MaskSpec>& recipe, const std::optional<fs::path>& folder) {
    std::map<std::string, mesh::ImageRgba16> out;
    const auto small = [](std::string text) {
        std::ranges::transform(text, text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
        return text;
    };
    for (const MaskSpec& spec : recipe) {
        if (spec.from.empty() || out.contains(spec.from)) continue;
        const std::string reads = "mask '" + spec.name + "' reads the map " + spec.from;
        if (!folder) throw SurfaceError(reads + " and no folder of maps is given (--maps)");
        if (!fs::is_directory(*folder)) throw SurfaceError("there is no folder " + uv::Utf8(*folder));
        std::vector<fs::path> found;
        for (const fs::directory_entry& entry : fs::directory_iterator(*folder)) {
            const std::string stem = uv::Utf8(entry.path().stem());
            if (entry.path().extension() == ".png" && small(stem.substr(stem.find_last_of("_- ") + 1)) == small(spec.from)) found.push_back(entry.path());
        }
        if (found.size() != 1) {
            throw SurfaceError(reads + ", and " + (found.empty() ? "no" : "more than one") + " PNG file of " + uv::Utf8(*folder) + " has a name that ends in it");
        }
        out.emplace(spec.from, mesh::DecodePng(uv::ReadFile(found.front())));
    }
    return out;
}

std::vector<SourceMap> ReadMaps(const fs::path& folder) {
    if (!fs::is_directory(folder)) throw SurfaceError("there is no folder " + uv::Utf8(folder));
    std::vector<fs::path> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
        if (entry.is_regular_file() && entry.path().extension() == ".png") files.push_back(entry.path());
    }
    if (files.empty()) throw SurfaceError("there is no PNG file in " + uv::Utf8(folder));
    std::ranges::sort(files);
    std::vector<SourceMap> maps(files.size());
    uv::ParallelFor(files.size(), uv::Workers(), [&](std::size_t i) {
        maps[i] = {uv::Utf8(files[i].filename()), KindOf(uv::Utf8(files[i].stem())), mesh::DecodePng(uv::ReadFile(files[i]))};
    });
    return maps;
}

}  // namespace

core::json::Object MakeMasks(const MaskFiles& files) {
    CheckSheet(files.size, files.padding);
    CheckUnit(files.unit_cm);
    CheckUnit(files.high_unit_cm);
    const std::vector<MaskSpec> masks = ReadMaskRecipe(files.recipe);
    const std::map<std::string, mesh::ImageRgba16> maps = BakedMaps(masks, files.maps);
    const Surface surface = ReadSurface(files.mesh, files.unit_cm);
    const Parts parts = PartsOf(surface, files.parts);
    std::optional<mesh::ImageRgba16> id;
    if (files.id) id = mesh::DecodePng(uv::ReadFile(*files.id));
    const std::int32_t material = MaterialIndex(surface, files.material);
    std::optional<High> high;
    if (files.high) high.emplace(ReadShell(*files.high, files.high_unit_cm));
    const std::vector<MaskImage> images =
        ComputeMasks({surface, parts, material, files.size, files.padding, id ? &*id : nullptr, high ? &*high : nullptr, &maps}, masks);

    fs::create_directories(files.out);
    Array list;
    for (const MaskImage& image : images) {
        const std::string name = image.name + ".png";
        uv::WriteFile(files.out / uv::FromUtf8(name), image.png);
        Object entry = image.report;
        entry["file"] = name;
        entry["sha256"] = core::Sha256Hex(image.png);
        list.push_back(std::move(entry));
    }
    Object report{{"schema", "uzpainter/part-masks-report/1"},
                  {"mesh", uv::Utf8(files.mesh.filename())},
                  {"material", MaterialName(surface, material)},
                  {"recipe_sha256", core::Sha256Hex(files.recipe)},
                  {"size", static_cast<std::int64_t>(files.size)},
                  {"masks", std::move(list)}};
    uv::WriteFile(files.out / "masks-report.json", core::json::WriteCanonical(report) + "\n");
    return report;
}

core::json::Object CheckIdMap(const IdMapFiles& files) {
    CheckUnit(files.unit_cm);
    CheckUnit(files.high_unit_cm);
    Check("smallest", files.smallest_cm2, 1e-4, 1e6);
    Check("smooth", files.smooth_cm, 0.0, 100.0);
    const mesh::ImageRgba16 map = mesh::DecodePng(uv::ReadFile(files.map));
    if (map.width != map.height) throw SurfaceError("the ID map must be square");
    const Surface surface = ReadSurface(files.mesh, files.unit_cm);
    const std::int32_t material = MaterialIndex(surface, files.material);
    IdMapInputs inputs{.surface = surface, .material = material, .map = map, .palette = {}, .smallest_cm2 = files.smallest_cm2, .fill = {},
                       .smooth_cm = files.smooth_cm, .boxes = {}, .high = nullptr, .labels = {}};
    inputs.palette = ReadPalette(files.legend, map, Rasterize(surface, material, map.width));
    for (const std::string& name : files.fill) inputs.fill.push_back(inputs.palette.Index(name));
    if (files.fill.size() == 1) throw SurfaceError("a small patch takes another colour of those to fill: name two or more");
    if (files.boxes.has_value() != files.high.has_value() || files.boxes.has_value() != files.labels.has_value()) {
        throw SurfaceError("labelling places again needs the boxes, the high mesh and the labels of its faces");
    }
    std::optional<Shell> high;
    if (files.boxes) {
        inputs.boxes = ReadBoxes(*files.boxes, inputs.palette);
        inputs.labels = ReadLabels(*files.labels);
        inputs.high = &high.emplace(ReadShell(*files.high, files.high_unit_cm));
    }
    IdMapResult result = RepairIdMap(inputs);
    const std::string name = uv::Utf8(files.map.stem()) + ".png";
    std::error_code ignored;
    if (result.repaired && fs::equivalent(files.map, files.out / uv::FromUtf8(name), ignored)) {
        throw SurfaceError("the repaired map would be written over the one given, which is only read");
    }
    fs::create_directories(files.out);
    uv::WriteFile(files.out / "id-patches.png", result.patches);
    if (result.repaired) {
        uv::WriteFile(files.out / uv::FromUtf8(name), *result.repaired);
        std::get<Object>(result.report["repair"].data)["file"] = name;
        std::get<Object>(result.report["repair"].data)["sha256"] = core::Sha256Hex(*result.repaired);
    }
    result.report["mesh"] = uv::Utf8(files.mesh.filename());
    result.report["map"] = uv::Utf8(files.map.filename());
    uv::WriteFile(files.out / "id-map-report.json", core::json::WriteCanonical(result.report) + "\n");
    return result.report;
}

core::json::Object TransferMaps(const TransferFiles& files) {
    CheckUnit(files.from_unit_cm);
    CheckUnit(files.to_unit_cm);
    if (files.normal_format && *files.normal_format != "opengl" && *files.normal_format != "directx") {
        throw SurfaceError("the normal format is opengl or directx, not " + *files.normal_format);
    }
    std::error_code ignored;
    if (fs::equivalent(files.maps, files.out, ignored)) throw SurfaceError("the maps would be written over the ones they come from");
    const std::vector<SourceMap> maps = ReadMaps(files.maps);
    std::uint32_t size = files.size;
    for (const SourceMap& map : maps) {
        if (map.kind == MapKind::normal && !files.normal_format) {
            throw SurfaceError(map.name + " is a normal map: say whether its green is opengl (up) or directx (down)");
        }
        if (files.size == 0) size = std::max({size, map.image.width, map.image.height});
    }
    CheckSheet(size, files.padding);
    const Surface from = ReadSurface(files.from, files.from_unit_cm), to = ReadSurface(files.to, files.to_unit_cm);
    const double within = files.within_cm.value_or(Diagonal(from) / 50.0);
    Check("the search distance", within, 1e-6, 1e6);
    const std::int32_t from_material = MaterialIndex(from, files.from_material), to_material = MaterialIndex(to, files.to_material);
    TransferResult result = Transfer({from, to, from_material, to_material, size, files.padding, within, files.normal_format == "directx"}, maps);

    fs::create_directories(files.out);
    for (std::size_t m = 0; m < maps.size(); ++m) uv::WriteFile(files.out / uv::FromUtf8(maps[m].name), result.pngs[m]);
    Object report = std::move(result.report);
    report["schema"] = "uzpainter/transfer-report/1";
    report["from"] = Object{{"mesh", uv::Utf8(files.from.filename())}, {"material", MaterialName(from, from_material)}};
    report["to"] = Object{{"mesh", uv::Utf8(files.to.filename())}, {"material", MaterialName(to, to_material)}};
    uv::WriteFile(files.out / "transfer-report.json", core::json::WriteCanonical(report) + "\n");
    return report;
}

}  // namespace uzp::surface
