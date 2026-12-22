#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "mesh/import_error.h"
#include "mesh/mesh_write.h"
#include "ufbx.h"
#include "zlib.h"

namespace uzp::mesh {

namespace {

// The binary FBX container: "Kaydara FBX Binary  \0", 1A 00, the version, then the nodes. A node
// is its end offset, its property count and their bytes' length (32 bits each, 64 from version
// 7500), its name, its properties and, when it has children, those and an empty node.

constexpr std::string_view kMagic{"Kaydara FBX Binary  \0\x1a\0", 23};
constexpr std::string_view kFooterId{"\xfa\xbc\xab\x09\xd0\xc8\xd4\x66\xb1\x76\xfb\x83\x1c\xf7\x26\x7e", 16};
constexpr std::string_view kFooterMagic{"\xf8\x5a\x8c\x6a\xde\xf5\xd9\x7e\xec\xe9\x0c\xe3\x75\x8f\x29\x0b", 16};

[[noreturn]] void Refuse(const std::string& message) {
    throw ImportError(ImportErrorKind::unsupported_format, "FBX: " + message);
}

template <typename T>
void Put(std::string& out, T value) {
    static_assert(std::endian::native == std::endian::little);
    char bytes[sizeof(T)];
    std::memcpy(bytes, &value, sizeof(T));
    out.append(bytes, sizeof(T));
}

template <typename T>
T Take(std::string_view bytes, std::size_t at) {
    if (at > bytes.size() || bytes.size() - at < sizeof(T)) Refuse("the file ends inside a node");
    T value;
    std::memcpy(&value, bytes.data() + at, sizeof(T));
    return value;
}

struct Node {
    std::string name;
    std::uint32_t properties = 0;  // their count
    std::string data;              // their bytes
    std::vector<Node> children;
    bool closed = false;  // an empty node ends the children

    Node() = default;
    explicit Node(std::string_view n) : name(n) {}

    Node& Int(std::int32_t v) { return Add('I', v); }
    Node& Long(std::int64_t v) { return Add('L', v); }
    Node& Double(double v) { return Add('D', v); }
    Node& Bool(bool v) { return Add('C', static_cast<char>(v)); }
    Node& Text(std::string_view v) {
        Add('S', static_cast<std::uint32_t>(v.size()));
        data += v;
        return *this;
    }
    template <typename T>
    Node& Values(char type, const std::vector<T>& values) {
        const std::string_view raw(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(T));
        uLongf size = compressBound(static_cast<uLong>(raw.size()));
        std::string packed(size, '\0');
        if (compress2(reinterpret_cast<Bytef*>(packed.data()), &size, reinterpret_cast<const Bytef*>(raw.data()),
                      static_cast<uLong>(raw.size()), 6) != Z_OK) {
            throw std::runtime_error("FBX: zlib cannot compress an array");
        }
        Add(type, static_cast<std::uint32_t>(values.size()));
        Put<std::uint32_t>(data, 1);
        Put(data, static_cast<std::uint32_t>(size));
        data.append(packed, 0, size);
        return *this;
    }
    Node& Doubles(const std::vector<double>& v) { return Values('d', v); }
    Node& Ints(const std::vector<std::int32_t>& v) { return Values('i', v); }
    /// Adds an empty child and returns it.
    Node& Child(std::string_view n) {
        closed = true;
        return children.emplace_back(n);
    }

private:
    template <typename T>
    Node& Add(char type, T value) {
        ++properties;
        data += type;
        Put(data, value);
        return *this;
    }
};

/// Reads the node at `at` and moves past it; false at the empty node.
bool ReadNode(std::string_view file, bool wide, std::size_t& at, Node& out, int depth) {
    const std::size_t width = wide ? 8 : 4;
    const auto number = [&](std::size_t i) {
        return wide ? Take<std::uint64_t>(file, at + i * width) : Take<std::uint32_t>(file, at + i * width);
    };
    const std::uint64_t end = number(0), properties = number(1), length = number(2);
    const std::size_t name = Take<std::uint8_t>(file, at + 3 * width);
    std::size_t next = at + 3 * width + 1 + name;
    if (end == 0) {
        at = next;
        return false;
    }
    if (depth > 64 || end > file.size() || next > end || length > end - next) Refuse("a node has a wrong length");
    out.name = file.substr(next - name, name);
    out.properties = static_cast<std::uint32_t>(properties);
    out.data = file.substr(next, length);
    next += length;
    while (next < end) {
        Node child;
        if (!ReadNode(file, wide, next, child, depth + 1)) {
            out.closed = true;
            break;
        }
        out.children.push_back(std::move(child));
    }
    if (next != end) Refuse("a node has a wrong length");
    at = end;
    return true;
}

void WriteNode(std::string& out, const Node& node, bool wide) {
    const std::size_t width = wide ? 8 : 4, start = out.size();
    const auto number = [&](std::size_t i, std::uint64_t value) { std::memcpy(out.data() + start + i * width, &value, width); };
    out.append(3 * width, '\0');
    number(1, node.properties);
    number(2, node.data.size());
    out += static_cast<char>(node.name.size());
    out += node.name;
    out += node.data;
    for (const Node& child : node.children) WriteNode(out, child, wide);
    if (node.closed) out.append(3 * width + 1, '\0');
    if (!wide && out.size() > 0xffffffffu) Refuse("the file would pass 4 GiB");
    number(0, out.size());
}

std::int64_t FirstLong(const Node& node) {
    if (node.data.size() < 9 || node.data[0] != 'L') Refuse("a " + node.name + " without an id");
    return Take<std::int64_t>(node.data, 1);
}

std::int32_t FirstInt(const Node& node) {
    if (node.data.size() < 5 || node.data[0] != 'I') return 0;
    return Take<std::int32_t>(node.data, 1);
}

/// The first property when it is text.
std::string_view FirstText(const Node& node) {
    if (node.data.size() < 5 || node.data[0] != 'S') return {};
    return std::string_view(node.data).substr(5, Take<std::uint32_t>(node.data, 1));
}

/// A `LayerElementUV`: every pair once, in the order the corners meet them.
Node UvLayer(std::int32_t index, std::string_view name, const std::vector<Float2>& uvs) {
    std::vector<double> values;
    std::vector<std::int32_t> indices;
    std::map<std::pair<float, float>, std::int32_t> known;
    for (const Float2 uv : uvs) {
        const auto [it, added] = known.try_emplace({uv.u, uv.v}, static_cast<std::int32_t>(known.size()));
        if (added) values.insert(values.end(), {uv.u, uv.v});
        indices.push_back(it->second);
    }
    Node node("LayerElementUV");
    node.Int(index);
    node.Child("Version").Int(101);
    node.Child("Name").Text(name);
    node.Child("MappingInformationType").Text("ByPolygonVertex");
    node.Child("ReferenceInformationType").Text("IndexToDirect");
    node.Child("UV").Doubles(values);
    node.Child("UVIndex").Ints(indices);
    return node;
}

Node LayerEntry(std::string_view type, std::int32_t index) {
    Node node("LayerElement");
    node.Child("Type").Text(type);
    node.Child("TypedIndex").Int(index);
    return node;
}

bool BelongsToUv(std::string_view layer) { return layer == "LayerElementTangent" || layer == "LayerElementBinormal"; }

void ReplaceUv(Node& geometry, const std::vector<Float2>& uvs) {
    std::erase_if(geometry.children, [](const Node& n) { return BelongsToUv(n.name); });
    Node* first = nullptr;
    for (Node& child : geometry.children) {
        if (child.name == "LayerElementUV" && (first == nullptr || FirstInt(child) < FirstInt(*first))) first = &child;
        if (child.name != "Layer") continue;
        std::erase_if(child.children, [](const Node& entry) {
            return std::any_of(entry.children.begin(), entry.children.end(),
                               [](const Node& n) { return n.name == "Type" && BelongsToUv(FirstText(n)); });
        });
    }
    if (first != nullptr) {
        std::string name;
        for (const Node& child : first->children) {
            if (child.name == "Name") name = FirstText(child);
        }
        *first = UvLayer(FirstInt(*first), name, uvs);
        return;
    }
    auto layer = std::find_if(geometry.children.begin(), geometry.children.end(),
                              [](const Node& n) { return n.name == "Layer"; });
    if (layer == geometry.children.end()) {
        Node node("Layer");
        node.Int(0).Child("Version").Int(100);
        geometry.closed = true;
        layer = geometry.children.insert(layer, std::move(node));
    }
    layer->closed = true;
    layer->children.push_back(LayerEntry("LayerElementUV", 0));
    geometry.children.insert(layer, UvLayer(0, "UVMap", uvs));
}

/// The end of the file: an id, zeros up to a multiple of 16, the version, 120 zeros and a magic.
std::string Footer(std::size_t at, std::uint32_t version) {
    std::string out(kFooterId);
    out.append(4, '\0');
    out.append(16 - (at + out.size()) % 16, '\0');
    Put(out, version);
    out.append(120, '\0');
    out += kFooterMagic;
    return out;
}

std::string File(const std::vector<Node>& nodes, std::uint32_t version) {
    const bool wide = version >= 7500;
    std::string out(kMagic);
    Put(out, version);
    for (const Node& node : nodes) WriteNode(out, node, wide);
    out.append(wide ? 25 : 13, '\0');
    return out + Footer(out.size(), version);
}

Node& Property(Node& properties, std::string_view name, std::string_view type, std::string_view label,
               std::string_view flags) {
    return properties.Child("P").Text(name).Text(type).Text(label).Text(flags);
}

/// The axis `name` ("+x" to "-z") as FBX writes one: 0 to 2, and its sign.
std::pair<std::int32_t, std::int32_t> Axis(const core::json::Object& details, std::string_view key, std::string_view otherwise) {
    std::string name(otherwise);
    if (const auto axes = details.find("axes"); axes != details.end()) {
        name = std::get<std::string>(std::get<core::json::Object>(axes->second.data).at(std::string(key)).data);
    }
    if (name.size() != 2) name = otherwise;  // "unknown"
    return {name[1] - 'x', name[0] == '-' ? -1 : 1};
}

struct Placement {
    std::array<double, 3> move{}, turn{}, scale{};
};

/// The transform as a move, a turn (x, then y, then z, in degrees) and a scale.
Placement Place(const Matrix4& m, const std::string& object) {
    std::array<std::array<double, 3>, 3> axis{};
    Placement out;
    for (std::size_t c = 0; c < 3; ++c) {
        out.move[c] = m[12 + c];
        out.scale[c] = std::hypot(m[4 * c], m[4 * c + 1], m[4 * c + 2]);
        if (!(out.scale[c] > 0.0)) Refuse("the transform of '" + object + "' is flat");
        for (std::size_t r = 0; r < 3; ++r) axis[c][r] = m[4 * c + r] / out.scale[c];
    }
    const auto dot = [&](std::size_t a, std::size_t b) {
        return axis[a][0] * axis[b][0] + axis[a][1] * axis[b][1] + axis[a][2] * axis[b][2];
    };
    if (std::max({std::fabs(dot(0, 1)), std::fabs(dot(0, 2)), std::fabs(dot(1, 2))}) > 1e-5) {
        Refuse("the transform of '" + object + "' has shear");
    }
    const double volume = axis[0][0] * (axis[1][1] * axis[2][2] - axis[1][2] * axis[2][1]) -
                          axis[1][0] * (axis[0][1] * axis[2][2] - axis[0][2] * axis[2][1]) +
                          axis[2][0] * (axis[0][1] * axis[1][2] - axis[0][2] * axis[1][1]);
    if (volume < 0.0) {  // a mirror goes to the x axis
        out.scale[0] = -out.scale[0];
        for (double& v : axis[0]) v = -v;
    }
    const double degrees = 180.0 / std::numbers::pi, flat = std::hypot(axis[0][0], axis[0][1]);
    if (flat > 1e-9) {
        out.turn = {std::atan2(axis[1][2], axis[2][2]) * degrees, std::atan2(-axis[0][2], flat) * degrees,
                    std::atan2(axis[0][1], axis[0][0]) * degrees};
    } else {
        out.turn = {std::atan2(-axis[2][1], axis[1][1]) * degrees, std::atan2(-axis[0][2], flat) * degrees, 0.0};
    }
    return out;
}

}  // namespace

std::string ReplaceFbxUv(std::string_view original, const TexturingMesh& mesh) {
    if (!original.starts_with(kMagic)) Refuse("an ASCII file keeps no exact numbers: save it as binary FBX");
    const auto version = Take<std::uint32_t>(original, kMagic.size());
    if (version < 7000) Refuse("a file older than FBX 7.0: save it again from a current tool");
    std::vector<Node> nodes;
    std::size_t at = kMagic.size() + 4;
    for (Node node; ReadNode(original, version >= 7500, at, node, 0); node = {}) nodes.push_back(std::move(node));

    ufbx_load_opts opts{};  // as `ImportFbx` loads it
    opts.retain_dom = true;
    ufbx_error error{};
    const std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> scene(
        ufbx_load_memory(original.data(), original.size(), &opts, &error), &ufbx_free_scene);
    if (!scene) throw ImportError(ImportErrorKind::parse_error, "FBX: " + std::string(error.description.data, error.description.length));
    std::map<std::int64_t, std::vector<Float2>> uvs;  // by the geometry's id
    std::size_t corner = 0;
    for (const ufbx_node* node : scene->nodes) {
        const ufbx_mesh* fbx = node->mesh;
        if (fbx == nullptr) continue;
        const std::string name(node->name.data, node->name.length);
        if (fbx->element.dom_node == nullptr || fbx->element.dom_node->values.count == 0) Refuse("the geometry of '" + name + "' has no id");
        const auto [it, added] = uvs.try_emplace(fbx->element.dom_node->values.data[0].value_int);
        if (!added) Refuse("'" + name + "' shares its geometry with another object: make it single");
        it->second.resize(fbx->num_indices);
        for (const ufbx_face face : fbx->faces) {
            if (face.num_indices < 3) continue;
            if (face.num_indices > 3) Refuse("'" + name + "' has a face that is not a triangle");
            for (std::uint32_t k = 0; k < 3; ++k) it->second[face.index_begin + k] = mesh.corners.at(corner++).uv0;
        }
    }
    if (corner != mesh.corners.size()) Refuse("the mesh is not the file's");
    for (Node& node : nodes) {
        if (node.name != "Objects") continue;
        for (Node& child : node.children) {
            if (child.name != "Geometry") continue;
            if (const auto it = uvs.find(FirstLong(child)); it != uvs.end()) {
                ReplaceUv(child, it->second);
                uvs.erase(it);
            }
        }
    }
    if (!uvs.empty()) Refuse("a geometry of the scene is not among the file's objects");
    return File(nodes, version);
}

std::string WriteFbx(const TexturingMesh& mesh) {
    constexpr std::uint32_t kVersion = 7400;
    std::vector<Node> file;
    Node& header = file.emplace_back("FBXHeaderExtension");
    header.Child("FBXHeaderVersion").Int(1003);
    header.Child("FBXVersion").Int(kVersion);
    header.Child("EncryptionType").Int(0);
    header.Child("Creator").Text("UzPainter");
    file.emplace_back("Creator").Text("UzPainter");

    Node& settings = file.emplace_back("GlobalSettings");
    settings.Child("Version").Int(1000);
    Node& global = settings.Child("Properties70");
    const auto axis = [&](std::string_view name, std::string_view key, std::string_view otherwise) {
        const auto [index, sign] = Axis(mesh.flags.format_details, key, otherwise);
        Property(global, name, "int", "Integer", "").Int(index);
        Property(global, std::string(name) + "Sign", "int", "Integer", "").Int(sign);
    };
    axis("UpAxis", "up", "+y");
    axis("FrontAxis", "front", "+z");
    axis("CoordAxis", "right", "+x");
    const double metres = mesh.units.source_meters_per_unit > 0.0 ? mesh.units.source_meters_per_unit : 0.01;
    Property(global, "UnitScaleFactor", "double", "Number", "").Double(metres * 100.0);
    Property(global, "OriginalUnitScaleFactor", "double", "Number", "").Double(metres * 100.0);

    Node& documents = file.emplace_back("Documents");
    documents.Child("Count").Int(1);
    Node& document = documents.Child("Document");
    document.Long(1).Text("Scene").Text("Scene");
    document.Child("RootNode").Long(0);
    file.emplace_back("References").closed = true;

    const auto objects = static_cast<std::int32_t>(mesh.objects.size());
    const auto materials = static_cast<std::int32_t>(mesh.materials.size());
    Node& definitions = file.emplace_back("Definitions");
    definitions.Child("Version").Int(100);
    definitions.Child("Count").Int(1 + 2 * objects + materials);
    for (const auto& [type, count] : {std::pair{"GlobalSettings", 1}, {"Geometry", objects}, {"Model", objects}, {"Material", materials}}) {
        definitions.Child("ObjectType").Text(type).Child("Count").Int(count);
    }

    // Ids: 1000 + 2 i for the model of object i, its geometry after it, then the materials.
    const auto model_id = [](std::size_t i) { return static_cast<std::int64_t>(1000 + 2 * i); };
    const auto material_id = [&](std::size_t i) { return model_id(mesh.objects.size() + i); };
    const auto full_name = [](const std::string& name, std::string_view type) {
        return name + std::string("\0\x01", 2) + std::string(type);
    };
    Node scene("Objects"), links("Connections");
    scene.closed = links.closed = true;
    const auto connect = [&](std::int64_t child, std::int64_t parent) { links.Child("C").Text("OO").Long(child).Long(parent); };
    for (std::size_t o = 0; o < mesh.objects.size(); ++o) {
        const Object& object = mesh.objects[o];
        std::map<std::uint32_t, std::int32_t> point;  // the object's own, in the order of the file
        for (const Triangle& t : object.triangles) {
            for (const std::uint32_t c : t.corners) point.try_emplace(mesh.corners[c].position, 0);
        }
        std::vector<double> points, normals;
        for (auto& [position, index] : point) {
            index = static_cast<std::int32_t>(points.size() / 3);
            const Float3 p = mesh.positions[position];
            points.insert(points.end(), {p.x, p.y, p.z});
        }
        std::vector<std::int32_t> corners, slots;
        std::vector<Float2> uvs;
        std::map<std::uint32_t, std::int32_t> slot;
        for (const Triangle& t : object.triangles) {
            for (std::size_t k = 0; k < 3; ++k) {
                const Corner& corner = mesh.corners[t.corners[k]];
                const std::int32_t index = point.at(corner.position);
                corners.push_back(k == 2 ? ~index : index);
                normals.insert(normals.end(), {corner.normal.x, corner.normal.y, corner.normal.z});
                uvs.push_back(corner.uv0);
            }
            const std::uint32_t material = mesh.corners[t.corners[0]].material;
            slots.push_back(slot.try_emplace(material, static_cast<std::int32_t>(slot.size())).first->second);
        }
        Node& geometry = scene.Child("Geometry");
        geometry.Long(model_id(o) + 1).Text(full_name(object.name, "Geometry")).Text("Mesh");
        geometry.Child("GeometryVersion").Int(124);
        geometry.Child("Vertices").Doubles(points);
        geometry.Child("PolygonVertexIndex").Ints(corners);
        std::vector<std::string_view> layers;
        if (mesh.flags.corners_without_normal == 0) {
            Node& layer = geometry.Child("LayerElementNormal").Int(0);
            layer.Child("Version").Int(101);
            layer.Child("Name").Text("");
            layer.Child("MappingInformationType").Text("ByPolygonVertex");
            layer.Child("ReferenceInformationType").Text("Direct");
            layer.Child("Normals").Doubles(normals);
            layers.push_back("LayerElementNormal");
        }
        geometry.children.push_back(UvLayer(0, "UVMap", uvs));
        layers.push_back("LayerElementUV");
        Node& used = geometry.Child("LayerElementMaterial").Int(0);
        used.Child("Version").Int(101);
        used.Child("Name").Text("");
        used.Child("MappingInformationType").Text("ByPolygon");
        used.Child("ReferenceInformationType").Text("IndexToDirect");
        used.Child("Materials").Ints(slots);
        layers.push_back("LayerElementMaterial");
        Node& layer = geometry.Child("Layer").Int(0);
        layer.Child("Version").Int(100);
        for (const std::string_view type : layers) layer.children.push_back(LayerEntry(type, 0));

        Node& model = scene.Child("Model").Long(model_id(o)).Text(full_name(object.name, "Model")).Text("Mesh");
        model.Child("Version").Int(232);
        Node& placed = model.Child("Properties70");
        const Placement at = Place(object.transform, object.name);
        const auto triple = [&](std::string_view name, const std::array<double, 3>& v) {
            Property(placed, name, name, "", "A").Double(v[0]).Double(v[1]).Double(v[2]);
        };
        triple("Lcl Translation", at.move);
        triple("Lcl Rotation", at.turn);
        triple("Lcl Scaling", at.scale);
        Property(placed, "InheritType", "enum", "", "").Int(1);
        model.Child("Shading").Bool(true);
        model.Child("Culling").Text("CullingOff");
        connect(model_id(o), 0);
        connect(model_id(o) + 1, model_id(o));
        std::vector<std::uint32_t> order(slot.size());
        for (const auto& [material, index] : slot) order[static_cast<std::size_t>(index)] = material;
        for (const std::uint32_t material : order) connect(material_id(material), model_id(o));
    }
    for (std::size_t m = 0; m < mesh.materials.size(); ++m) {
        Node& material = scene.Child("Material").Long(material_id(m)).Text(full_name(mesh.materials[m].name, "Material")).Text("");
        material.Child("Version").Int(102);
        material.Child("ShadingModel").Text("Phong");
        material.Child("MultiLayer").Int(0);
        Node& properties = material.Child("Properties70");
        if (const auto& colour = mesh.materials[m].colour) {
            Property(properties, "DiffuseColor", "Color", "", "A").Double((*colour)[0]).Double((*colour)[1]).Double((*colour)[2]);
        }
    }
    file.push_back(std::move(scene));
    file.push_back(std::move(links));
    return File(file, kVersion);
}

}  // namespace uzp::mesh
