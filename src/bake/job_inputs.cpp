#include "bake/job_inputs.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <variant>

#include "bake/bake_publication.h"
#include "bake/baking_parameters.h"
#include "bake/baking_project.h"
#include "bake/mesh_inputs.h"
#include "mesh/mesh_import.h"
#include "uzp_core/manifest/json.h"
#include "uzp_core/manifest/sha256.h"
#include "uzp_core/types/errors.h"

namespace uzp::bake {

using core::NotYetSupported;
using core::ValueError;

namespace {

using Meshes = std::shared_ptr<const std::vector<BakeMesh>>;

/// The meshes a request points into.
struct OwnedMeshes {
    Meshes low;
    Meshes high;
    std::vector<BakeMesh> cage;
};

/// The last thing made from input files and the key that says from which: a script that bakes one map at
/// a time asks for the same meshes once a map.
template <typename T>
class LastMade {
public:
    std::shared_ptr<const T> Find(const std::string& key) const {
        std::lock_guard lock(mutex_);
        return value_ && key == key_ ? value_ : nullptr;
    }
    void Keep(std::string key, std::shared_ptr<const T> value) {
        std::lock_guard lock(mutex_);
        key_ = std::move(key);
        value_ = std::move(value);
    }

private:
    mutable std::mutex mutex_;
    std::string key_;
    std::shared_ptr<const T> value_;
};

/// High meshes over this many bytes are not kept.
constexpr std::size_t kKeptHigh = std::size_t{1} << 30;

std::size_t BytesOf(const std::vector<BakeMesh>& meshes) {
    const auto of = [](const auto& v) { return v.size() * sizeof(v[0]); };
    std::size_t bytes = 0;
    for (const BakeMesh& m : meshes) {
        bytes += of(m.positions) + of(m.normals) + of(m.uvs) + of(m.indices) + of(m.corner_tangents) + of(m.triangle_colours);
    }
    return bytes;
}

std::filesystem::path PathOfUtf8(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

std::string ReadFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw ValueError("cannot read the mesh file " + path.generic_string());
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

/// A mesh file a bake parameter names (`file:///<absolute path>`).
struct NamedFile {
    std::filesystem::path path;
    std::string name;
    std::string bytes;
    std::string sha256;
};

NamedFile ReadNamedFile(const std::string& url, const std::string& key, std::set<std::string>& read) {
    constexpr std::string_view kScheme = "file:///";
    if (url.compare(0, kScheme.size(), kScheme) != 0) {
        throw ValueError(key + ": '" + url + "' is not a file:/// URL of a mesh file");
    }
    NamedFile file;
    file.path = PathOfUtf8(url.substr(kScheme.size()));
    const std::u8string name = file.path.filename().u8string();
    file.name.assign(name.begin(), name.end());
    file.bytes = ReadFile(file.path);
    file.sha256 = core::Sha256Hex(file.bytes);
    read.insert(file.sha256);
    return file;
}

/// The mesh of `file`, read with its glTF buffers; `alone` turns false when there are any.
mesh::TexturingMesh MeshOf(const NamedFile& file, std::set<std::string>& read, bool& alone) {
    const std::filesystem::path directory = file.path.parent_path();
    const mesh::ExternalFileReader beside = [&](const std::string&, const std::filesystem::path& relative) {
        alone = false;
        std::string bytes = ReadFile(directory / relative);
        read.insert(core::Sha256Hex(bytes));
        return bytes;
    };
    return ReadBakeMeshFile(file.bytes, file.name, beside);
}

std::vector<std::string> Split(const std::string& joined) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= joined.size()) {
        const std::size_t bar = joined.find('|', start);
        const std::string part = joined.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
        if (!part.empty()) out.push_back(part);
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    return out;
}

/// What names the mesh `low` of `project` in a key; empty when it was read with files beside it,
/// which no key covers.
std::string KeyOf(const core::Project& project, const mesh::ImportResult& low) {
    if (!low.external_files.empty()) return {};
    return project.mesh->resource + core::json::WriteCanonical(core::json::Value(project.mesh->import_report));
}

/// `LowParts` of `low`, which `key` names (`KeyOf`).
Meshes PartsOf(const mesh::ImportResult& low, const std::string& key, std::uint32_t material, bool production) {
    static LastMade<std::vector<BakeMesh>> last;
    const std::string part = std::to_string(material) + (production ? " production " : " exact ") + key;
    if (Meshes kept = last.Find(part)) return kept;
    auto parts = std::make_shared<const std::vector<BakeMesh>>(LowParts(low.mesh, material, production));
    if (!key.empty()) last.Keep(part, parts);
    return parts;
}

/// The high meshes of the files `urls` names. The files are read at every call: their bytes say
/// whether the meshes kept from the last one are theirs.
Meshes HighOf(const std::string& urls, std::set<std::string>& read) {
    static LastMade<std::vector<BakeMesh>> last;
    std::vector<NamedFile> files;
    std::string key;
    for (const std::string& url : Split(urls)) {
        files.push_back(ReadNamedFile(url, "HipolyMesh", read));
        key += files.back().sha256 + files.back().name + "\n";
    }
    if (Meshes kept = last.Find(key)) return kept;
    std::vector<BakeMesh> high;
    bool alone = true;
    for (const NamedFile& file : files) {
        for (BakeMesh& m : HighMeshes(MeshOf(file, read, alone))) high.push_back(std::move(m));
    }
    auto meshes = std::make_shared<const std::vector<BakeMesh>>(std::move(high));
    if (alone && BytesOf(*meshes) <= kKeptHigh) last.Keep(key, meshes);
    return meshes;
}

}  // namespace

MeshMapUsage UsageNamed(const std::string& name) {
    for (int u = 0; u <= static_cast<int>(MeshMapUsage::Opacity); ++u) {
        const auto usage = static_cast<MeshMapUsage>(u);
        if (name == UsageName(usage)) return usage;
    }
    throw ValueError("no mesh map usage " + name);
}

PreparedBakes PrepareBakes(const core::Project& project, std::int64_t revision, const mesh::ResourceReader& read,
                           const std::vector<std::string>& texture_sets, const std::vector<MeshMapUsage>& usages) {
    const bool production = IsProductionProject(project);
    std::vector<std::string> names = texture_sets;
    if (names.empty()) {
        for (const core::TextureSet& set : project.texture_sets) {
            if (LoadBakeState(set).textureset_enabled) names.push_back(set.name);
        }
    }
    if (names.empty()) throw ValueError("the project has no texture set to bake");
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (std::find(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(i), names[i]) !=
            names.begin() + static_cast<std::ptrdiff_t>(i)) {
            throw ValueError("texture set '" + names[i] + "' is named twice");
        }
    }
    const BakingSession session = LoadBakingSession(project);
    // Every texture set and usage is checked before the mesh is read.
    std::vector<std::vector<MeshMapUsage>> chosen;
    for (const std::string& name : names) {
        const auto set = std::find_if(project.texture_sets.begin(), project.texture_sets.end(),
                                      [&](const core::TextureSet& s) { return s.name == name; });
        if (set == project.texture_sets.end()) throw ValueError("the project has no texture set '" + name + "'");
        std::vector<MeshMapUsage> enabled = usages;
        if (enabled.empty()) {
            for (const std::string& baker : LoadBakeState(*set).enabled_bakers) enabled.push_back(UsageNamed(baker));
        }
        for (MeshMapUsage usage : enabled) (void)PublishedFormat(usage, production);
        chosen.push_back(std::move(enabled));
    }

    PreparedBakes prepared;
    if (!project.mesh) throw ValueError("the project has no mesh to bake");
    const std::shared_ptr<const mesh::ImportResult> low_mesh = mesh::SharedMesh(project, read);
    const mesh::ImportResult& low = *low_mesh;
    const std::string low_key = KeyOf(project, low);
    prepared.input_resources.insert(project.mesh->resource);
    for (const mesh::ExternalFile& file : low.external_files) {
        prepared.input_resources.insert(core::Sha256Hex(file.bytes));
    }
    const BoundingBox bounds = SceneBounds(low.mesh);
    for (std::size_t s = 0; s < names.size(); ++s) {
        const core::TextureSet& set = *std::find_if(project.texture_sets.begin(), project.texture_sets.end(),
                                                    [&](const core::TextureSet& t) { return t.name == names[s]; });
        const auto material = std::find_if(low.mesh.materials.begin(), low.mesh.materials.end(),
                                           [&](const mesh::Material& m) { return m.name == set.material_id; });
        if (material == low.mesh.materials.end()) {
            throw ValueError("the mesh has no material '" + set.material_id + "' for texture set '" + set.name + "'");
        }
        const BakingParameters parameters = session.parameters(set.name);
        const std::map<std::string, Property> common = parameters.common();
        auto owned = std::make_shared<OwnedMeshes>();
        owned->low = PartsOf(low, low_key, material->index, production);
        BakeRequest base;
        base.input_revision = std::to_string(revision);
        base.usages = chosen[s];
        base.scale_to_internal = low.mesh.units.scale_to_internal;
        base.project_bounds = bounds;
        base.production = production;
        // What a relative distance is a fraction of is not recorded (`BoxSizeMetric`); production
        // projects take the box's largest extent, which one accepted bake of a creature measures
        // (decision 433).
        if (production) base.box_size_metric = BoxSizeMetric::LargestExtent;
        base.normal.tangent_space = project.settings.tangent_space;
        base.normal.format = project.settings.normal_map_format;
        if (!std::get<bool>(common.at("LowAsHigh").value())) {
            owned->high = HighOf(std::get<std::string>(common.at("HipolyMesh").value()), prepared.input_resources);
            if (owned->high->empty()) {
                throw ValueError("texture set '" + set.name + "' has no high poly mesh (HipolyMesh) and LowAsHigh is off");
            }
        }
        const std::string cage_mode = std::get<EnumLabel>(common.at("CageMode").value()).label;
        if (cage_mode == "Automatic (experimental)") {
            throw NotYetSupported("CageMode 'Automatic (experimental)': its cage is not established against the reference program "
                                  "(06-baking.md section 3; phase3.5_embree-bakers item 3.1, decision 323)");
        }
        if (cage_mode == "Custom file") {
            const std::string url = std::get<std::string>(common.at("CageMesh").value());
            if (url.empty()) throw ValueError("texture set '" + set.name + "' has CageMode Custom file and no CageMesh");
            bool alone = true;
            const NamedFile file = ReadNamedFile(url, "CageMesh", prepared.input_resources);
            owned->cage = CageParts(MeshOf(file, prepared.input_resources, alone), low.mesh, material->index);
        }
        BakeRequest request = RequestFromParameters(parameters, std::move(base)).request;
        for (const BakeMesh& m : *owned->low) request.low.push_back(&m);
        if (owned->high) {
            for (const BakeMesh& m : *owned->high) request.high.push_back(&m);
        }
        for (const BakeMesh& m : owned->cage) request.cage.push_back(&m);
        prepared.sets.push_back({std::move(request), std::move(owned)});
    }
    return prepared;
}

}  // namespace uzp::bake
