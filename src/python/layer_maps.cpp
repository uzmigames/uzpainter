#include "python/layer_maps.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

#include "evaluator/arith.h"
#include "evaluator/dag.h"
#include "evaluator/parallel.h"
#include "export/plan.h"
#include "export/png_writer.h"
#include "export/write.h"
#include "python/diagnostics.h"
#include "uv/files.h"
#include "uv/unwrap.h"
#include "uzp_core/types/errors.h"

namespace uzp::python {

namespace {

namespace json = core::json;
using core::BlendingMode;
using core::ChannelType;

/// The texels of a sheet that hold a value, each other one given the nearest of them.
class Nearest {
public:
    template <typename Holds>
    Nearest(std::size_t width, std::size_t height, const Holds& holds) : from_(width * height, kNone) {
        std::vector<std::uint32_t> front, next;
        for (std::size_t t = 0; t < from_.size(); ++t) {
            if (!holds(t)) continue;
            from_[t] = static_cast<std::uint32_t>(t);
            front.push_back(from_[t]);
        }
        empty_ = front.empty();
        for (; !front.empty(); front.swap(next), next.clear()) {
            for (const std::uint32_t t : front) {
                const std::size_t x = t % width, y = t / width;
                for (std::size_t v = y - (y > 0); v <= std::min(y + 1, height - 1); ++v) {
                    for (std::size_t u = x - (x > 0); u <= std::min(x + 1, width - 1); ++u) {
                        if (from_[v * width + u] != kNone) continue;
                        from_[v * width + u] = from_[t];
                        next.push_back(static_cast<std::uint32_t>(v * width + u));
                    }
                }
            }
        }
    }
    [[nodiscard]] bool empty() const { return empty_; }
    std::size_t operator[](std::size_t t) const { return empty_ ? t : from_[t]; }

private:
    static constexpr std::uint32_t kNone = 0xFFFFFFFF;
    std::vector<std::uint32_t> from_;
    bool empty_ = true;
};

struct File {
    std::string name;
    std::string bytes;
};

/// A name as a part of a file name.
std::string FileName(std::string text) {
    for (char& c : text) {
        if (static_cast<unsigned char>(c) < 0x20 || std::string_view("<>:\"/\\|?*").contains(c)) c = '_';
    }
    return text;
}

std::uint16_t Code(double value) { return static_cast<std::uint16_t>(evaluator::arith::WriteUnorm(static_cast<float>(value), 8)); }

/// The layers of `layer` and inside it that mix `channel` with what is under them.
void Mixing(const core::Layer& layer, ChannelType channel, json::Array& out) {
    if (!layer.visible) return;
    const bool paints = !layer.fill || layer.fill->active_channels.contains(channel);
    const BlendingMode mode = evaluator::EffectiveBlending(layer, channel).mode;
    if (paints && mode != BlendingMode::Normal && mode != BlendingMode::Replace && mode != BlendingMode::PassThrough && mode != BlendingMode::Disable) {
        out.push_back(json::Object{{"layer", layer.name}, {"channel", std::string(core::ToString(channel))}, {"mode", std::string(core::ToString(mode))}});
    }
    for (const core::Layer& child : layer.children) Mixing(child, channel, out);
}

/// One root layer of the stack, alone.
struct Alone {
    DiagnosticRun& run;
    const core::Project& project;
    core::Id set;
    const core::Stack& stack;
    const Nearest& island;
    std::uint32_t width;
    std::uint32_t height;

    [[nodiscard]] std::size_t texels() const { return std::size_t{width} * height; }

    /// The file of the values and coverage of `map`; none when they cover nothing.
    [[nodiscard]] std::optional<std::string> Png(const evaluator::DiagnosticMap& map, bool srgb) const {
        const std::uint32_t channels = map.components - 1;
        // A code of alpha is 1 / 255: what rounds to none is not covered.
        const auto covered = [&](std::size_t t) { return Code(map.values[t * map.components + channels]) != 0; };
        const Nearest colour(width, height, [&](std::size_t t) { return island[t] == t && covered(t); });
        if (colour.empty()) return std::nullopt;
        return Written([&](std::size_t t, std::uint16_t* to) {
            const float* const values = &map.values[colour[t] * map.components];
            for (std::uint32_t c = 0; c < 3; ++c) {
                const double value = values[channels == 1 ? 0 : c];
                to[c] = Code(srgb ? evaluator::arith::SrgbEncode(value) : value);
            }
            to[3] = Code(map.values[island[t] * map.components + channels]);
        });
    }

    template <typename Texel>
    [[nodiscard]] std::string Written(const Texel& texel) const {
        exporter::PngImage image{width, height, 4, 8, std::vector<std::uint16_t>(texels() * 4)};
        evaluator::ForEachRange(texels(), [&](std::size_t first, std::size_t last) {
            for (std::size_t t = first; t < last; ++t) texel(t, &image.samples[t * 4]);
        });
        return exporter::EncodePng(image);
    }

    /// The relief of the height and the normals, covered where one of them is.
    [[nodiscard]] std::optional<std::string> Relief(core::NormalMapFormat convention, std::vector<ChannelType>& painted) const {
        std::vector<float> cover(texels());
        for (const ChannelType channel : {ChannelType::Height, ChannelType::Normal}) {
            if (!stack.channels.contains(channel)) continue;
            const evaluator::DiagnosticMap map = run.LayersAlone(project, set, stack.id, channel);
            bool any = false;
            for (std::size_t t = 0; t < texels(); ++t) {
                const float value = map.values[t * map.components + map.components - 1];
                cover[t] = std::max(cover[t], value);
                any = any || (island[t] == t && Code(value) != 0);
            }
            if (any) painted.push_back(channel);
        }
        if (painted.empty()) return std::nullopt;
        const evaluator::VirtualNormalResult normal = run.Relief(project, set, stack.id, convention, [&](std::vector<float>& heights) {
            const std::vector<float> own = heights;
            for (std::size_t t = 0; t < heights.size(); ++t) heights[t] = own[island[t]];
        });
        return Written([&](std::size_t t, std::uint16_t* to) {
            for (std::uint32_t c = 0; c < 3; ++c) to[c] = Code(normal.texels[island[t] * 3 + c]);
            to[3] = Code(cover[island[t]]);
        });
    }
};

const std::vector<std::pair<const char*, std::vector<ChannelType>>>& Maps() {
    static const std::vector<std::pair<const char*, std::vector<ChannelType>>> kMaps{
        {"BaseColor", {ChannelType::BaseColor}},
        {"Roughness", {ChannelType::SpecularRoughness, ChannelType::Roughness}},
        {"Metallic", {ChannelType::BaseMetalness, ChannelType::Metallic}},
        {"Emissive", {ChannelType::Emissive, ChannelType::EmissionColor}},
        {"Opacity", {ChannelType::Opacity}}};
    return kMaps;
}

}  // namespace

json::Array ExportLayerMaps(const LayerMapsRequest& request) {
    DiagnosticRun run;
    core::Project project = *run.snapshot().project;
    const auto set = std::ranges::find(project.texture_sets, request.texture_set, &core::TextureSet::id);
    if (set == project.texture_sets.end()) throw core::ValueError("no such texture set");
    const auto stack = std::ranges::find(set->stacks, request.stack, &core::Stack::id);
    if (stack == set->stacks.end()) throw core::ValueError("no such stack");
    // The maps are square, as the ones of the whole stack.
    set->resolution.width = set->resolution.height = request.size;
    const auto side = static_cast<std::uint32_t>(request.size);

    const std::vector<core::Layer> roots = std::move(stack->root_layers);
    std::vector<const core::Layer*> wanted;
    std::string names;
    for (const core::Layer& layer : roots) names += (names.empty() ? "" : ", ") + layer.name;
    for (const std::string& name : request.layers) {
        const auto count = std::ranges::count(roots, name, &core::Layer::name);
        if (count != 1) throw core::ValueError((count == 0 ? "no root layer '" : "more than one root layer '") + name + "': there are " + names);
        wanted.push_back(&*std::ranges::find(roots, name, &core::Layer::name));
    }

    const std::optional<exporter::Coverage> coverage = exporter::CoverageOf(*set, run.inputs());
    const Nearest island(side, side, [&](std::size_t t) { return !coverage || coverage->covered[t] != 0; });
    std::vector<File> files;
    json::Array out;
    for (const core::Layer* layer : wanted) {
        stack->root_layers = {*layer};
        stack->root_layers.front().visible = true;
        const Alone alone{run, project, set->id, *stack, island, side, side};
        json::Array written, blend;
        const auto add = [&](const char* map, std::string bytes) {
            files.push_back({FileName(set->name + "_" + layer->name + "_" + map) + ".png", std::move(bytes)});
            written.push_back(files.back().name);
        };
        for (const auto& [map, channels] : Maps()) {
            const auto channel = std::ranges::find_if(channels, [&](ChannelType type) { return stack->channels.contains(type); });
            if (channel == channels.end()) continue;
            const bool srgb = exporter::SrgbEncodedRead(project, *channel, stack->channels.at(*channel).format, exporter::ChannelLetter::R);
            std::optional<std::string> png = alone.Png(run.LayersAlone(project, set->id, stack->id, *channel), srgb);
            if (!png) continue;
            add(map, std::move(*png));
            Mixing(stack->root_layers.front(), *channel, blend);
        }
        std::vector<ChannelType> relief;
        if (std::optional<std::string> png = alone.Relief(request.normal, relief)) add("Normal", std::move(*png));
        if (written.empty()) throw core::ValueError("the layer '" + layer->name + "' paints nothing");
        out.push_back(json::Object{{"layer", layer->name}, {"files", std::move(written)}, {"blend", std::move(blend)}});
    }
    try {
        std::filesystem::create_directories(request.folder);
        for (const File& file : files) uv::WriteFile(request.folder / uv::FromUtf8(file.name), file.bytes);
    } catch (const uv::UvError& error) {
        throw core::ValueError(error.what());
    }
    return out;
}

}  // namespace uzp::python
