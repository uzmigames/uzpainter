#include "bake/bake_plan.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bake/bake_accounting.h"
#include "bake/embree_baker.h"
#include "bake/gpu_rays.h"
#include "bake/mesh_inputs.h"
#include "bake/nearest_texel.h"
#include "bake/ray_reach.h"
#include "evaluator/parallel.h"
#include "export/png_writer.h"
#include "mesh/mesh_import.h"
#include "python/plan_reader.h"
#include "render/engine_thread.h"
#include "surface/ids.h"
#include "uv/files.h"
#include "uv/unwrap.h"
#include "uzp_core/manifest/sha256.h"
#include "uzp_core/types/errors.h"

namespace uzp::bake {

namespace {

namespace json = core::json;
namespace fs = std::filesystem;
using core::ValueError;

/// Every map a plan may ask for; without `maps` it gets those before Height.
constexpr std::array kMaps{MeshMapUsage::Normal, MeshMapUsage::AO, MeshMapUsage::WorldSpaceNormal, MeshMapUsage::Position,
                           MeshMapUsage::Curvature, MeshMapUsage::Thickness, MeshMapUsage::ID, MeshMapUsage::Height};
/// Without limits, the share of the texels left out of the range of Height at each end.
constexpr double kHeightOutliers = 5e-4;
/// How far a material's colour may be from its legend's, in codes: what an 8-bit file rounds.
constexpr int kColourSlip = 2;

using Codes = std::array<std::uint8_t, 3>;

struct Plan {
    std::string name;
    fs::path mesh;
    std::optional<std::string> texture_set;
    std::vector<fs::path> high;
    std::optional<fs::path> legend, labels, parts;
    std::uint32_t size = 4096;
    std::vector<RayReach> rays;  ///< centimetres
    std::map<std::string, std::vector<std::string>> kin;
    std::optional<std::string> loose;
    bool own_first = false;
    std::vector<MeshMapUsage> maps{kMaps.begin(), kMaps.end() - 1};
    std::optional<RayReach> height;                 ///< how far Height goes out of the low and into it, centimetres
    std::map<std::string, RayReach> height_of;      ///< the same for the parts of one region
    std::uint32_t padding = 24;
    BakeRequest settings;  ///< of the rays of each map
};

struct Reader : python::PlanReader {
    const json::Value* Required(const json::Object& plan, const char* key) {
        const json::Value* value = Member(plan, key);
        if (value == nullptr) Problem("the plan", std::string("'") + key + "' is missing");
        return value;
    }
    std::optional<std::string> TextOf(const json::Value* value, const std::string& where) {
        if (value == nullptr) return std::nullopt;
        if (value->IsString() && !std::get<std::string>(value->data).empty()) return std::get<std::string>(value->data);
        Problem(where, "must be a text");
        return std::nullopt;
    }
    std::optional<fs::path> FileOf(const json::Value* value, const std::string& where) {
        const std::optional<std::string> text = TextOf(value, where);
        if (!text) return std::nullopt;
        const fs::path file = (folder / uv::FromUtf8(*text)).lexically_normal();
        if (!fs::is_regular_file(file)) Problem(where, "there is no file " + uv::Utf8(file));
        return file;
    }
    std::optional<double> Centimetres(const json::Value& value, const std::string& where, bool none = false) {
        const double number = value.IsNumber() ? Real(value) : -1.0;
        if (std::isfinite(number) && (number > 0.0 || (none && number == 0.0))) return number;
        Problem(where, "must be a number of centimetres above 0");
        return std::nullopt;
    }
    std::vector<std::string> TextsOf(const json::Value& value, const std::string& where) {
        std::vector<std::string> out;
        if (!value.IsArray()) {
            Problem(where, "must be a list of names");
            return out;
        }
        for (const json::Value& item : std::get<json::Array>(value.data)) {
            if (const std::optional<std::string> text = TextOf(&item, where)) out.push_back(*text);
        }
        return out;
    }
    void Rays(const json::Value* value, std::vector<RayReach>& out) {
        if (value == nullptr) return;
        const std::string where = "rays_cm";
        if (!value->IsArray() || std::get<json::Array>(value->data).empty()) {
            Problem(where, "must be a list of distances, or of pairs [in front, behind]");
            return;
        }
        for (const json::Value& ray : std::get<json::Array>(value->data)) {
            if (ray.IsArray() && std::get<json::Array>(ray.data).size() == 2) {
                const json::Array& pair = std::get<json::Array>(ray.data);
                const std::optional<double> front = Centimetres(pair[0], where, true), behind = Centimetres(pair[1], where, true);
                if (front && behind) out.push_back({static_cast<float>(*front), static_cast<float>(*behind)});
            } else if (const std::optional<double> both = Centimetres(ray, where)) {
                out.push_back({static_cast<float>(*both), static_cast<float>(*both)});
            }
        }
    }
    /// How far Height goes: a distance for both sides of the low, or [outward, inward].
    std::optional<RayReach> Limit(const json::Value& value, const std::string& where) {
        const bool pair = value.IsArray() && std::get<json::Array>(value.data).size() == 2;
        const json::Value& out = pair ? std::get<json::Array>(value.data)[0] : value;
        const json::Value& in = pair ? std::get<json::Array>(value.data)[1] : value;
        for (const json::Value* side : {&out, &in}) {
            if (side->IsNumber() && std::isfinite(Real(*side)) && Real(*side) >= 0.0) continue;
            Problem(where, "must be a number of centimetres, 0 or more, or a pair [outward, inward]");
            return std::nullopt;
        }
        return RayReach{static_cast<float>(Real(out)), static_cast<float>(Real(in))};
    }
    /// The distance `key` and the number of rays of the member `map`, over what they are by default.
    void MapRays(const json::Object& plan, const char* map, const char* key, float& distance, std::uint32_t& rays, float* spread = nullptr) {
        const json::Value* value = Member(plan, map);
        if (value == nullptr) return;
        const json::Object* given = spread ? ObjectAt(*value, map, {key, "rays", "spread"}) : ObjectAt(*value, map, {key, "rays"});
        if (given == nullptr) return;
        const std::string where = map;
        if (const json::Value* length = Member(*given, key)) {
            if (const std::optional<double> number = Centimetres(*length, where + "." + key)) distance = static_cast<float>(*number);
        }
        if (const json::Value* count = Member(*given, "rays")) {
            if (const std::optional<double> number = NumberAt(*count, where + ".rays", 1, 1024)) rays = static_cast<std::uint32_t>(*number);
        }
        if (const json::Value* angle = spread ? Member(*given, "spread") : nullptr) {
            if (const std::optional<double> number = NumberAt(*angle, where + ".spread", 0, 180)) *spread = static_cast<float>(*number);
        }
    }
};

Plan ReadPlan(const BakePlanRequest& request) {
    json::Value document;
    try {
        document = json::Parse(uv::ReadFile(request.plan));
    } catch (const json::ParseError& error) {
        throw ValueError(uv::Utf8(request.plan) + ": byte " + std::to_string(error.offset()) + ": " + error.what());
    }
    Plan out;
    Reader read;
    read.folder = fs::absolute(request.plan).parent_path();
    const json::Object* plan = read.ObjectAt(document, "the plan",
                                             {"schema", "comment", "name", "mesh", "texture_set", "high", "legend", "labels", "parts", "size", "rays_cm",
                                              "average_normals", "kin", "loose", "own_first", "ao", "curvature", "thickness", "normal_format", "maps", "height", "padding"});
    const std::string title = uv::Utf8(request.plan) + " cannot be baked:";
    if (plan == nullptr) read.Finish(title);
    if (read.TextOf(read.Required(*plan, "schema"), "schema").value_or("") != kBakePlanSchema) read.Problem("schema", std::string("must be ") + kBakePlanSchema);
    out.name = read.TextOf(read.Required(*plan, "name"), "name").value_or("");
    if (out.name.find_first_of("<>:\"/\\|?*") != std::string::npos) read.Problem("name", "it begins the names of the files and has a character no file name has");
    out.mesh = read.FileOf(read.Required(*plan, "mesh"), "mesh").value_or("");
    out.texture_set = read.TextOf(read.Member(*plan, "texture_set"), "texture_set");
    if (const json::Value* high = read.Required(*plan, "high")) {
        const json::Array one{*high};
        const json::Array& list = high->IsArray() ? std::get<json::Array>(high->data) : one;
        for (const json::Value& file : list) {
            if (const std::optional<fs::path> path = read.FileOf(&file, "high")) out.high.push_back(*path);
        }
        if (list.empty()) read.Problem("high", "lists no file");
    }
    out.legend = read.FileOf(read.Member(*plan, "legend"), "legend");
    out.labels = read.FileOf(read.Member(*plan, "labels"), "labels");
    if (out.labels && !out.legend) read.Problem("labels", "they are places in a legend: give 'legend' too");
    out.parts = read.FileOf(read.Member(*plan, "parts"), "parts");
    if (const json::Value* size = read.Member(*plan, "size")) {
        if (const std::optional<double> side = read.NumberAt(*size, "size", 128, 4096)) out.size = static_cast<std::uint32_t>(*side);
    }
    if (request.size) out.size = *request.size;
    if (!std::has_single_bit(out.size) || out.size < 128 || out.size > 4096) read.Problem("size", "must be a power of two from 128 to 4096");
    read.Rays(read.Required(*plan, "rays_cm"), out.rays);
    if (const json::Value* kin = read.Member(*plan, "kin")) {
        if (const json::Object* given = read.ObjectAt(*kin, "kin", {})) {
            for (const auto& [material, others] : *given) out.kin[material] = read.TextsOf(others, "kin." + material);
        }
    }
    out.loose = read.TextOf(read.Member(*plan, "loose"), "loose");
    if (const json::Value* own = read.Member(*plan, "own_first")) {
        if (own->IsBool()) out.own_first = std::get<bool>(own->data);
        else read.Problem("own_first", "is true or false");
    }
    if ((out.loose || out.own_first || !out.kin.empty()) && !out.parts) read.Problem("parts", "'kin', 'loose' and 'own_first' need the parts of the mesh, each with its 'material'");

    BakeRequest& s = out.settings;
    s.detail.average_normals = true;
    if (const json::Value* smooth = read.Member(*plan, "average_normals")) {
        if (smooth->IsBool()) s.detail.average_normals = std::get<bool>(smooth->data);
        else read.Problem("average_normals", "is true or false");
    }
    s.ao.min_distance = 1e-4f;
    s.ao.max_distance = 50.0f;
    s.curvature.secondary_rays = 16;
    s.curvature.sampling_radius = 1.0f;
    s.curvature.auto_min_max = false;
    s.thickness.secondary_rays = 16;
    s.thickness.max_distance = 10.0f;
    s.thickness.spread_degrees = 30.0f;
    s.thickness.distribution = Distribution::Uniform;
    s.thickness.normalization = ThicknessNormalization::RelativeToRayDistances;
    s.curvature.relative_to_bounding_box = s.thickness.relative_to_bounding_box = false;
    read.MapRays(*plan, "ao", "distance_cm", s.ao.max_distance, s.ao.secondary_rays);
    read.MapRays(*plan, "curvature", "radius_cm", s.curvature.sampling_radius, s.curvature.secondary_rays);
    read.MapRays(*plan, "thickness", "distance_cm", s.thickness.max_distance, s.thickness.secondary_rays, &s.thickness.spread_degrees);
    s.position.normalization = PositionNormalization::BBox;
    s.normal.tangent_space = core::TangentSpace::PerFragment;
    if (const std::optional<std::string> format = read.TextOf(read.Member(*plan, "normal_format"), "normal_format")) {
        if (*format == "directx") s.normal.format = core::NormalMapFormat::DirectX;
        else if (*format != "opengl") read.Problem("normal_format", "is opengl or directx");
    }
    if (const json::Value* maps = read.Member(*plan, "maps")) {
        out.maps.clear();
        for (const std::string& name : read.TextsOf(*maps, "maps")) {
            const auto usage = std::ranges::find_if(kMaps, [&](MeshMapUsage each) { return name == UsageName(each); });
            if (usage == kMaps.end()) read.Problem("maps", "there is no map " + name + ": they are Normal, AO, WorldSpaceNormal, Position, Curvature, Thickness, ID and Height");
            else if (std::ranges::find(out.maps, *usage) == out.maps.end()) out.maps.push_back(*usage);
        }
        if (out.maps.empty()) read.Problem("maps", "lists no map");
    }
    const bool height = std::ranges::find(out.maps, MeshMapUsage::Height) != out.maps.end();
    if (height) s.height.normalization = std::nullopt;  // the bake gives centimetres, `HeightSheet` the codes
    if (const json::Value* given = read.Member(*plan, "height")) {
        if (!height) read.Problem("height", "is of the map Height, which 'maps' does not list");
        if (const json::Object* limits = read.ObjectAt(*given, "height", {"limit_cm", "regions"})) {
            if (const json::Value* limit = read.Required(*limits, "limit_cm")) out.height = read.Limit(*limit, "height.limit_cm");
            if (const json::Value* regions = read.Member(*limits, "regions")) {
                if (!out.parts) read.Problem("parts", "'height.regions' needs the parts of the mesh, each with its 'material'");
                if (const json::Object* each = read.ObjectAt(*regions, "height.regions", {})) {
                    for (const auto& [name, limit] : *each) {
                        if (const std::optional<RayReach> own = read.Limit(limit, "height.regions." + name)) out.height_of[name] = *own;
                    }
                }
            }
        }
    }
    if (const json::Value* padding = read.Member(*plan, "padding")) {
        if (const std::optional<double> texels = read.NumberAt(*padding, "padding", 0, 256)) out.padding = static_cast<std::uint32_t>(*texels);
    }
    read.Finish(title);
    return out;
}

/// A file read or written, for the report.
json::Object FileRecord(const fs::path& path, const std::string& bytes) {
    return {{"file", uv::Utf8(path)}, {"sha256", core::Sha256Hex(bytes)}};
}

struct Meshes {
    mesh::TexturingMesh low_file;
    std::uint32_t material = 0;
    std::vector<BakeMesh> low, high;
    surface::Palette palette;  ///< empty when neither a legend nor the high mesh gives colours
    std::shared_ptr<const RegionRules> regions;
    std::vector<std::string> part_names;
    std::vector<std::vector<std::int32_t>> part_of;  ///< [low mesh][triangle]: its place in `part_names`
    json::Object inputs;
};

std::string Listed(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& name : names) out += (out.empty() ? "" : ", ") + name;
    return out;
}

void ReadLow(const Plan& plan, Meshes& out) {
    const std::string bytes = uv::ReadFile(plan.mesh);
    out.inputs["mesh"] = FileRecord(plan.mesh, bytes);
    out.low_file = mesh::ImportMesh(bytes, uv::Utf8(plan.mesh.filename()), {}, plan.mesh.parent_path()).mesh;
    std::vector<std::string> names;
    for (const mesh::Material& material : out.low_file.materials) names.push_back(material.name);
    const auto found = plan.texture_set ? std::ranges::find(names, *plan.texture_set) : names.begin();
    if (found == names.end() || (!plan.texture_set && names.size() > 1)) {
        throw ValueError("texture_set: " + (plan.texture_set ? "the mesh has no material " + *plan.texture_set : std::string("the mesh has several materials")) +
                         "; it has " + Listed(names));
    }
    out.material = out.low_file.materials[static_cast<std::size_t>(found - names.begin())].index;
    out.low = LowParts(out.low_file, out.material, true);
}

/// The high meshes in the unit of the low one, each triangle with the colour of its region.
void ReadHigh(const Plan& plan, Meshes& out) {
    json::Array files;
    std::vector<std::pair<std::string, Codes>> materials;
    for (const fs::path& path : plan.high) {
        const std::string bytes = uv::ReadFile(path);
        files.push_back(FileRecord(path, bytes));
        const mesh::TexturingMesh file = ReadBakeMeshFile(bytes, uv::Utf8(path.filename()), [&](const std::string&, const fs::path& beside) {
            return uv::ReadFile(path.parent_path() / beside);
        });
        const auto scale = static_cast<float>(file.units.scale_to_internal / out.low_file.units.scale_to_internal);
        for (BakeMesh& high : HighMeshes(file)) {
            if (scale != 1.0f) {
                for (Float3& p : high.positions) p = {p.x * scale, p.y * scale, p.z * scale};
            }
            out.high.push_back(std::move(high));
        }
        for (const mesh::Material& material : file.materials) {
            if (!material.colour) continue;
            Codes codes{};
            for (std::size_t c = 0; c < 3; ++c) codes[c] = static_cast<std::uint8_t>(std::lround(255.0f * std::clamp((*material.colour)[c], 0.0f, 1.0f)));
            materials.emplace_back(material.name, codes);
        }
    }
    out.inputs["high"] = std::move(files);
    if (out.high.empty()) throw ValueError("high: there is no triangle in it");
    if (plan.legend) {
        out.inputs["legend"] = FileRecord(*plan.legend, uv::ReadFile(*plan.legend));
        out.palette = surface::ReadLegend(*plan.legend);
    } else {
        for (const auto& [name, codes] : materials) {
            if (std::ranges::find(out.palette.names, name) != out.palette.names.end()) continue;
            if (std::ranges::find(out.palette.colours, codes) != out.palette.colours.end()) continue;
            out.palette.names.push_back(name);
            out.palette.colours.push_back(codes);
        }
    }
    if (!plan.labels) return;
    out.inputs["labels"] = FileRecord(*plan.labels, uv::ReadFile(*plan.labels));
    const std::vector<std::int32_t> labels = surface::ReadLabels(*plan.labels);
    std::size_t triangles = 0;
    for (const BakeMesh& high : out.high) triangles += high.indices.size() / 3;
    if (labels.size() != triangles) {
        throw ValueError("labels: there are " + std::to_string(labels.size()) + " and the high mesh has " + std::to_string(triangles) + " triangles");
    }
    std::size_t next = 0;
    for (BakeMesh& high : out.high) {
        high.triangle_colours.resize(high.indices.size() / 3);
        for (Codes& codes : high.triangle_colours) {
            const std::int32_t label = labels[next++];
            if (label < 0 || static_cast<std::size_t>(label) >= out.palette.names.size()) {
                throw ValueError("labels: the one of triangle " + std::to_string(next - 1) + " is not a place in the legend, which has " +
                                 std::to_string(out.palette.names.size()));
            }
            codes = out.palette.colours[static_cast<std::size_t>(label)];
        }
    }
}

/// The region with the colour `codes`; none when it is not one of the palette.
std::optional<std::uint16_t> RegionOf(const surface::Palette& palette, const Codes& codes) {
    for (std::size_t i = 0; i < palette.colours.size(); ++i) {
        int away = 0;
        for (std::size_t c = 0; c < 3; ++c) away = std::max(away, std::abs(static_cast<int>(palette.colours[i][c]) - static_cast<int>(codes[c])));
        if (away <= kColourSlip) return static_cast<std::uint16_t>(i);
    }
    return std::nullopt;
}

/// The rules of the regions, from what each part of the low mesh is made of.
std::shared_ptr<const RegionRules> RulesOf(const Plan& plan, const std::vector<uv::PartSpec>& parts, const Meshes& meshes) {
    const surface::Palette& palette = meshes.palette;
    const std::size_t count = palette.names.size();
    if (count == 0) throw ValueError("legend: the parts name their materials, and neither a legend nor the high mesh gives any");
    std::vector<std::string> problems;
    const auto region = [&](const std::string& name, const std::string& where) -> std::uint16_t {
        const auto found = std::ranges::find(palette.names, name);
        if (found != palette.names.end()) return static_cast<std::uint16_t>(found - palette.names.begin());
        problems.push_back(where + ": no region is called " + name);
        return 0;
    };
    auto rules = std::make_shared<RegionRules>();
    rules->fits.assign(count, std::vector<std::uint8_t>(count, 0));
    for (std::size_t i = 0; i < count; ++i) rules->fits[i][i] = 1;
    std::vector<std::uint16_t> material;
    for (const uv::PartSpec& part : parts) material.push_back(region(part.material, "parts: " + part.name));
    for (const auto& [name, others] : plan.kin) {
        const std::uint16_t own = region(name, "kin");
        for (const std::string& other : others) rules->fits[own][region(other, "kin." + name)] = 1;
    }
    if (plan.loose) rules->loose = region(*plan.loose, "loose");
    rules->own_first = plan.own_first;
    if (!problems.empty()) throw ValueError(Listed(problems) + "; the regions are " + Listed(palette.names));
    for (const std::vector<std::int32_t>& own : meshes.part_of) {
        std::vector<std::uint16_t>& to = rules->low.emplace_back();
        for (const std::int32_t part : own) to.push_back(material[static_cast<std::size_t>(part)]);
    }
    for (const BakeMesh& high : meshes.high) {
        if (high.triangle_colours.empty()) throw ValueError("high: '" + high.name + "' has a material without a colour, which tells its region; give 'labels'");
        std::vector<std::uint16_t>& to = rules->high.emplace_back();
        Codes last = high.triangle_colours.front();
        std::optional<std::uint16_t> found = RegionOf(palette, last);
        for (const Codes& codes : high.triangle_colours) {
            if (codes != last) {
                last = codes;
                found = RegionOf(palette, codes);
            }
            if (!found) {
                throw ValueError("high: '" + high.name + "' has the colour " + std::to_string(codes[0]) + ", " + std::to_string(codes[1]) + ", " +
                                 std::to_string(codes[2]) + ", which the legend does not have");
            }
            to.push_back(*found);
        }
    }
    return rules;
}

/// The parts of the low mesh and, when they say what they are made of, the rules of the regions.
void ReadParts(const Plan& plan, Meshes& out) {
    if (!plan.parts) return;
    const std::string bytes = uv::ReadFile(*plan.parts);
    out.inputs["parts"] = FileRecord(*plan.parts, bytes);
    const uv::PartsFile parts = uv::ReadPartsFile(bytes);
    if (parts.face_part.size() != out.low_file.TriangleCount()) {
        throw ValueError("parts: the file is of " + std::to_string(parts.face_part.size()) + " faces and the mesh has " + std::to_string(out.low_file.TriangleCount()));
    }
    std::size_t face = 0;
    for (const mesh::Object& object : out.low_file.objects) {
        std::vector<std::int32_t> own;
        for (const mesh::Triangle& triangle : object.triangles) {
            const std::int32_t part = parts.face_part[face++];
            if (static_cast<std::size_t>(part) >= parts.parts.size()) {
                throw ValueError("parts: face_part names part " + std::to_string(part) + " of " + std::to_string(parts.parts.size()));
            }
            if (out.low_file.corners[triangle.corners[0]].material == out.material) own.push_back(part);
        }
        if (!own.empty()) out.part_of.push_back(std::move(own));
    }
    std::vector<std::string> without;
    for (const uv::PartSpec& part : parts.parts) {
        out.part_names.push_back(part.name);
        if (part.material.empty()) without.push_back(part.name);
    }
    const bool wanted = plan.loose || plan.own_first || !plan.kin.empty() || !plan.height_of.empty();
    if (without.size() == parts.parts.size() && !wanted) return;
    if (!without.empty()) throw ValueError("parts: these have no 'material': " + Listed(without));
    out.regions = RulesOf(plan, parts.parts, out);
}

/// The map `usage` of `result`: each texel that `from` gives a hit has that hit's value.
exporter::PngImage Sheet(const BakeResult& result, MeshMapUsage usage, const std::vector<std::uint32_t>& from) {
    const std::vector<std::uint16_t>* hits = nullptr;
    const std::vector<std::uint16_t>* others = nullptr;  // where there is none; zero without it
    exporter::PngImage image{result.width, result.height, 3, 16, {}};
    if (usage == MeshMapUsage::Normal) {
        hits = &result.normal_raw;
    } else if (usage == MeshMapUsage::AO) {
        hits = &result.ao_raw;
        image.channels = 1;
    } else if (usage == MeshMapUsage::ID) {
        image.bitDepth = 8;
    } else {
        const ProductionMap& map = result.production_maps.at(usage);
        hits = &map.raw;
        others = &map.map;
        image.channels = map.channels;
    }
    const std::size_t channels = image.channels;
    const std::array<std::uint16_t, 3> flat = NeutralNormalCodes(result.normal_format);
    image.samples.resize(from.size() * channels);
    evaluator::ForEachRange(from.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t t = first; t < last; ++t) {
            for (std::size_t c = 0; c < channels; ++c) {
                std::uint16_t code = 0;
                if (from[t] != kNoTexel) {
                    const std::size_t at = from[t] * channels + c;
                    code = hits ? (*hits)[at] : result.id_colours_raw[at];
                } else if (usage == MeshMapUsage::Normal) {
                    code = flat[c];
                } else if (others) {
                    code = (*others)[t * channels + c];
                }
                image.samples[t * channels + c] = code;
            }
        }
    });
    return image;
}

/// `of` over `whole`, to a millionth.
double Share(std::uint64_t of, std::uint64_t whole) {
    return whole == 0 ? 0.0 : std::round(1e6 * static_cast<double>(of) / static_cast<double>(whole)) / 1e6;
}

/// Height in 16 bits, 1 the outermost point and 0 the deepest, and what the report says of it. A hit beyond the limits
/// met something else, the root of a fin or the bottom of a fold, and takes the height next to it as a miss does.
exporter::PngImage HeightSheet(const Plan& plan, const Meshes& meshes, const BakeResult& result, const std::vector<std::uint8_t>& hit,
                               json::Object& about) {
    const std::vector<float>& cm = result.height_map;
    std::vector<RayReach> limits;  // by region
    RayReach range{};              // the widest of them
    if (plan.height) {
        range = *plan.height;
        limits.assign(std::max<std::size_t>(meshes.palette.names.size(), 1), *plan.height);
        for (const auto& [name, own] : plan.height_of) {
            const auto found = std::ranges::find(meshes.palette.names, name);
            if (found == meshes.palette.names.end()) throw ValueError("height.regions: no region is called " + name + "; the regions are " + Listed(meshes.palette.names));
            limits[static_cast<std::size_t>(found - meshes.palette.names.begin())] = own;
            range = {std::max(range.max_height, own.max_height), std::max(range.max_depth, own.max_depth)};
        }
        if (!(range.max_height + range.max_depth > 0.0f)) throw ValueError("height: every limit is 0, which leaves no relief");
    }
    std::vector<float> met;
    for (std::size_t t = 0; t < cm.size(); ++t) {
        if (hit[t]) met.push_back(cm[t]);
    }
    const auto at = [&met](double share) {
        if (met.empty()) return 0.0f;
        const auto place = met.begin() + static_cast<std::ptrdiff_t>(share * static_cast<double>(met.size() - 1));
        std::ranges::nth_element(met, place);
        return *place;
    };
    const float deepest = at(kHeightOutliers), outermost = at(1.0 - kHeightOutliers);
    if (!plan.height) range = {outermost, -deepest};
    const auto limit = [&](std::size_t t) -> const RayReach& {
        if (plan.height_of.empty()) return limits.empty() ? range : limits.front();
        return limits[meshes.regions->low[result.texel_part[t]][result.texel_triangle[t]]];
    };
    std::vector<std::uint8_t> holds(cm.size());
    evaluator::ForEachRange(cm.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t t = first; t < last; ++t) holds[t] = hit[t] && cm[t] <= limit(t).max_height && cm[t] >= -limit(t).max_depth;
    });
    const std::vector<std::uint32_t> from = NearestTexels(holds, result.width, result.height, plan.padding);
    const double low = -static_cast<double>(range.max_depth), depth = static_cast<double>(range.max_height) - low;
    exporter::PngImage image{result.width, result.height, 1, 16, {}};
    image.samples.resize(cm.size());
    evaluator::ForEachRange(cm.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t t = first; t < last; ++t) {
            double value = from[t] != kNoTexel ? cm[from[t]] : hit[t] ? cm[t] : 0.0;
            if (hit[t]) value = std::clamp(value, -static_cast<double>(limit(t).max_depth), static_cast<double>(limit(t).max_height));
            image.samples[t] = static_cast<std::uint16_t>(std::lround(65535.0 * (depth > 0.0 ? std::clamp((value - low) / depth, 0.0, 1.0) : 1.0)));
        }
    });
    const auto centimetres = [](double value) { return std::round(1e4 * value) / 1e4; };
    about["depth_cm"] = centimetres(depth);
    about["white_cm"] = centimetres(static_cast<double>(range.max_height));
    about["found_cm"] = json::Array{centimetres(static_cast<double>(deepest)), centimetres(static_cast<double>(outermost))};
    about["beyond_the_limits"] = Share(met.size() - static_cast<std::size_t>(std::ranges::count(holds, std::uint8_t{1})), met.size());
    return image;
}

json::Value Number(std::uint64_t value) { return json::Value(static_cast<std::int64_t>(value)); }

/// What the rays met, over all and by part of the low mesh.
json::Object Counted(const Plan& plan, const Meshes& meshes, const BakeResult& result, const std::vector<std::uint32_t>& from) {
    struct Count {
        std::uint64_t texels = 0, hits = 0, further = 0, other = 0;
    };
    Count all;
    std::vector<Count> parts(meshes.part_names.size());
    std::vector<std::uint64_t> reaches(plan.rays.size());
    std::vector<std::uint64_t> shown(meshes.palette.names.size());
    std::uint64_t filled = 0;
    const bool id = !result.id_colours_raw.empty();
    Codes last{};
    std::optional<std::uint16_t> region = RegionOf(meshes.palette, last);
    for (std::size_t t = 0; t < result.texel_class.size(); ++t) {
        const auto cls = static_cast<TexelClass>(result.texel_class[t]);
        if (cls == TexelClass::Uncovered) continue;
        Count one{1, 0, 0, 0};
        if (cls == TexelClass::StraightHit) {
            one.hits = 1;
            const std::uint8_t reach = result.reach.empty() ? 0 : result.reach[t];
            ++reaches[reach];
            one.further = reach > 0;
            if (id) {
                const Codes codes{result.id_colours_raw[3 * t], result.id_colours_raw[3 * t + 1], result.id_colours_raw[3 * t + 2]};
                if (codes != last) {
                    last = codes;
                    region = RegionOf(meshes.palette, codes);
                }
                if (region) ++shown[*region];
                if (region && meshes.regions) one.other = meshes.regions->fits[meshes.regions->low[result.texel_part[t]][result.texel_triangle[t]]][*region] == 0;
            }
        } else if (from[t] != kNoTexel) {
            ++filled;
        }
        const auto add = [&one](Count& to) {
            to.texels += one.texels;
            to.hits += one.hits;
            to.further += one.further;
            to.other += one.other;
        };
        add(all);
        if (!parts.empty()) add(parts[static_cast<std::size_t>(meshes.part_of[result.texel_part[t]][result.texel_triangle[t]])]);
    }
    json::Object out{{"texels", Number(all.texels)},
                     {"hit_fraction", Share(all.hits, all.texels)},
                     {"hit_fraction_first_ray", Share(reaches.front(), all.texels)},
                     {"without_hit", Number(all.texels - all.hits)},
                     {"without_hit_filled", Number(filled)}};
    json::Array rays;
    for (std::size_t r = 0; r < reaches.size(); ++r) {
        const auto centimetres = [](float value) { return std::round(1e4 * static_cast<double>(value)) / 1e4; };
        rays.push_back(json::Object{{"front_cm", centimetres(plan.rays[r].max_height)},
                                    {"behind_cm", centimetres(plan.rays[r].max_depth)},
                                    {"texels", Number(reaches[r])}});
    }
    out["rays"] = std::move(rays);
    if (plan.loose) out["loose_sheet_in_front"] = Number(result.loose_texels);
    if (id && !shown.empty()) {
        json::Array missing;
        for (std::size_t i = 0; i < shown.size(); ++i) {
            if (shown[i] == 0) missing.push_back(meshes.palette.names[i]);
        }
        out["regions"] = Number(shown.size());
        out["regions_missing"] = std::move(missing);
        if (meshes.regions) out["of_its_own_region"] = Share(all.hits - all.other, all.hits);
    }
    if (!parts.empty()) {
        json::Object by_part;
        for (std::size_t p = 0; p < parts.size(); ++p) {
            const Count& c = parts[p];
            if (c.texels == 0) continue;
            json::Object entry{{"texels", Number(c.texels)}, {"hit", Share(c.hits, c.texels)}, {"by_a_longer_ray", Number(c.further)}};
            if (id && meshes.regions) entry["of_another_region"] = Share(c.other, c.hits);
            by_part[meshes.part_names[p]] = std::move(entry);
        }
        out["parts"] = std::move(by_part);
    }
    return out;
}

/// The baker of the process (Embree is loaded once).
EmbreeBaker& Baker() {
    static EmbreeBaker* baker = new EmbreeBaker();
    return *baker;
}

}  // namespace

json::Object BakeFromPlan(const BakePlanRequest& request) {
    using Clock = std::chrono::steady_clock;
    Clock::time_point start = Clock::now();
    json::Object seconds;
    const auto lap = [&](const char* step) {
        const Clock::time_point now = Clock::now();
        seconds[step] = std::round(10.0 * std::chrono::duration<double>(now - start).count()) / 10.0;
        start = now;
    };
    const Plan plan = ReadPlan(request);
    Meshes meshes;
    ReadLow(plan, meshes);
    ReadHigh(plan, meshes);
    ReadParts(plan, meshes);
    lap("read");

    BakeRequest bake = plan.settings;
    bake.texture_set = meshes.low_file.materials.at(meshes.material).name;
    bake.usages = plan.maps;
    bake.scale_to_internal = meshes.low_file.units.scale_to_internal;
    bake.project_bounds = SceneBounds(meshes.low_file);
    bake.output_size_log2[0] = bake.output_size_log2[1] = static_cast<std::uint32_t>(std::countr_zero(plan.size));
    bake.detail.low_as_high = false;
    bake.detail.ignore_backface = true;
    bake.detail.max_height = plan.rays.front().max_height;
    bake.detail.max_depth = plan.rays.front().max_depth;
    bake.further.assign(plan.rays.begin() + 1, plan.rays.end());
    bake.regions = meshes.regions;
    bake.production = true;
    bake.keep_triangles = !meshes.part_names.empty();
    for (const BakeMesh& mesh : meshes.low) bake.low.push_back(&mesh);
    for (const BakeMesh& mesh : meshes.high) bake.high.push_back(&mesh);
    bake.rays = GpuRays([backend = request.backend] {
        render::EngineOptions options;
        options.device.backend = backend;
        return std::make_shared<render::Engine>(options);
    });
    const JobHandle job = Baker().bake(bake);
    job.wait();
    const BakeResult& result = job.result();
    lap("bake");

    std::vector<std::uint8_t> hit(result.texel_class.size());
    evaluator::ForEachRange(hit.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t t = first; t < last; ++t) hit[t] = result.texel_class[t] == static_cast<std::uint8_t>(TexelClass::StraightHit);
    });
    const std::vector<std::uint32_t> from = NearestTexels(hit, result.width, result.height, plan.padding);
    json::Object report{{"schema", "uzpainter/bake-report/1"},
                        {"name", plan.name},
                        {"texture_set", bake.texture_set},
                        {"size", Number(plan.size)},
                        {"cast_by", result.ray_device.empty() ? std::string("processor") : result.ray_device}};
    report["inputs"] = std::move(meshes.inputs);
    report["triangles_without_uv_area"] = Number(TrianglesWithoutUvArea(meshes.low));
    report.merge(Counted(plan, meshes, result, from));
    json::Object maps;
    std::vector<std::pair<fs::path, std::string>> files;
    for (const MeshMapUsage usage : plan.maps) {
        json::Object about;
        const exporter::PngImage sheet = usage == MeshMapUsage::Height ? HeightSheet(plan, meshes, result, hit, about) : Sheet(result, usage, from);
        files.emplace_back(uv::FromUtf8(plan.name + "_" + UsageName(usage) + ".png"), exporter::EncodePngInBlocks(sheet));
        about.merge(FileRecord(files.back().first, files.back().second));
        maps[UsageName(usage)] = std::move(about);
    }
    report["maps"] = std::move(maps);
    lap("maps");
    fs::create_directories(request.out);
    for (const auto& [name, bytes] : files) uv::WriteFile(request.out / name, bytes);
    lap("write");
    report["seconds"] = std::move(seconds);
    uv::WriteFile(request.out / uv::FromUtf8(plan.name + "_bake.json"), json::WriteCanonical(json::Value(report)) + "\n");
    return report;
}

}  // namespace uzp::bake
