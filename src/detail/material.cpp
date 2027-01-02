#include "detail/material.h"

#include <array>
#include <cstdint>
#include <optional>
#include <utility>

#include "uv/files.h"

namespace uzp::detail {

namespace {

using core::json::Array;
using core::json::Object;

constexpr double kLeast = 0.04;  ///< of the square of a normal's height, so that a steep code gives no endless slope

/// An output of a node, with how many numbers it holds.
struct Pin {
    std::int64_t node = 0;
    const char* name = "";
    std::size_t width = 1;
};
using Fixed = std::array<double, 4>;

/// What goes into an input: an output, or numbers written on the input itself.
struct In {
    In(Pin from) : pin(from) {}
    In(double value) : fixed{value, value, value, value} {}
    In(Fixed values) : fixed(values) {}
    std::optional<Pin> pin;
    Fixed fixed{};
};
struct Input {
    const char* name;
    In from;
    std::size_t width;
};
using Inputs = std::vector<Input>;

/// The names of the types, nodes and pins are those of UzEngine's `material_expression.cpp`.
class Graph {
public:
    Pin Uv() { return {Add("TexCoord", {}), "UV", 2}; }

    /// The engine reads a picture as sRGB when its node is called Albedo or Emissive, and as numbers otherwise.
    Pin Texture(const std::string& name, const std::string& path, const std::optional<Pin>& uv = std::nullopt) {
        Object node{{"name", name}, {"stringParams", Object{{"texturePath", path}}}};
        if (uv) node["inputs"] = Wires({{"UV", *uv, 2}});
        return {Add("TextureSample", std::move(node)), "RGBA", 4};
    }
    static Pin Channel(Pin texture, std::size_t channel) {
        constexpr std::array<const char*, 4> kNames{"R", "G", "B", "A"};
        return {texture.node, kNames[channel], 1};
    }

    /// `count` channels of `of`, from `first` on.
    Pin Mask(Pin of, std::size_t first, std::size_t count) {
        constexpr std::array<const char*, 4> kNames{"r", "g", "b", "a"};
        Object channels;
        for (std::size_t c = 0; c < 4; ++c) channels[kNames[c]] = c >= first && c < first + count ? 1 : 0;
        return Result("ComponentMask", {{"Input", of, 4}}, count, {{"intParams", std::move(channels)}});
    }
    Pin Math(const char* type, std::size_t width, In a, In b) { return Result(type, {{"A", a, width}, {"B", b, width}}, width); }
    Pin Append(In a, std::size_t a_width, In b, std::size_t b_width) { return Result("Append", {{"A", a, a_width}, {"B", b, b_width}}, a_width + b_width); }
    Pin Normalize(Pin value) { return Result("Normalize", {{"Value", value, 3}}, 3); }
    /// The numbers that a shorter input lacks are 0.
    Pin Dot(Pin a, Pin b) { return Result("Dot", {{"A", a, 3}, {"B", b, 3}}, 1); }

    /// From the codes 0 to 1 to -1 to 1.
    Pin Decoded(Pin code) { return Math("Subtract", code.width, Math("Multiply", code.width, code, 2.0), 1.0); }
    /// The slope that the first two numbers of a unit normal say.
    Pin Slope(Pin xy) {
        const Pin square = Math("Max", 1, Math("Subtract", 1, 1.0, Dot(xy, xy)), kLeast);
        return Math("Divide", 2, xy, Result("Sqrt", {{"Value", square, 1}}, 1));
    }

    /// All the nodes. The output is the first and has the number 1, as the engine wants it.
    Array Finish(const Inputs& inputs) {
        nodes_.insert(nodes_.begin(), Object{{"id", 1}, {"type", "PBROutput"}, {"name", "PBR Output"}, {"pos", Array{(column_ + 1) * kAcross, 0}}, {"inputs", Wires(inputs)}});
        return std::move(nodes_);
    }

private:
    static constexpr std::int64_t kAcross = 260, kDown = 180, kRows = 6;

    static const char* TypeOf(std::size_t width) {
        constexpr std::array<const char*, 4> kTypes{"float", "float2", "float3", "float4"};
        return kTypes[width - 1];
    }
    static Array Wires(const Inputs& inputs) {
        Array out;
        for (const Input& input : inputs) {
            Object wire{{"dstPin", input.name}, {"type", TypeOf(input.width)}};
            if (input.from.pin) {
                wire["srcExpr"] = input.from.pin->node;
                wire["srcPin"] = input.from.pin->name;
            } else {
                Array numbers;
                for (const double each : input.from.fixed) numbers.push_back(each);
                wire["default"] = std::move(numbers);
            }
            out.push_back(std::move(wire));
        }
        return out;
    }
    Pin Result(const char* type, const Inputs& inputs, std::size_t width, Object node = {}) {
        node["inputs"] = Wires(inputs);
        Array outputs;
        outputs.push_back(Object{{"pin", 0}, {"name", "Result"}, {"type", TypeOf(width)}});
        node["outputs"] = std::move(outputs);
        return {Add(type, std::move(node)), "Result", width};
    }
    std::int64_t Add(const char* type, Object node) {
        const auto count = static_cast<std::int64_t>(nodes_.size());
        column_ = count / kRows;
        node["id"] = count + 2;
        node["type"] = type;
        node["pos"] = Array{column_ * kAcross, (count % kRows + 1) * kDown};
        nodes_.push_back(std::move(node));
        return count + 2;
    }

    Array nodes_;
    std::int64_t column_ = 0;  ///< where the editor shows the last node
};

}  // namespace

std::string TileTexture(const std::string& folder, const Tile& tile) { return folder + "/" + uv::Utf8(tile.file.path.stem()) + ".uztexture"; }

Object GraphOf(const Material& material) {
    Graph graph;
    const auto map = [&](const char* role) { return graph.Texture(role, material.textures + "/" + material.name + "_" + role + ".uztexture"); };
    const Fixed flip{1.0, -1.0, 1.0, 1.0};

    const Pin albedo = map("Albedo"), orm = map("ORM"), detail = map("Detail");
    Pin colour = graph.Mask(albedo, 0, 3), rough = Graph::Channel(orm, 1);
    Pin slope = graph.Slope(graph.Decoded(graph.Mask(map("Normal"), 0, 2)));
    if (material.green_down) slope = graph.Math("Multiply", 2, slope, flip);

    // The rows of the turn, (c, -s) and (s, c), lay the tile along the part, and turn its slope back.
    const Pin uv = graph.Uv();
    std::array<Pin, 2> rows;
    Pin turned = uv;
    const auto by_rows = [&](Pin of) { return graph.Append(graph.Dot(of, rows[0]), 1, graph.Dot(of, rows[1]), 1); };
    if (material.turn) {
        const Pin turn = graph.Decoded(graph.Mask(map("DetailTurn"), 0, 2));
        const Pin c = graph.Mask(turn, 0, 1), s = graph.Mask(turn, 1, 1);
        rows[0] = graph.Append(c, 1, graph.Math("Multiply", 1, s, -1.0), 1);
        rows[1] = graph.Append(s, 1, c, 1);
        turned = by_rows(uv);
    }

    for (std::size_t k = 0; k < material.tiles.size(); ++k) {
        const Tile& tile = *material.tiles[k].tile;
        const Pin weight = Graph::Channel(detail, k);
        const auto strong = [&](double strength) { return graph.Math("Multiply", 1, weight, strength); };
        const Pin at = graph.Math("Multiply", 2, tile.directional ? turned : uv, material.tiles[k].repeats);
        const Pin picture = graph.Texture("Tile " + tile.name, TileTexture(material.tile_textures, tile), at);

        Pin own = graph.Slope(graph.Decoded(graph.Append(Graph::Channel(picture, 3), 1, Graph::Channel(picture, 1), 1)));
        if (tile.directional) own = by_rows(own);
        slope = graph.Math("Add", 2, slope, graph.Math("Multiply", 2, own, strong(tile.strength.relief)));
        const Pin tone = graph.Math("Multiply", 1, graph.Decoded(Graph::Channel(picture, 0)), strong(tile.strength.tone));
        colour = graph.Math("Multiply", 3, colour, graph.Math("Add", 1, tone, 1.0));
        rough = graph.Math("Add", 1, rough, graph.Math("Multiply", 1, graph.Decoded(Graph::Channel(picture, 2)), strong(tile.strength.roughness)));
    }

    if (material.green_down) slope = graph.Math("Multiply", 2, slope, flip);
    const Pin normal = graph.Math("Add", 3, graph.Math("Multiply", 3, graph.Normalize(graph.Append(slope, 2, 1.0, 1)), 0.5), 0.5);
    Inputs output{{"BaseColor", colour, 3}, {"Metallic", Graph::Channel(orm, 2), 1}, {"Roughness", rough, 1}, {"Normal", normal, 3}, {"AO", Graph::Channel(orm, 0), 1}};
    if (material.emissive) output.push_back({"Emissive", graph.Mask(map("Emissive"), 0, 3), 3});
    if (material.opacity) output.push_back({"Opacity", Graph::Channel(albedo, 3), 1});
    Object out{{"version", 1},
               {"name", material.name},
               {"domain", "Surface"},
               {"shadingModel", "DefaultLit"},
               {"blendMode", material.opacity ? "Masked" : "Opaque"},
               {"twoSided", false},
               {"expressions", graph.Finish(output)}};
    if (material.height_cm > 0.0) {
        out["relief"] = Object{{"height", material.textures + "/" + material.name + "_Height.uztexture"}, {"depth", material.height_cm}};
    }
    return out;
}

}  // namespace uzp::detail
