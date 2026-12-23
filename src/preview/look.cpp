#include "preview/look.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <set>
#include <utility>

#include "export/png_writer.h"
#include "mesh/import_error.h"
#include "mesh/mask_image.h"
#include "preview/display_transform.h"
#include "preview/look_input.h"
#include "render/engine_thread.h"
#include "uv/files.h"
#include "uv/piece.h"
#include "uzp_core/manifest/sha256.h"
#include "uzp_core/types/errors.h"

namespace uzp::preview {

namespace {

namespace fs = std::filesystem;
namespace json = core::json;

constexpr double kAspect = 0.72;                 // of the views of Assets3D
constexpr std::uint32_t kFine = 2;               // rays of a pixel, per side
constexpr std::uint32_t kDiffuseRays = 32, kSpecularRays = 16;
constexpr float kNothing = 65504.0f;             // the clear colour: no surface is as bright, so it tells what a view misses
constexpr float kChange = 3.0f / 255.0f;         // more than this, in any map, is a changed texel
constexpr std::size_t kViewsOfRegion = 2, kViewsOfChange = 3;
constexpr double kLeastRegion = 1e-5;            // of the surface: less is the border of two colours, not a region
constexpr std::uint32_t kWidestCell = 1000, kTallestSheet = 4096;  // a sheet of many views is an overview of them

[[noreturn]] void Refuse(const std::string& message) { throw core::ValueError(message); }

template <typename T>
T Take(render::Result<T> result) {
    if (!result) throw std::runtime_error(result.error().Describe());
    return std::move(*result);
}

/// A picture of 8 bits, RGB.
struct Picture {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> rgb;
};

struct Drawn {
    LookView view;
    CameraPose pose;
    std::string region;                          ///< the colour of the ID map it shows
    Picture lit, base, before, changes;
    std::vector<float> fresh;                    ///< per pixel, how much of it changed
    double covered = 0.0, changed = 0.0;
};

/// Runs on the engine's thread.
template <typename Work>
auto On(render::Engine& engine, Work work) {
    return engine.Submit(std::make_shared<const int>(0), [&](render::EngineContext& context, const int&) { return work(context); }).get();
}

// The maps, at the size a view needs.

/// The map with half as many texels on each side, each the mean of four.
void Halve(MaterialMap& map) {
    const std::uint32_t width = std::max(map.width / 2, 1u), height = std::max(map.height / 2, 1u);
    std::vector<float> out(std::size_t{width} * height * map.components);
    uv::ParallelFor(height, uv::Workers(), [&](std::size_t y) {
        const std::size_t rows[2] = {std::min<std::size_t>(y * 2, map.height - 1), std::min<std::size_t>(y * 2 + 1, map.height - 1)};
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t columns[2] = {std::min<std::size_t>(x * 2, map.width - 1), std::min<std::size_t>(x * 2 + 1, map.width - 1)};
            for (std::size_t c = 0; c < map.components; ++c) {
                float sum = 0.0f;
                for (const std::size_t row : rows) {
                    for (const std::size_t column : columns) sum += map.values[(row * map.width + column) * map.components + c];
                }
                out[(y * width + x) * map.components + c] = sum * 0.25f;
            }
        }
    });
    map.width = width, map.height = height;
    map.values = std::move(out);
}

/// How long the UV square of each material is, measured on the surface: a map of `n` texels has n of them in it.
std::vector<double> SheetLengths(const LookScene& scene, std::size_t materials) {
    std::vector<double> surface(materials, 0.0), sheet(materials, 0.0);
    for (const LookScene::Triangle& t : scene.triangles) {
        if (t.material >= materials) continue;
        const double ux = static_cast<double>(t.uv[1].u) - t.uv[0].u, uy = static_cast<double>(t.uv[1].v) - t.uv[0].v,
                     vx = static_cast<double>(t.uv[2].u) - t.uv[0].u, vy = static_cast<double>(t.uv[2].v) - t.uv[0].v;
        surface[t.material] += std::hypot(t.normal[0], t.normal[1], t.normal[2]);
        sheet[t.material] += std::abs(ux * vy - uy * vx);
    }
    for (std::size_t i = 0; i < materials; ++i) surface[i] = sheet[i] > 0.0 ? std::sqrt(surface[i] / sheet[i]) : 0.0;
    return surface;
}

/// A scene whose maps lose texels as the views grow wide, so that a view reads about one texel for each of its rays.
class Drawing {
public:
    Drawing(render::Engine& engine, ViewportScene scene, std::vector<double> lengths) : m_engine(engine), m_scene(std::move(scene)), m_lengths(std::move(lengths)) {
        for (MaterialInputs& material : m_scene.materials) {
            for (std::optional<MaterialMap>* map : {&material.baseColor, &material.metalness, &material.roughness, &material.normal}) {
                m_texels.push_back(*map ? std::max((*map)->width, (*map)->height) : 0);
            }
        }
    }
    ~Drawing() {
        try {
            On(m_engine, [this](render::EngineContext&) -> render::Result<bool> {
                m_resident.Release();
                return true;
            });
        } catch (...) {
            m_resident.Abandon();
        }
    }
    Drawing(const Drawing&) = delete;
    Drawing& operator=(const Drawing&) = delete;

    /// Views must come from the narrowest to the widest.
    ViewportImage Draw(const Drawn& drawn, ViewportOutput output, std::uint32_t width, std::uint32_t height, const LookLight& light) {
        const double ray = drawn.view.width / width;
        std::size_t at = 0;
        for (std::size_t i = 0; i < m_scene.materials.size(); ++i) {
            MaterialInputs& material = m_scene.materials[i];
            for (std::optional<MaterialMap>* map : {&material.baseColor, &material.metalness, &material.roughness, &material.normal}) {
                // The texel of the whole map under a ray is one of the map halved that many times.
                const double texels = m_texels[at++] * ray / std::max(m_lengths[i], 1e-300);
                if (!*map || m_lengths[i] <= 0.0) continue;
                const std::uint32_t whole = m_texels[at - 1];
                const int halves = texels >= 2.0 ? std::min(static_cast<int>(std::floor(std::log2(texels))), 12) : 0;
                while (std::max((*map)->width, (*map)->height) > std::max(whole >> halves, 1u)) {
                    Halve(**map);
                    m_resident.Invalidate();
                }
            }
        }
        m_scene.output = output;
        const bool lit = output == ViewportOutput::Colour;
        m_scene.diffuseRays = lit ? kDiffuseRays : 0;
        m_scene.specularRays = lit ? kSpecularRays : 0;
        m_scene.environmentFrame = light.FrameOf(drawn.pose);
        return Take(On(m_engine, [&](render::EngineContext& context) { return RenderViewport(context, m_scene, drawn.pose, width, height, &m_resident); }));
    }

private:
    render::Engine& m_engine;
    ViewportScene m_scene;
    std::vector<double> m_lengths;
    std::vector<std::uint32_t> m_texels;
    ResidentInputs m_resident;
};

const std::vector<float>& Halves() {
    static const std::vector<float> table = [] {
        std::vector<float> out(65536);
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = HalfToFloat(static_cast<std::uint16_t>(i));
        return out;
    }();
    return table;
}

/// The picture of the rays `image`, with `shine` added to each, over the backdrop. `covered` gets the share of
/// the picture the model takes.
Picture Developed(const ViewportImage& image, const ViewportImage* shine, const LookLight& light, double* covered) {
    Picture out{image.width / kFine, image.height / kFine, {}};
    out.rgb.resize(std::size_t{out.width} * out.height * 3);
    const std::vector<float>& value = Halves();
    const std::uint16_t nothing = FloatToHalf(kNothing);
    std::vector<std::size_t> hits(out.height, 0);
    uv::ParallelFor(out.height, uv::Workers(), [&](std::size_t y) {
        std::array<std::array<double, 3>, kFine> backdrop{};
        for (std::size_t s = 0; s < kFine; ++s) backdrop[s] = light.BackdropAt(1.0 - (static_cast<double>(y * kFine + s) + 0.5) / image.height);
        for (std::size_t x = 0; x < out.width; ++x) {
            std::array<double, 3> sum{};
            for (std::size_t s = 0; s < kFine * kFine; ++s) {
                const std::size_t at = ((y * kFine + s / kFine) * image.width + x * kFine + s % kFine) * 4;
                const bool hit = image.linear[at] != nothing;
                hits[y] += hit;
                for (std::size_t c = 0; c < 3; ++c) {
                    sum[c] += hit ? value[image.linear[at + c]] + (shine ? light.gain * value[shine->linear[at + c]] : 0.0) : backdrop[s / kFine][c];
                }
            }
            for (std::size_t c = 0; c < 3; ++c) {
                out.rgb[(y * out.width + x) * 3 + c] = DisplayCode8(DisplayCode(static_cast<float>(sum[c] / (kFine * kFine))));
            }
        }
    });
    if (covered) {
        *covered = static_cast<double>(std::accumulate(hits.begin(), hits.end(), std::size_t{0})) / (static_cast<double>(image.width) * image.height);
    }
    return out;
}

/// How much of each pixel changed, of the part that shows the model.
std::vector<float> Marks(const ViewportImage& image) {
    const std::uint32_t width = image.width / kFine, height = image.height / kFine;
    std::vector<float> out(std::size_t{width} * height);
    const std::uint16_t nothing = FloatToHalf(kNothing);
    uv::ParallelFor(height, uv::Workers(), [&](std::size_t y) {
        for (std::size_t x = 0; x < width; ++x) {
            float sum = 0.0f;
            for (std::size_t s = 0; s < kFine * kFine; ++s) {
                const std::uint16_t bits = image.linear[((y * kFine + s / kFine) * image.width + x * kFine + s % kFine) * 4];
                if (bits != nothing) sum += Halves()[bits];
            }
            out[y * width + x] = sum / (kFine * kFine);
        }
    });
    return out;
}

/// The picture with the changed places in magenta.
Picture Marked(Picture picture, const std::vector<float>& fresh) {
    constexpr std::array<double, 3> kMagenta{255.0, 0.0, 255.0};
    for (std::size_t i = 0; i < fresh.size(); ++i) {
        const double share = 0.6 * std::min(1.0, 2.0 * fresh[i]);
        for (std::size_t c = 0; c < 3; ++c) {
            std::uint8_t& v = picture.rgb[i * 3 + c];
            v = static_cast<std::uint8_t>(std::lround(v + (kMagenta[c] - v) * share));
        }
    }
    return picture;
}

/// The texels of `now` that differ from `then`, 1 in every component of a map as large as the largest of both.
MaterialMap Changed(const LookMaterial& now, const LookMaterial& then) {
    struct Pair {
        const std::optional<MaterialMap>*now, *then;
        std::array<float, 3> without;
        bool colour;
    };
    const std::array<Pair, 5> pairs{{{&now.maps.baseColor, &then.maps.baseColor, now.maps.baseColorValue, true},
                                     {&now.emissive, &then.emissive, {0.0f, 0.0f, 0.0f}, true},
                                     {&now.maps.metalness, &then.maps.metalness, {now.maps.metalnessValue, 0.0f, 0.0f}, false},
                                     {&now.maps.roughness, &then.maps.roughness, {now.maps.roughnessValue, 0.0f, 0.0f}, false},
                                     {&now.maps.normal, &then.maps.normal, {0.5f, 0.5f, 1.0f}, false}}};
    MaterialMap out{1, 1, 3, {}};
    for (const Pair& pair : pairs) {
        for (const std::optional<MaterialMap>* map : {pair.now, pair.then}) {
            if (*map) out.width = std::max(out.width, (*map)->width), out.height = std::max(out.height, (*map)->height);
        }
    }
    out.values.assign(std::size_t{out.width} * out.height * 3, 0.0f);
    const auto at = [&](const std::optional<MaterialMap>& map, const std::array<float, 3>& without, std::size_t x, std::size_t y, std::size_t c) {
        if (!map) return without[c];
        return map->values[(y * map->height / out.height * map->width + x * map->width / out.width) * map->components + c];
    };
    uv::ParallelFor(out.height, uv::Workers(), [&](std::size_t y) {
        for (std::size_t x = 0; x < out.width; ++x) {
            bool changed = false;
            for (const Pair& pair : pairs) {
                if (changed || (!*pair.now && !*pair.then)) continue;
                const std::size_t components = (*pair.now ? *pair.now : *pair.then)->components;
                for (std::size_t c = 0; c < components && !changed; ++c) {
                    float a = at(*pair.now, pair.without, x, y, c), b = at(*pair.then, pair.without, x, y, c);
                    if (a == b) continue;
                    if (pair.colour) a = static_cast<float>(SrgbEncode(std::clamp(a, 0.0f, 1.0f))), b = static_cast<float>(SrgbEncode(std::clamp(b, 0.0f, 1.0f)));
                    changed = std::abs(a - b) > kChange;
                }
            }
            if (changed) std::fill_n(out.values.begin() + static_cast<std::ptrdiff_t>((y * out.width + x) * 3), 3, 1.0f);
        }
    });
    return out;
}

/// The triangles that show a changed texel.
std::vector<std::uint32_t> ChangedTriangles(const LookScene& scene, const std::vector<MaterialInputs>& changes) {
    std::vector<char> shows(scene.triangles.size(), 0);
    uv::ParallelFor(scene.triangles.size(), uv::Workers(), [&](std::size_t i) {
        const LookScene::Triangle& t = scene.triangles[i];
        if (t.material >= changes.size()) return;
        const MaterialMap& map = *changes[t.material].baseColor;
        std::array<std::array<double, 2>, 3> p{};
        for (std::size_t k = 0; k < 3; ++k) p[k] = {t.uv[k].u * static_cast<double>(map.width) - 0.5, (1.0 - t.uv[k].v) * map.height - 0.5};
        const auto cross = [](const std::array<double, 2>& a, const std::array<double, 2>& b, double x, double y) { return (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]); };
        const auto [left, right] = std::minmax({p[0][0], p[1][0], p[2][0]});
        const auto [top, bottom] = std::minmax({p[0][1], p[1][1], p[2][1]});
        const auto from = [](double v) { return std::max(0L, std::lround(std::ceil(v))); };
        const auto to = [](double v, std::uint32_t size) { return std::min(static_cast<long>(size) - 1, std::lround(std::floor(v))); };
        for (long y = from(top); y <= to(bottom, map.height); ++y) {
            for (long x = from(left); x <= to(right, map.width); ++x) {
                if (map.values[(static_cast<std::size_t>(y) * map.width + static_cast<std::size_t>(x)) * 3] == 0.0f) continue;
                const double a = cross(p[0], p[1], x, y), b = cross(p[1], p[2], x, y), c = cross(p[2], p[0], x, y);
                if ((a >= 0.0 && b >= 0.0 && c >= 0.0) || (a <= 0.0 && b <= 0.0 && c <= 0.0)) {
                    shows[i] = 1;
                    return;
                }
            }
        }
    });
    std::vector<std::uint32_t> out;
    for (std::uint32_t i = 0; i < shows.size(); ++i) {
        if (shows[i]) out.push_back(i);
    }
    return out;
}

// Sheets.

/// The picture at a width, each pixel the mean of what it covers.
Picture Fitted(const Picture& picture, std::uint32_t width) {
    if (picture.width == width) return picture;
    Picture out{width, static_cast<std::uint32_t>(std::max(1L, std::lround(static_cast<double>(picture.height) * width / picture.width))), {}};
    out.rgb.resize(std::size_t{out.width} * out.height * 3);
    const double wide = static_cast<double>(picture.width) / out.width, high = static_cast<double>(picture.height) / out.height;
    uv::ParallelFor(out.height, uv::Workers(), [&](std::size_t y) {
        const double top = static_cast<double>(y) * high, bottom = std::min(top + high, static_cast<double>(picture.height));
        for (std::size_t x = 0; x < out.width; ++x) {
            const double left = static_cast<double>(x) * wide, right = std::min(left + wide, static_cast<double>(picture.width));
            std::array<double, 3> sum{};
            double weight = 0.0;
            for (auto row = static_cast<std::size_t>(top); static_cast<double>(row) < bottom; ++row) {
                const double h = std::min(bottom, static_cast<double>(row) + 1.0) - std::max(top, static_cast<double>(row));
                for (auto column = static_cast<std::size_t>(left); static_cast<double>(column) < right; ++column) {
                    const double w = h * (std::min(right, static_cast<double>(column) + 1.0) - std::max(left, static_cast<double>(column)));
                    for (std::size_t c = 0; c < 3; ++c) sum[c] += w * picture.rgb[(row * picture.width + column) * 3 + c];
                    weight += w;
                }
            }
            for (std::size_t c = 0; c < 3; ++c) out.rgb[(y * out.width + x) * 3 + c] = static_cast<std::uint8_t>(std::lround(sum[c] / weight));
        }
    });
    return out;
}

/// The pictures in rows of `columns`, `beside` in a column of its own before them.
Picture Sheet(const std::vector<const Picture*>& pictures, std::uint32_t columns, const Picture* beside) {
    const std::uint32_t rows = (static_cast<std::uint32_t>(pictures.size()) + columns - 1) / columns, first = beside ? 1 : 0;
    const std::uint32_t fits = static_cast<std::uint32_t>(kTallestSheet / rows * std::size_t{pictures.front()->width} / pictures.front()->height);
    const std::uint32_t cell = std::max(std::min({pictures.front()->width, kWidestCell, fits}), 1u);
    std::vector<Picture> cells(pictures.size() + first);
    for (std::size_t i = 0; i < pictures.size(); ++i) cells[i + first] = Fitted(*pictures[i], cell);
    const std::uint32_t height = cells[first].height, across = std::min(columns, static_cast<std::uint32_t>(pictures.size()));
    Picture out{(across + first) * cell, rows * height, {}};
    if (beside) {
        cells[0] = Fitted(*beside, cell);
        out.height = std::max(out.height, cells[0].height);
    }
    out.rgb.assign(std::size_t{out.width} * out.height * 3, 0);
    const auto put = [&](const Picture& from, std::size_t left, std::size_t top) {
        for (std::size_t y = 0; y < from.height; ++y) {
            std::copy_n(from.rgb.begin() + static_cast<std::ptrdiff_t>(y * from.width * 3), std::size_t{from.width} * 3,
                        out.rgb.begin() + static_cast<std::ptrdiff_t>(((top + y) * out.width + left) * 3));
        }
    };
    if (beside) put(cells[0], 0, 0);
    for (std::size_t i = 0; i < pictures.size(); ++i) put(cells[i + first], (i % columns + first) * cell, i / columns * height);
    return out;
}

Picture ReadPicture(const fs::path& path) {
    try {
        const mesh::ImageRgba16 image = mesh::DecodePng(uv::ReadFile(path));
        Picture out{image.width, image.height, {}};
        for (std::size_t i = 0; i < image.rgba.size(); ++i) {
            if (i % 4 != 3) out.rgb.push_back(DisplayCode8(image.rgba[i]));
        }
        return out;
    } catch (const mesh::ImportError& e) {
        Refuse(uv::Utf8(path) + " must be a PNG file: " + e.what());
    }
}

std::string Png(const Picture& picture) {
    exporter::PngImage image{picture.width, picture.height, 3, 8, {}};
    image.samples.assign(picture.rgb.begin(), picture.rgb.end());
    return exporter::EncodePng(image);
}

double Rounded(double v) { return std::round(v * 1e6) / 1e6 + 0.0; }

}  // namespace

core::json::Object Look(render::Engine& engine, Painted painted, std::optional<std::vector<LookMaterial>> before, const LookOptions& options) {
    if (options.size < 64 || options.size > 4096) Refuse("the size must be from 64 to 4096");
    if (options.columns < 1 || options.columns > 8) Refuse("the columns must be from 1 to 8");
    if (!options.only.empty() && !options.views) Refuse("views are chosen from a table, which --views names");
    const std::uint32_t width = options.size, height = static_cast<std::uint32_t>(std::lround(options.size * kAspect));
    const double aspect = static_cast<double>(height) / width;
    std::vector<LookRow> rows;
    if (options.views) rows = ReadViews(*options.views, options.only);
    const LookLight light = ReadLight(options.light, options.preset);
    std::optional<Picture> concept_image;
    if (options.concept_image) concept_image = ReadPicture(*options.concept_image);
    const LookScene scene(*painted.mesh);
    if (scene.triangles.empty()) Refuse("the mesh has no triangles");
    const double unit = SceneUnitKnown(*painted.mesh) ? 100.0 : 1.0;  // of a metre

    // The changes, and the maps as the scenes of the viewport.
    std::vector<MaterialInputs> changes;
    if (before) {
        for (std::size_t i = 0; i < painted.materials.size(); ++i) {
            changes.emplace_back().baseColor = Changed(painted.materials[i], (*before)[i]);
        }
    }

    // The views: the table's, or five round the model; each region's; the places that changed.
    std::vector<Drawn> drawn;
    json::Array regions;
    if (!options.views) {
        for (const auto& [name, azimuth, elevation] :
             {std::tuple{"three_quarter", 28.0, 2.0}, {"front", 0.0, 4.0}, {"side", 90.0, 4.0}, {"side_r", -90.0, 4.0}, {"back", 180.0, 8.0}}) {
            drawn.emplace_back().view = scene.Whole(name, azimuth, elevation, aspect);
        }
    }
    for (const LookRow& row : rows) {
        LookView view = scene.Whole(row.name, row.azimuth, row.elevation, aspect);
        if (row.width) view.width = *row.width * unit;
        if (row.centre) view.centre = {(*row.centre)[0] * unit, (*row.centre)[2] * unit, -(*row.centre)[1] * unit};
        drawn.emplace_back().view = std::move(view);
    }
    if (options.id) {
        std::vector<std::uint32_t> material;
        std::vector<mesh::Float2> centre;
        double whole = 0.0;
        for (const LookScene::Triangle& t : scene.triangles) {
            material.push_back(t.material);
            centre.push_back({(t.uv[0].u + t.uv[1].u + t.uv[2].u) / 3.0f, (t.uv[0].v + t.uv[1].v + t.uv[2].v) / 3.0f});
            whole += std::hypot(t.normal[0], t.normal[1], t.normal[2]);
        }
        for (const auto& [colour, triangles] : ReadRegions(*painted.mesh, *options.id, material, centre)) {
            double area = 0.0;
            for (const std::uint32_t t : triangles) area += std::hypot(scene.triangles[t].normal[0], scene.triangles[t].normal[1], scene.triangles[t].normal[2]);
            if (area < kLeastRegion * whole) continue;
            json::Array names;
            for (LookView& view : scene.Close("region-" + colour, triangles, kViewsOfRegion, aspect)) {
                names.push_back(view.name);
                Drawn& one = drawn.emplace_back();
                one.view = std::move(view);
                one.region = colour;
            }
            regions.push_back(json::Object{{"colour", "#" + colour}, {"surface", Rounded(area / whole)}, {"views", std::move(names)}});
        }
    }
    if (before) {
        for (LookView& view : scene.Close("changed", ChangedTriangles(scene, changes), kViewsOfChange, aspect)) drawn.emplace_back().view = std::move(view);
    }
    std::set<std::string> names{"look", "look-basecolor", "look-changes"};
    for (Drawn& one : drawn) {
        for (const char* end : {"", "-basecolor", "-before", "-changes"}) {
            if (!names.insert(one.view.name + end).second) Refuse("two pictures would have the name " + one.view.name + end + ".png: rename the view " + one.view.name);
        }
        // Far enough that all of the model is in front of it.
        const CameraPose pose = PoseOf(one.view, aspect, 0.0);
        double behind = 0.0;
        for (const LookScene::Triangle& t : scene.triangles) {
            for (const auto& p : t.corners) {
                behind = std::max(behind, -(pose.forward[0] * (p[0] - pose.eye[0]) + pose.forward[1] * (p[1] - pose.eye[1]) + pose.forward[2] * (p[2] - pose.eye[2])));
            }
        }
        one.pose = PoseOf(one.view, aspect, behind + 0.01 * scene.diagonal);
    }

    // Drawing, from the narrowest view to the widest.
    std::vector<Drawn*> order;
    for (Drawn& one : drawn) order.push_back(&one);
    std::ranges::stable_sort(order, {}, [](const Drawn* one) { return one->view.width; });
    const std::uint32_t fine_width = width * kFine, fine_height = height * kFine;
    const std::vector<double> lengths = SheetLengths(scene, painted.materials.size());
    ViewportScene plain;
    plain.mesh = painted.mesh;
    plain.lighting = light.lighting;
    plain.environmentExposure = light.exposure;
    plain.background = {kNothing, kNothing, kNothing};
    plain.cavity = false;
    plain.displayCodes = false;
    const auto draw = [&](std::vector<LookMaterial> materials, bool now) {
        ViewportScene lit = plain, shining = plain;
        bool shines = false;
        for (LookMaterial& material : materials) {
            lit.materials.push_back(std::move(material.maps));
            lit.materials.back().occlusion.reset();
            MaterialInputs& glow = shining.materials.emplace_back();
            glow.baseColorValue = {0.0f, 0.0f, 0.0f};
            if (material.emissive && std::ranges::any_of(material.emissive->values, [](float v) { return v > 0.0f; })) glow.baseColor = std::move(material.emissive), shines = true;
        }
        Drawing surface(engine, std::move(lit), lengths), glow(engine, std::move(shining), lengths);
        for (Drawn* one : order) {
            const ViewportImage image = surface.Draw(*one, ViewportOutput::Colour, fine_width, fine_height, light);
            std::optional<ViewportImage> shine;
            if (shines) shine = glow.Draw(*one, ViewportOutput::BaseColour, fine_width, fine_height, light);
            (now ? one->lit : one->before) = Developed(image, shine ? &*shine : nullptr, light, now ? &one->covered : nullptr);
            if (now) one->base = Developed(surface.Draw(*one, ViewportOutput::BaseColour, fine_width, fine_height, light), nullptr, light, nullptr);
        }
    };
    json::Array materials;
    for (std::size_t i = 0; i < painted.materials.size(); ++i) {
        const LookMaterial& m = painted.materials[i];
        json::Array maps;
        for (const auto& [name, map] : {std::pair{"base_color", &m.maps.baseColor}, {"metallic", &m.maps.metalness}, {"roughness", &m.maps.roughness},
                                        {"normal", &m.maps.normal}, {"emissive", &m.emissive}}) {
            if (*map) maps.push_back(name);
        }
        materials.push_back(json::Object{{"name", painted.mesh->materials[i].name}, {"maps", std::move(maps)}});
    }
    draw(std::move(painted.materials), true);
    std::vector<const Picture*> compared;
    if (before) {
        draw(std::move(*before), false);
        ViewportScene marks = plain;
        marks.materials = std::move(changes);
        Drawing drawing(engine, std::move(marks), lengths);
        for (Drawn* one : order) {
            one->fresh = Marks(drawing.Draw(*one, ViewportOutput::BaseColour, fine_width, fine_height, light));
            const double sum = std::accumulate(one->fresh.begin(), one->fresh.end(), 0.0);
            if (one->covered > 0.0) one->changed = sum / (one->covered * width * height);
            one->changes = Marked(one->lit, one->fresh);
        }
        for (const Drawn& one : drawn) {
            if (one.changed > 0.0) compared.insert(compared.end(), {&one.before, &one.lit, &one.changes});
        }
    }

    // The files.
    std::vector<const Picture*> lit, base;
    for (const Drawn& one : drawn) lit.push_back(&one.lit), base.push_back(&one.base);
    const Picture* beside = concept_image ? &*concept_image : nullptr;
    const Picture look = Sheet(lit, options.columns, beside), look_base = Sheet(base, options.columns, beside);
    std::optional<Picture> look_changes;
    if (!compared.empty()) look_changes = Sheet(compared, 3, nullptr);
    std::vector<std::pair<std::string, const Picture*>> files{{"look.png", &look}, {"look-basecolor.png", &look_base}};
    if (look_changes) files.emplace_back("look-changes.png", &*look_changes);
    json::Array views;
    for (std::size_t i = 0; i < drawn.size(); ++i) {
        const Drawn& one = drawn[i];
        const std::string& name = one.view.name;
        json::Object shown{{"lit", name + ".png"}, {"base_color", name + "-basecolor.png"}};
        files.emplace_back(name + ".png", &one.lit);
        files.emplace_back(name + "-basecolor.png", &one.base);
        if (before) {
            shown["before"] = name + "-before.png";
            shown["changes"] = name + "-changes.png";
            files.emplace_back(name + "-before.png", &one.before);
            files.emplace_back(name + "-changes.png", &one.changes);
        }
        const std::array<double, 3>& c = one.view.centre;
        json::Object entry{{"name", name},
                           {"view", json::Array{Rounded(one.view.azimuth), Rounded(one.view.elevation),
                                                json::Array{Rounded(c[0] / unit), Rounded(-c[2] / unit), Rounded(c[1] / unit)}, Rounded(one.view.width / unit)}},
                           {"files", std::move(shown)},
                           {"covered", Rounded(one.covered)},
                           {"cell", json::Array{static_cast<std::int64_t>(i / options.columns), static_cast<std::int64_t>(i % options.columns)}}};
        if (!one.region.empty()) entry["region"] = "#" + one.region;
        if (before) entry["changed"] = Rounded(one.changed);
        views.push_back(std::move(entry));
    }
    std::vector<std::string> encoded(files.size());
    uv::ParallelFor(files.size(), uv::Workers(), [&](std::size_t i) { encoded[i] = Png(*files[i].second); });
    fs::create_directories(options.out);
    for (std::size_t i = 0; i < files.size(); ++i) uv::WriteFile(options.out / uv::FromUtf8(files[i].first), encoded[i]);

    json::Object report{{"schema", "uzpainter/look-report/1"},
                        {"size", json::Array{static_cast<std::int64_t>(width), static_cast<std::int64_t>(height)}},
                        {"light", light.report},
                        {"materials", std::move(materials)},
                        {"sheets", json::Object{{"lit", "look.png"}, {"base_color", "look-basecolor.png"}}},
                        {"views", std::move(views)}};
    if (options.id) report["regions"] = std::move(regions);
    if (look_changes) std::get<json::Object>(report["sheets"].data)["changes"] = "look-changes.png";
    uv::WriteFile(options.out / "look-report.json", json::WriteCanonical(report) + "\n");
    return report;
}

}  // namespace uzp::preview
