#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "mesh/import_error.h"
#include "mesh/mesh_write.h"

namespace uzp::mesh {

namespace {

using core::json::Array;
using Json = core::json::Object;

/// The rows that bring the file's scene to metres, x right, y up, z to the front.
Matrix4 ToMetres(const TexturingMesh& mesh) {
    const double metres = mesh.units.source_meters_per_unit > 0.0 ? mesh.units.source_meters_per_unit : 0.01;
    std::array<std::string, 3> axes{"+x", "+y", "+z"};
    if (const auto it = mesh.flags.format_details.find("axes"); it != mesh.flags.format_details.end()) {
        const auto& named = std::get<Json>(it->second.data);
        const std::array<const char*, 3> keys{"right", "up", "front"};
        for (std::size_t r = 0; r < 3; ++r) {
            const std::string& name = std::get<std::string>(named.at(keys[r]).data);
            if (name.size() == 2) axes[r] = name;
        }
    }
    Matrix4 out{};
    out[15] = 1.0;
    for (std::size_t r = 0; r < 3; ++r) {
        out[static_cast<std::size_t>(axes[r][1] - 'x') * 4 + r] = axes[r][0] == '-' ? -metres : metres;
    }
    return out;
}

Matrix4 Times(const Matrix4& a, const Matrix4& b) {
    Matrix4 out{};
    for (std::size_t c = 0; c < 4; ++c) {
        for (std::size_t r = 0; r < 4; ++r) {
            for (std::size_t k = 0; k < 4; ++k) out[4 * c + r] += a[4 * k + r] * b[4 * c + k];
        }
    }
    return out;
}

void Put(std::string& out, std::uint32_t value) {
    static_assert(std::endian::native == std::endian::little);
    out.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

}  // namespace

std::string WriteGlb(const TexturingMesh& mesh) {
    std::string buffer;
    Array views, accessors, meshes, nodes, roots, materials;
    const auto accessor = [&](const void* data, std::size_t size, std::size_t count, std::int64_t component,
                              const char* type, std::int64_t target) -> Json& {
        views.push_back(Json{{"buffer", 0},
                               {"byteLength", static_cast<std::int64_t>(size)},
                               {"byteOffset", static_cast<std::int64_t>(buffer.size())},
                               {"target", target}});
        buffer.append(static_cast<const char*>(data), size);
        accessors.push_back(Json{{"bufferView", static_cast<std::int64_t>(views.size() - 1)},
                                   {"componentType", component},
                                   {"count", static_cast<std::int64_t>(count)},
                                   {"type", type}});
        return std::get<Json>(accessors.back().data);
    };
    constexpr std::int64_t kFloat = 5126, kUint = 5125, kVertices = 34962, kIndices = 34963;

    for (const Material& material : mesh.materials) {
        Json surface{{"metallicFactor", 0}};
        if (material.colour) {
            Array colour;
            for (const float c : *material.colour) colour.push_back(std::clamp(static_cast<double>(c), 0.0, 1.0));
            colour.push_back(1.0);
            surface["baseColorFactor"] = std::move(colour);
        }
        materials.push_back(Json{{"name", material.name}, {"pbrMetallicRoughness", std::move(surface)}});
    }
    const Matrix4 to_metres = ToMetres(mesh);
    const bool normals = mesh.flags.corners_without_normal == 0;
    for (const Object& object : mesh.objects) {
        std::map<std::uint32_t, std::vector<std::uint32_t>> by_material;  // their corners
        for (const Triangle& t : object.triangles) {
            std::vector<std::uint32_t>& corners = by_material[mesh.corners[t.corners[0]].material];
            corners.insert(corners.end(), t.corners.begin(), t.corners.end());
        }
        Array primitives;
        for (const auto& [material, corners] : by_material) {
            // A vertex is a position with one normal and one UV.
            using Key = std::tuple<std::uint32_t, float, float, float, float, float>;
            std::map<Key, std::uint32_t> known;
            std::vector<std::uint32_t> indices;
            std::vector<Float3> position, normal;
            std::vector<Float2> uv;
            for (const std::uint32_t c : corners) {
                const Corner& k = mesh.corners[c];
                const auto [it, added] = known.try_emplace({k.position, k.normal.x, k.normal.y, k.normal.z, k.uv0.u, k.uv0.v},
                                                           static_cast<std::uint32_t>(known.size()));
                if (added) {
                    position.push_back(mesh.positions[k.position]);
                    normal.push_back(k.normal);
                    uv.push_back({k.uv0.u, 1.0f - k.uv0.v});  // glTF's v grows downwards
                }
                indices.push_back(it->second);
            }
            Float3 low = position.at(0), high = low;
            for (const Float3 p : position) {
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            Json attributes;
            attributes["POSITION"] = static_cast<std::int64_t>(accessors.size());
            Json& points = accessor(position.data(), position.size() * sizeof(Float3), position.size(), kFloat, "VEC3", kVertices);
            points["min"] = Array{static_cast<double>(low.x), static_cast<double>(low.y), static_cast<double>(low.z)};
            points["max"] = Array{static_cast<double>(high.x), static_cast<double>(high.y), static_cast<double>(high.z)};
            if (normals) {
                attributes["NORMAL"] = static_cast<std::int64_t>(accessors.size());
                accessor(normal.data(), normal.size() * sizeof(Float3), normal.size(), kFloat, "VEC3", kVertices);
            }
            attributes["TEXCOORD_0"] = static_cast<std::int64_t>(accessors.size());
            accessor(uv.data(), uv.size() * sizeof(Float2), uv.size(), kFloat, "VEC2", kVertices);
            const auto index = static_cast<std::int64_t>(accessors.size());
            accessor(indices.data(), indices.size() * sizeof(std::uint32_t), indices.size(), kUint, "SCALAR", kIndices);
            primitives.push_back(Json{{"attributes", std::move(attributes)},
                                        {"indices", index},
                                        {"material", static_cast<std::int64_t>(material)}});
        }
        Json node{{"name", object.name}};
        if (!primitives.empty()) {
            node["mesh"] = static_cast<std::int64_t>(meshes.size());
            meshes.push_back(Json{{"name", object.name}, {"primitives", std::move(primitives)}});
        }
        if (const Matrix4 matrix = Times(to_metres, object.transform); matrix != kIdentity) {
            node["matrix"] = Array(matrix.begin(), matrix.end());
        }
        roots.push_back(static_cast<std::int64_t>(nodes.size()));
        nodes.push_back(std::move(node));
    }
    const Json document{
        {"asset", Json{{"generator", "UzPainter"}, {"version", "2.0"}}},
        {"accessors", std::move(accessors)},
        {"bufferViews", std::move(views)},
        {"buffers", Array{Json{{"byteLength", static_cast<std::int64_t>(buffer.size())}}}},
        {"materials", std::move(materials)},
        {"meshes", std::move(meshes)},
        {"nodes", std::move(nodes)},
        {"scene", 0},
        {"scenes", Array{Json{{"nodes", std::move(roots)}}}},
    };
    std::string text = core::json::WriteCanonical(document);
    text.append((4 - text.size() % 4) % 4, ' ');
    const std::size_t total = 12 + 8 + text.size() + 8 + buffer.size();
    if (total > std::numeric_limits<std::uint32_t>::max()) {
        throw ImportError(ImportErrorKind::unsupported_format, "GLB: the file would pass 4 GiB");
    }
    std::string out;
    out.reserve(total);
    Put(out, 0x46546C67);  // "glTF"
    Put(out, 2);
    Put(out, static_cast<std::uint32_t>(total));
    Put(out, static_cast<std::uint32_t>(text.size()));
    Put(out, 0x4E4F534A);  // "JSON"
    out += text;
    Put(out, static_cast<std::uint32_t>(buffer.size()));
    Put(out, 0x004E4942);  // "BIN"
    return out + buffer;
}

}  // namespace uzp::mesh
