#include "procedural/snapshot_signature.h"

#include "procedural/admission.h"
#include "store/snapshots.h"
#include "uzp_core/types/errors.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>

namespace uzp::procedural {
namespace {
namespace json = core::json;

const json::Object& Object(const json::Value& value, std::string_view where) {
    if (!value.IsObject()) throw std::invalid_argument(std::string(where) + " must be an object");
    return std::get<json::Object>(value.data);
}

std::string String(const json::Value& value, std::string_view where) {
    if (!value.IsString()) throw std::invalid_argument(std::string(where) + " must be a string");
    return std::get<std::string>(value.data);
}

int64_t Integer(const json::Value& value, std::string_view where) {
    if (!value.IsInt()) throw std::invalid_argument(std::string(where) + " must be an integer");
    return std::get<int64_t>(value.data);
}

void Keys(const json::Object& object, std::initializer_list<std::string_view> names, std::string_view where) {
    if (object.size() != names.size() ||
        !std::all_of(names.begin(), names.end(), [&](std::string_view name) { return object.contains(name); })) {
        throw std::invalid_argument(std::string(where) + " has missing or extra fields");
    }
}

bool Hash(std::string_view value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

Params Parameters(const json::Value& value, std::string_view where) {
    Params result;
    for (const auto& [name, item] : Object(value, where)) {
        auto parsed = ParamFromJson(item);
        if (!parsed) throw std::invalid_argument(std::string(where) + "." + name + ": " + parsed.error());
        result.emplace(name, std::move(*parsed));
    }
    return result;
}

RasterSpec Spec(const json::Object& object, bool output = false) {
    const int64_t resolution = Integer(object.at("resolution"), "resolution");
    const int64_t channels = Integer(object.at("channels"), "channels");
    const std::string format = String(object.at("format"), "format");
    RasterSpec spec;
    if (resolution < 1 || resolution > store::kMaxPlaneEdge || channels < 1 || channels > 4 ||
        (output && channels != 1 && channels != 3)) {
        throw std::invalid_argument("invalid snapshot raster dimensions or channel count");
    }
    spec.resolution = static_cast<uint32_t>(resolution);
    spec.channels = static_cast<uint32_t>(channels);
    spec.colourSpace = String(object.at("colour_space"), "colour_space");
    if (spec.colourSpace.empty()) throw std::invalid_argument("colour_space must not be empty");
    bool found = false;
    for (const auto candidate : {ChannelFormat::U8, ChannelFormat::U16, ChannelFormat::F16, ChannelFormat::F32}) {
        if (FormatName(candidate) == format) {
            spec.format = candidate;
            found = true;
        }
    }
    if (!found) throw std::invalid_argument("unknown snapshot raster format: " + format);
    return spec;
}

}  // namespace

std::expected<ProceduralRequest, std::string> RequestFromSignature(const core::json::Value& signature) {
    try {
        const auto& object = Object(signature, "signature");
        Keys(object, {"asset", "version", "params", "preset", "seed", "output", "inputs", "mesh", "settings"},
             "signature");
        ProceduralRequest request;
        const std::string asset = String(object.at("asset"), "asset");
        if (asset.find('@') != std::string::npos) throw std::invalid_argument("asset must not include a version");
        request.asset = core::ParseAssetUrl(asset + "@" +
                                           String(object.at("version"), "version"));
        request.params = Parameters(object.at("params"), "params");
        request.settings = Parameters(object.at("settings"), "settings");
        if (!object.at("preset").IsNull()) request.preset = String(object.at("preset"), "preset");
        // Decision 327 / SignatureJson encode all uint64 seeds as signed two's-complement JSON.
        request.seed = static_cast<uint64_t>(Integer(object.at("seed"), "seed"));
        const auto& output = Object(object.at("output"), "output");
        Keys(output, {"id", "resolution", "format", "colour_space", "channels"}, "output");
        request.output = Spec(output, true);
        request.outputId = String(output.at("id"), "output.id");
        const auto& mesh = Object(object.at("mesh"), "mesh");
        Keys(mesh, {"class", "uv_tiles"}, "mesh");
        request.meshClass = String(mesh.at("class"), "mesh.class");
        const int64_t tiles = Integer(mesh.at("uv_tiles"), "mesh.uv_tiles");
        if (request.meshClass.empty() || tiles < 1 || tiles > std::numeric_limits<uint32_t>::max()) {
            throw std::invalid_argument("mesh needs a nonempty class and a positive uint32 tile count");
        }
        request.uvTiles = static_cast<uint32_t>(tiles);
        for (const auto& [name, value] : Object(object.at("inputs"), "inputs")) {
            const auto& input = Object(value, "input");
            if (name.empty()) throw std::invalid_argument("input needs a name");
            if (input.contains("working_colour")) {
                // Decision 412 §3: a uniform colour plugged into an image input, by working value.
                Keys(input, {"working_colour"}, "input");
                const auto* components = std::get_if<json::Array>(&input.at("working_colour").data);
                if (components == nullptr || components->size() != 3) {
                    throw std::invalid_argument("input working_colour must be three numbers");
                }
                std::array<double, 3> colour{};
                for (size_t i = 0; i < 3; ++i) {
                    const json::Value& component = (*components)[i];
                    if (component.IsInt()) {
                        colour[i] = static_cast<double>(std::get<int64_t>(component.data));
                    } else if (component.IsDouble() && std::isfinite(std::get<double>(component.data))) {
                        colour[i] = std::get<double>(component.data);
                    } else {
                        throw std::invalid_argument("input working_colour must be finite numbers");
                    }
                }
                request.sourceInputs.emplace(name, InputSource{{}, {}, colour});
                continue;
            }
            if (input.contains("bitmap_sha256")) {
                // Decision 412 §3: a bitmap plugged into an image input, by file hash and colour space.
                Keys(input, {"bitmap_sha256", "colour_space"}, "input");
                const std::string hash = String(input.at("bitmap_sha256"), "input.bitmap_sha256");
                const std::string space = String(input.at("colour_space"), "input.colour_space");
                if (!Hash(hash) || space.empty()) {
                    throw std::invalid_argument("a bitmap input needs a lowercase SHA-256 and a colour space");
                }
                request.sourceInputs.emplace(name, InputSource{hash, space, std::nullopt});
                continue;
            }
            Keys(input, {"sha256", "resolution", "format", "colour_space", "channels"}, "input");
            const std::string hash = String(input.at("sha256"), "input.sha256");
            if (name.empty() || !Hash(hash)) throw std::invalid_argument("input needs a name and lowercase SHA-256");
            request.inputs.emplace(name, ImageInput{Spec(input), hash});
        }
        return request;
    } catch (const std::exception& error) {
        return std::expected<ProceduralRequest, std::string>::unexpected_type(error.what());
    }
}

}  // namespace uzp::procedural
