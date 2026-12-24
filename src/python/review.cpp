#include "python/review.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "evaluator/parallel.h"
#include "evaluator/tile_area.h"
#include "export/write.h"
#include "mesh/import_error.h"
#include "python/diagnostics.h"
#include "review/detail.h"
#include "review/sheet.h"
#include "uv/files.h"
#include "uv/unwrap.h"
#include "uzp_core/document/nodes.h"
#include "uzp_core/types/errors.h"

namespace uzp::python {

namespace {

namespace fs = std::filesystem;
namespace json = core::json;
using core::BlendingMode;
using core::ChannelType;

constexpr std::uint32_t kOverlapSide = 512;  ///< the masks are compared with each other at this size

double Rounded(double v) { return std::round(v * 1e4) / 1e4; }

/// A layer that paints, with the groups around it, the outermost first.
struct Painted {
    const core::Layer* layer = nullptr;
    std::vector<const core::Layer*> groups;
};
void Collect(const std::vector<core::Layer>& layers, std::vector<const core::Layer*>& groups, std::vector<Painted>& out) {
    for (const core::Layer& layer : layers) {
        if (!layer.visible) continue;
        if (layer.kind != core::LayerKind::group) {
            out.push_back({&layer, groups});
            continue;
        }
        groups.push_back(&layer);
        Collect(layer.children, groups, out);
        groups.pop_back();
    }
}

/// How a layer shows on a channel.
struct Showing {
    double opacity = 0.0;  ///< its own times those of its groups
    bool covers = false;   ///< it hides what is under it rather than mixing with it
};
std::map<ChannelType, Showing> ShowingOf(const Painted& painted) {
    std::set<ChannelType> channels;
    if (painted.layer->fill) channels = painted.layer->fill->active_channels;
    if (painted.layer->paint) {
        for (const auto& [channel, plane] : painted.layer->paint->planes) channels.insert(channel);
    }
    std::map<ChannelType, Showing> out;
    for (const ChannelType channel : channels) {
        const auto blending = [&](const core::Layer& layer) {
            const auto found = layer.blending.find(channel);
            return found == layer.blending.end() ? core::Blending{} : found->second;
        };
        const core::Blending own = blending(*painted.layer);
        Showing showing{own.opacity, own.mode == BlendingMode::Normal || own.mode == BlendingMode::Replace};
        bool shows = own.mode != BlendingMode::Disable;
        for (const core::Layer* group : painted.groups) {
            const core::Blending over = blending(*group);
            showing.opacity *= over.opacity;
            showing.covers = showing.covers && (over.mode == BlendingMode::Normal || over.mode == BlendingMode::PassThrough || over.mode == BlendingMode::Replace);
            shows = shows && over.mode != BlendingMode::Disable;
        }
        if (shows && showing.opacity > 0.0) out.emplace(channel, showing);
    }
    return out;
}

/// The means of `value(t)` over the squares of `step` texels of a sheet, which is 0 outside `filled`.
template <typename Value>
std::vector<float> Means(const evaluator::TileArea& filled, std::size_t width, std::size_t height, std::size_t step, const Value& value) {
    const std::size_t columns = width / step, rows = height / step;
    std::vector<float> out(columns * rows);
    evaluator::ForEachRange(rows, [&](std::size_t first, std::size_t last) {
        std::vector<double> sums(columns);
        for (std::size_t y = first; y < last; ++y) {
            std::ranges::fill(sums, 0.0);
            for (std::size_t row = y * step; row < (y + 1) * step; ++row) {
                filled.ForEachRun(static_cast<std::uint32_t>(row), [&](std::size_t from, std::size_t to) {
                    for (std::size_t x = from / step; x < columns && x * step < to; ++x) {
                        for (std::size_t column = std::max(from, x * step); column < std::min(to, (x + 1) * step); ++column) {
                            sums[x] += double{value(row * width + column)};
                        }
                    }
                });
            }
            for (std::size_t x = 0; x < columns; ++x) out[y * columns + x] = static_cast<float>(sums[x] / static_cast<double>(step * step));
        }
    });
    return out;
}

/// What is known of a layer once its mask was read.
struct Seen {
    std::string name;
    double share = 0.0;                       ///< of the islands' texels
    double visible = 0.0;                     ///< of its mask, on the channel that shows it most
    std::optional<ChannelType> channel;       ///< that channel
    std::map<ChannelType, Showing> showing;
    std::vector<float> mask;                  ///< the means over `kOverlapSide`
};

mesh::ImageRgba16 ImageOf(const evaluator::DecodedImage& image) {
    const std::uint32_t bits = image.encoding == render::TexelEncoding::Unorm8 ? 8 : 16, most = (1u << bits) - 1;
    if (image.channels < 3) throw core::ValueError("the ID mesh map has no colours");
    mesh::ImageRgba16 out;
    out.width = image.width;
    out.height = image.height;
    out.bit_depth = static_cast<std::uint8_t>(bits);
    out.color_type = 2;
    out.rgba.reserve(std::size_t{out.width} * out.height * 4);
    for (std::uint32_t y = 0; y < out.height; ++y) {
        for (std::uint32_t x = 0; x < out.width; ++x) {
            for (std::uint32_t c = 0; c < 3; ++c) out.rgba.push_back(static_cast<std::uint16_t>((image.At(x, y, c) & most) * (bits == 8 ? 257 : 1)));
            out.rgba.push_back(65535);
        }
    }
    return out;
}

std::vector<review::ReviewedMap> MapsOf(const fs::path& folder) {
    if (!fs::is_directory(folder)) throw core::ValueError("there is no folder " + uv::Utf8(folder));
    std::vector<fs::path> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
        if (entry.is_regular_file() && entry.path().extension() == ".png") files.push_back(entry.path());
    }
    if (files.empty()) throw core::ValueError("there is no PNG file in " + uv::Utf8(folder));
    std::ranges::sort(files);
    std::vector<review::ReviewedMap> out(files.size());
    evaluator::ForEachRange(files.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) out[i] = {uv::Utf8(files[i].filename()), mesh::DecodePng(uv::ReadFile(files[i]))};
    });
    return out;
}

std::string Percent(double share) { return std::to_string(std::lround(100.0 * share)) + "%"; }

/// The layers of `stack`, top first, each with what shows of it, and a picture of each mask: white
/// where it shows, red where a layer above hides it.
json::Array ReviewLayers(DiagnosticRun& run, const core::TextureSet& set, const core::Stack& stack, json::Array& hidden,
                         std::vector<review::Tile>& tiles) {
    std::vector<Painted> layers;
    std::vector<const core::Layer*> groups;
    Collect(stack.root_layers, groups, layers);
    const auto width = static_cast<std::size_t>(set.resolution.width), height = static_cast<std::size_t>(set.resolution.height);
    const std::size_t texels = width * height;
    const std::optional<exporter::Coverage> coverage = exporter::CoverageOf(set, run.inputs());
    const auto on = [&](std::size_t t) { return !coverage || coverage->covered[t] != 0; };
    std::size_t islands = 0;
    for (std::size_t t = 0; t < texels; ++t) islands += on(t) ? 1 : 0;
    const std::size_t shorter = std::min(width, height), longer = std::max(width, height);
    const auto step = [&](std::size_t side) { return std::min(std::max<std::size_t>(longer / side, 1), shorter); };

    evaluator::MaskRun masks;
    if (coverage) masks.within = coverage->covered;
    std::map<ChannelType, std::vector<float>> light;  // per channel, how much of what lies here still shows
    std::vector<Seen> seen;
    json::Array out;
    for (const Painted& painted : layers) {
        Seen layer;
        layer.name = painted.layer->name;
        std::string group;
        for (const core::Layer* each : painted.groups) group += (group.empty() ? "" : " / ") + each->name;
        json::Object entry{{"uid", static_cast<std::int64_t>(painted.layer->uid)}, {"name", layer.name}, {"group", group}};
        if (painted.layer->kind == core::LayerKind::instance) {
            entry["not_measured"] = "an instance: review the layer it repeats";
            out.push_back(std::move(entry));
            continue;
        }
        layer.showing = ShowingOf(painted);
        std::vector<float> mask = run.Mask(painted.layer->uid, &masks).values;
        // Most masks cover a small part of the sheet: what follows reads the runs of 64 texels that hold some of it.
        evaluator::TileArea filled(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
        evaluator::ForEachRange(height, [&](std::size_t first, std::size_t last) {
            for (std::size_t y = first; y < last; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    float& value = mask[y * width + x];
                    value = on(y * width + x) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
                    if (value > 0.0f) filled.Row(static_cast<std::uint32_t>(y))[x / 64] = ~std::uint64_t{0};
                }
            }
        });
        const auto each = [&](const auto& body) {  // body(row, texel) over the filled runs, on several threads
            evaluator::ForEachRange(height, [&](std::size_t first, std::size_t last) {
                for (std::size_t y = first; y < last; ++y) {
                    filled.ForEachRun(static_cast<std::uint32_t>(y), [&](std::size_t from, std::size_t to) {
                        for (std::size_t t = y * width + from; t < y * width + to; ++t) body(y, t);
                    });
                }
            });
        };
        // Sums over rows, added in their order: the same on any number of threads.
        const auto total = [&](const std::vector<float>* through) {
            std::vector<double> rows(height);
            each([&](std::size_t y, std::size_t t) { rows[y] += through ? double{mask[t]} * (*through)[t] : double{mask[t]}; });
            double sum = 0.0;
            for (const double row : rows) sum += row;
            return sum;
        };
        const double whole = total(nullptr);
        layer.share = islands > 0 ? whole / static_cast<double>(islands) : 0.0;
        json::Object channels;
        for (const auto& [channel, showing] : layer.showing) {
            const auto over = light.find(channel);
            const double part = whole > 0.0 ? (over == light.end() ? 1.0 : total(&over->second) / whole) : 0.0;
            channels[std::string(core::ToString(channel))] = Rounded(part);
            if (!layer.channel || part > layer.visible) {
                layer.visible = part;
                layer.channel = channel;
            }
        }
        entry["share"] = Rounded(layer.share);
        entry["visible"] = Rounded(layer.visible);
        entry["channels"] = std::move(channels);

        // The picture, before the layer hides anything itself.
        const auto over = layer.channel ? light.find(*layer.channel) : light.end();
        const std::size_t cell = step(review::kTileSide);
        const auto own = [&](std::size_t t) { return mask[t]; };
        const std::vector<float> all = Means(filled, width, height, cell, own);
        const std::vector<float> part = over == light.end() ? all : Means(filled, width, height, cell, [&](std::size_t t) { return mask[t] * over->second[t]; });
        review::Tile tile{layer.name + "  " + Percent(layer.visible), static_cast<std::uint32_t>(width / cell),
                          static_cast<std::uint32_t>(height / cell), {}};
        for (std::size_t i = 0; i < all.size(); ++i) {
            const auto code = [](float v) { return static_cast<std::uint8_t>(std::lround(255.0f * std::clamp(v, 0.0f, 1.0f))); };
            tile.rgb.insert(tile.rgb.end(), {code(all[i]), code(part[i]), code(part[i])});
        }
        tiles.push_back(std::move(tile));

        layer.mask = Means(filled, width, height, step(kOverlapSide), own);
        if (layer.channel && layer.visible < 0.9) {
            double sum = 0.0;
            for (const float m : layer.mask) sum += m;
            std::vector<std::pair<double, const Seen*>> above;
            for (const Seen& each : seen) {
                const auto showing = each.showing.find(*layer.channel);
                if (showing == each.showing.end() || !showing->second.covers) continue;
                double shared = 0.0;
                for (std::size_t i = 0; i < layer.mask.size(); ++i) shared += double{layer.mask[i]} * each.mask[i];
                shared *= sum > 0.0 ? showing->second.opacity / sum : 0.0;
                if (shared >= 0.05) above.emplace_back(shared, &each);
            }
            std::ranges::stable_sort(above, [](const auto& a, const auto& b) { return a.first > b.first; });
            json::Array covering;
            for (std::size_t i = 0; i < std::min<std::size_t>(above.size(), 3); ++i) {
                covering.push_back(json::Object{{"name", above[i].second->name}, {"share", Rounded(above[i].first)}});
            }
            entry["covered_by"] = std::move(covering);
        }
        if (layer.visible < 0.1) hidden.push_back(layer.name);

        for (const auto& [channel, showing] : layer.showing) {
            if (!showing.covers) continue;
            std::vector<float>& through = light.try_emplace(channel, texels, 1.0f).first->second;
            const auto opacity = static_cast<float>(showing.opacity);
            each([&](std::size_t, std::size_t t) { through[t] *= 1.0f - opacity * mask[t]; });
        }
        masks.spare = std::move(mask);
        seen.push_back(std::move(layer));
        out.push_back(std::move(entry));
    }
    return out;
}

/// The ID mesh map of `set`, when it has one.
std::optional<mesh::ImageRgba16> IdMapOf(const DiagnosticRun& run, const core::TextureSet& set) {
    const auto baked = set.mesh_maps.find(core::MeshMapUsage::ID);
    if (baked == set.mesh_maps.end() || !run.inputs().resources) return std::nullopt;
    const auto image = run.inputs().resources->Fetch(baked->second.resource);
    return image ? std::optional(ImageOf(*image)) : std::nullopt;
}

/// The UV islands of `set`; none when its mesh does not say.
std::optional<review::Islands> IslandsOf(const DiagnosticRun& run, const core::TextureSet& set) {
    std::optional<exporter::Coverage> coverage = exporter::CoverageOf(set, run.inputs());
    if (!coverage) return std::nullopt;
    return review::Islands{coverage->width, coverage->height, std::move(coverage->covered)};
}

json::Object Compared(const fs::path& before, const fs::path& after, const std::vector<review::Region>& names) {
    const DiagnosticRun run;
    const std::vector<review::ReviewedMap> old = MapsOf(before), made = MapsOf(after);
    json::Object out;
    for (const core::TextureSet& set : run.snapshot().project->texture_sets) {
        const mesh::ImageRgba16 id = IdMapOf(run, set).value_or(mesh::ImageRgba16{1, 1, 8, 2, {0, 0, 0, 65535}});
        const std::vector<review::Region> regions = review::RegionsOf(id, names);
        const std::optional<review::Islands> islands = IslandsOf(run, set);
        for (const review::ReviewedMap& map : made) {
            const auto same = std::ranges::find(old, map.name, &review::ReviewedMap::name);
            if (same == old.end() || !map.name.starts_with(set.name + "_")) continue;
            out[map.name] = review::CompareMaps(regions, id, islands ? &*islands : nullptr, same->image, map.image);
        }
    }
    if (out.empty()) throw core::ValueError("no map of " + uv::Utf8(after) + " has the name of one in " + uv::Utf8(before));
    return out;
}

std::string Short(double value) {
    char text[32];
    std::snprintf(text, sizeof text, "%.3g", value);
    return text;
}

/// A picture of each region that has numbers in `outside`: the region alone, and under it the first of them.
void OutsideTiles(const json::Array& outside, const std::vector<review::Region>& regions, const mesh::ImageRgba16& id,
                  const std::vector<review::ReviewedMap>& maps, std::vector<review::Tile>& tiles) {
    const auto colour = std::ranges::find_if(maps, [](const review::ReviewedMap& map) { return review::HoldsOf(map.name) == "basecolor"; });
    const mesh::ImageRgba16& image = colour == maps.end() ? id : colour->image;
    const std::vector<std::int16_t> labels = review::LabelsOf(regions, id, image.width, image.height);
    for (std::size_t r = 0; r < regions.size(); ++r) {
        std::string label;
        std::size_t count = 0;
        for (const json::Value& each : outside) {
            const json::Object& entry = std::get<json::Object>(each.data);
            if (entry.at("region") != json::Value(regions[r].name) || ++count > 1) continue;
            const auto number = [](const json::Value& value) {
                if (value.IsNull()) return std::string("none");
                return Short(value.IsInt() ? static_cast<double>(std::get<std::int64_t>(value.data)) : std::get<double>(value.data));
            };
            const json::Array& range = std::get<json::Array>(entry.at("accepted").data);
            label = regions[r].name + " " + std::get<std::string>(entry.at("what").data) + " " + number(entry.at("value")) + " (" + number(range[0]) + "-" +
                    number(range[1]) + ")";
        }
        if (count == 0) continue;
        if (count > 1) label = "+" + std::to_string(count - 1) + " " + label;
        tiles.push_back(review::TileOfRegion(std::move(label), image, labels, static_cast<std::int16_t>(r)));
    }
}

json::Object Reviewed(const ReviewRequest& request) {
    DiagnosticRun run;
    const core::Project& project = *run.snapshot().project;
    const auto set = std::ranges::find(project.texture_sets, request.texture_set, &core::TextureSet::id);
    const core::Stack* stack = core::FindStack(project, request.texture_set, request.stack);
    if (set == project.texture_sets.end() || stack == nullptr) throw core::ValueError("the stack to review is not in the project");

    std::vector<review::ReviewedMap> maps;
    if (request.maps) maps = MapsOf(*request.maps);
    std::optional<mesh::ImageRgba16> id;
    id = request.id_map ? mesh::DecodePng(uv::ReadFile(*request.id_map)) : IdMapOf(run, *set);
    if (!request.names.empty() && !id) throw core::ValueError("the regions have names and the set has no ID map: give id_map");
    if (!request.layers && !id && maps.empty()) throw core::ValueError("without the layers a review needs the exported maps or an ID map");
    if (request.accepted && (!id || maps.empty())) throw core::ValueError("the accepted ranges need the exported maps and an ID map");

    std::vector<review::Tile> tiles;
    json::Object report{{"schema", "uzpainter/paint-review/1"},
                        {"revision", run.snapshot().revision},
                        {"texture_set", set->name},
                        {"stack", stack->name}};
    if (id) {
        const std::vector<review::Region> regions = review::RegionsOf(*id, request.names);
        const std::optional<review::Islands> islands = IslandsOf(run, *set);
        json::Array measured = review::MeasureRegions(regions, *id, maps, islands ? &*islands : nullptr);
        if (!maps.empty()) {
            std::optional<review::SurfaceScale> scale;
            if (const auto& mesh = run.inputs().mesh) scale = review::SurfaceScaleOf(*mesh, set->material_id, regions, *id);
            review::MeasureDetail(regions, *id, maps, scale, measured);
        }
        tiles.push_back(review::TileOf("ID", *id));
        if (request.accepted) {
            json::Array outside = review::OutsideOf(measured, *request.accepted);
            OutsideTiles(outside, regions, *id, maps, tiles);
            report["outside"] = std::move(outside);
        }
        report["regions"] = std::move(measured);
    }
    json::Array files;
    for (const review::ReviewedMap& map : maps) {
        files.push_back(map.name);
        tiles.push_back(review::TileOf(map.name.substr(0, map.name.rfind('.')), map.image));
    }
    report["maps"] = std::move(files);
    maps.clear();
    if (request.layers) {
        json::Array hidden;
        report["layers"] = ReviewLayers(run, *set, *stack, hidden, tiles);
        report["hidden"] = std::move(hidden);
    }
    fs::create_directories(request.out);
    if (!tiles.empty()) {
        uv::WriteFile(request.out / "paint-review.png", review::SheetPng(tiles));
        report["sheet"] = "paint-review.png";
    }
    uv::WriteFile(request.out / "paint-review.json", json::WriteCanonical(report));
    return report;
}

}  // namespace

std::vector<review::Region> RegionNames(const json::Value& names) {
    if (!names.IsObject()) throw core::ValueError("the names of the regions are an object: {\"Plate\": \"#A02830\"}");
    std::vector<review::Region> out;
    for (const auto& [name, colour] : std::get<json::Object>(names.data)) {
        if (!colour.IsString()) throw core::ValueError("the colour of '" + name + "' is not a text like #A02830");
        out.push_back({name, review::ParseColour(std::get<std::string>(colour.data))});
    }
    return out;
}

namespace {
/// `run`, with what is wrong with a file as a `ValueError`.
template <class Run>
json::Object OfFiles(const Run& run) {
    try {
        return run();
    } catch (const uv::UvError& error) {
        throw core::ValueError(error.what());
    } catch (const mesh::ImportError& error) {
        throw core::ValueError(error.what());
    }
}
}  // namespace

json::Object ReviewPaint(const ReviewRequest& request) {
    return OfFiles([&] { return Reviewed(request); });
}

json::Object CompareFolders(const fs::path& before, const fs::path& after, const std::vector<review::Region>& names) {
    return OfFiles([&] { return Compared(before, after, names); });
}

}  // namespace uzp::python
