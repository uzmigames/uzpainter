#include "surface/merge.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include "export/png_writer.h"
#include "mesh/mask_image.h"
#include "surface/merge_plan.h"
#include "surface/sampling.h"
#include "surface/surface.h"
#include "uv/files.h"
#include "uzp_core/manifest/sha256.h"

namespace uzp::surface {

namespace {

using core::json::Array;
using core::json::Object;
namespace fs = std::filesystem;

constexpr double kMostSamples = 16.0;                           ///< along a side of a texel
constexpr std::uint64_t kDecodedBytes = std::uint64_t{3} << 29;  ///< of source maps held at once: twelve of 4096
constexpr double kSameDetail = 0.98;                            ///< texels per cm after over before

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }
std::size_t Index(Role role) { return static_cast<std::size_t>(role); }
std::int64_t Count(std::size_t n) { return static_cast<std::int64_t>(n); }
double Rounded(double v) { return std::round(v * 1e4) / 1e4; }

MapKind KindOf(Role role) {
    return role == Role::normal ? MapKind::normal : role == Role::base_color || role == Role::emissive ? MapKind::colour : MapKind::data;
}

std::string ReadChecked(const PlanFile& file) {
    std::string bytes = uv::ReadFile(file.path);
    if (const std::string is = core::Sha256Hex(bytes); is != file.sha256) {
        throw SurfaceError(file.name + " is not the file the plan was made for: its SHA-256 is " + is + ", the plan says " + file.sha256);
    }
    return bytes;
}

// ── The meshes ──────────────────────────────────────────────────────────────────────────────────

/// The UV layer called `name`, a value per corner. A GLB calls its layers TEXCOORD_0, TEXCOORD_1.
std::vector<mesh::Float2> Layer(const mesh::TexturingMesh& mesh, const std::string& name, const std::string& file) {
    std::vector<std::vector<mesh::Float2>> found;
    std::string known = mesh.flags.uv_set;
    std::uint64_t missing = 0;
    if (mesh.flags.uv_set == name) {
        found.emplace_back();
        for (const mesh::Corner& corner : mesh.corners) found.back().push_back(corner.uv0);
        missing += mesh.flags.corners_without_uv;
    }
    for (const mesh::UvSet& set : mesh.uv_sets) {
        known += (known.empty() ? "" : ", ") + set.name;
        if (set.name != name) continue;
        found.push_back(set.uvs);
        missing += set.corners_without_uv;
    }
    if (found.empty()) throw SurfaceError(file + " has no UV layer '" + name + "'; it has " + (known.empty() ? "none" : known));
    if (found.size() > 1) throw SurfaceError(file + " has more than one UV layer '" + name + "'");
    if (missing > 0) throw SurfaceError(file + " has faces without the UV layer '" + name + "'");
    return std::move(found.front());
}

/// The triangles that one set of maps is for: with their new UV and with the old, in the same order.
struct Shown {
    Surface to, from;
    std::vector<const PlanRange*> range;  ///< per triangle
    std::vector<std::size_t> level;       ///< per triangle
    std::vector<std::uint8_t> side;       ///< per triangle: samples along a side of a texel
    std::set<std::size_t> repeats;        ///< the sources whose old UV leaves 0 to 1
};

void Append(Surface& all, const Surface& one) {
    const auto offset = static_cast<std::int32_t>(all.points.size());
    all.points.insert(all.points.end(), one.points.begin(), one.points.end());
    for (Tri t : one.triangles) {
        for (std::int32_t& corner : t) corner += offset;
        all.triangles.push_back(t);
    }
    all.uv.insert(all.uv.end(), one.uv.begin(), one.uv.end());
    all.normals.insert(all.normals.end(), one.normals.begin(), one.normals.end());
    all.tangents.insert(all.tangents.end(), one.tangents.begin(), one.tangents.end());
    all.bitangent_sign.insert(all.bitangent_sign.end(), one.bitangent_sign.begin(), one.bitangent_sign.end());
    all.material.resize(all.triangles.size(), 0);
}

void CheckUvs(const MergePlan& plan, const PlanLevel& level, const std::array<Surface, 2>& surfaces, std::set<std::size_t>& repeats) {
    constexpr double kHair = 1e-5;
    for (const PlanRange& range : level.ranges) {
        const PlanSource& source = plan.sources[range.source];
        const std::array<double, 2> edge{0.5 / source.size[0], 0.5 / source.size[1]};
        for (std::size_t t = range.first; t < range.first + range.count; ++t) {
            for (std::size_t k = 0; k < 3; ++k) {
                const mesh::Float2 to = surfaces[0].uv[t][k], from = surfaces[1].uv[t][k];
                if (!(to.u >= -kHair && to.u <= 1.0 + kHair && to.v >= -kHair && to.v <= 1.0 + kHair)) {
                    throw SurfaceError(level.mesh.name + ": the new UV of piece '" + range.piece + "' leaves the sheet at triangle " + std::to_string(t));
                }
                const bool within = from.u >= -edge[0] && from.u <= 1.0 + edge[0] && from.v >= -edge[1] && from.v <= 1.0 + edge[1];
                if (within) continue;
                if (source.repeat && source.bake_repeat && std::isfinite(from.u) && std::isfinite(from.v)) {
                    repeats.insert(range.source);
                    continue;
                }
                throw SurfaceError(level.mesh.name + ": the texture of source '" + source.name + "' repeats, for the old UV of piece '" + range.piece +
                                   "' is outside 0 to 1: leave the piece out, or set address 'repeat' and bake_repeat to write the repeats out");
            }
        }
    }
}

/// Appends a level of detail to what `shown` holds.
void ReadLevel(const MergePlan& plan, std::size_t index, Shown& shown) {
    const PlanLevel& level = plan.levels[index];
    ReadChecked(level.mesh);
    mesh::TexturingMesh mesh = ReadMesh(level.mesh.path);
    const std::string& name = level.mesh.name;
    if (mesh.flags.ngons_triangulated > 0) throw SurfaceError(name + " has faces of more than three corners, and the plan counts triangles");
    if (mesh.flags.corners_without_normal > 0) throw SurfaceError(name + " has faces without normals");
    const std::size_t counted = level.ranges.back().first + level.ranges.back().count;
    if (counted != mesh.TriangleCount()) {
        throw SurfaceError(name + " has " + std::to_string(mesh.TriangleCount()) + " triangles and the ranges cover " + std::to_string(counted));
    }
    const std::array<std::vector<mesh::Float2>, 2> layers{Layer(mesh, plan.uv_new, name), Layer(mesh, plan.uv_old, name)};
    std::array<Surface, 2> surfaces;
    uv::ParallelFor(2, 2, [&](std::size_t i) {
        mesh::TexturingMesh copy = mesh;
        for (std::size_t c = 0; c < copy.corners.size(); ++c) copy.corners[c].uv0 = layers[i][c];
        surfaces[i] = SurfaceOf(std::move(copy), std::nullopt);
    });
    CheckUvs(plan, level, surfaces, shown.repeats);
    Append(shown.to, surfaces[0]);
    Append(shown.from, surfaces[1]);
    for (const PlanRange& range : level.ranges) shown.range.insert(shown.range.end(), range.count, &range);
    shown.level.resize(shown.to.triangles.size(), index);
}

/// How many texels of the source one of the sheet goes over in the direction of the most.
double Shrink(const std::array<mesh::Float2, 3>& to, double size, const std::array<mesh::Float2, 3>& from, const std::array<std::uint32_t, 2>& texels) {
    const double ax = (double{to[1].u} - to[0].u) * size, ay = (double{to[1].v} - to[0].v) * size;
    const double bx = (double{to[2].u} - to[0].u) * size, by = (double{to[2].v} - to[0].v) * size, area = ax * by - ay * bx;
    if (!(std::abs(area) > 1e-9)) return 1.0;
    const double cx = (double{from[1].u} - from[0].u) * texels[0], cy = (double{from[1].v} - from[0].v) * texels[1];
    const double dx = (double{from[2].u} - from[0].u) * texels[0], dy = (double{from[2].v} - from[0].v) * texels[1];
    // The larger singular value of the map from the one sheet to the other.
    const double a = (cx * by - dx * ay) / area, b = (dx * ax - cx * bx) / area, c = (cy * by - dy * ay) / area, d = (dy * ax - cy * bx) / area;
    const double sum = a * a + b * b + c * c + d * d, det = a * d - b * c;
    return std::sqrt((sum + std::sqrt(std::max(0.0, sum * sum - 4.0 * det * det))) / 2.0);
}

// ── A set of maps ───────────────────────────────────────────────────────────────────────────────

struct Set {
    std::string name;  ///< near, far
    std::uint32_t size = 0, gutter = 0;
    std::size_t first_level = 0, last_level = 0;  ///< the last is not of it
    Shown shown;
    Texels texels;
    std::int64_t overlap = 0;  ///< texels where islands of one source lie on each other with other paint
    std::map<Role, exporter::PngImage> images;
};

/// Finds the triangle of each texel. Two sources on one texel are refused: one would have the paint of the other.
void LayOut(const MergePlan& plan, Set& set) {
    Shown& shown = set.shown;
    for (std::size_t i = set.first_level; i < set.last_level; ++i) ReadLevel(plan, i, shown);
    const std::size_t count = shown.to.triangles.size();
    shown.side.resize(count);
    for (std::size_t t = 0; t < count; ++t) {
        const double shrink = Shrink(shown.to.uv[t], set.size, shown.from.uv[t], plan.sources[shown.range[t]->source].size);
        shown.side[t] = static_cast<std::uint8_t>(std::clamp(std::ceil(shrink - 0.1), 1.0, kMostSamples));
    }
    std::vector<bool> overlaps(std::size_t{set.size} * set.size);
    set.texels = Rasterize(shown.to, 0, set.size, [&](std::uint32_t texel, std::int32_t owner, std::int32_t other) {
        const std::size_t a = U(owner), b = U(other);
        const bool sources = shown.range[a]->source != shown.range[b]->source;
        if (!sources && shown.level[a] != shown.level[b]) return;  // the old UV of a simpler level may move a little
        const double x = (texel % set.size + 0.5) / set.size, y = (texel / set.size + 0.5) / set.size;
        const std::array<double, 3> v = WeightsAt(shown.to.uv[a], x, y), w = WeightsAt(shown.to.uv[b], x, y);
        if (std::min({v[0], v[1], v[2], w[0], w[1], w[2]}) < 1e-6) return;  // on the edge that two triangles share
        if (sources) {
            throw SurfaceError("sources '" + plan.sources[shown.range[a]->source].name + "' and '" + plan.sources[shown.range[b]->source].name +
                               "' lie on each other on the new sheet, at column " + std::to_string(texel % set.size) + " and row " +
                               std::to_string(texel / set.size) + " of " + std::to_string(set.size));
        }
        const std::array<std::uint32_t, 2>& size = plan.sources[shown.range[a]->source].size;
        double du = 0.0, dv = 0.0;
        for (std::size_t k = 0; k < 3; ++k) {
            du += v[k] * shown.from.uv[a][k].u - w[k] * shown.from.uv[b][k].u;
            dv += v[k] * shown.from.uv[a][k].v - w[k] * shown.from.uv[b][k].v;
        }
        if (std::abs(du) * size[0] > 1.0 || std::abs(dv) * size[1] > 1.0) overlaps[texel] = true;
    });
    set.overlap = std::ranges::count(overlaps, true);
}

// ── The hues ────────────────────────────────────────────────────────────────────────────────────

// As the catalogue of Assets3D shows them (`hue.hlsli`): the light of the paint chooses the place on a strip of
// colours, so its folds and its wear stay.

constexpr std::size_t kHueSteps = 64;
constexpr double kHueStops = 6.0;   ///< of light from the first step to the last
constexpr double kInArea = 0.8;     ///< of the mask: a texel that counts for the middle of its area

struct HueStep {
    Vec3 light;
    double glow = 0.0, rough = 0.0, metal = 0.0;
};

/// The strips of a picture of two rows a hue: colour and glow, then what is added to roughness and metal, half is nothing.
std::vector<HueStep> ReadStrips(const PlanFile& file) {
    const mesh::ImageRgba16 image = mesh::DecodePng(ReadChecked(file));
    if (image.width != kHueSteps || image.height % 2 != 0) throw SurfaceError(file.name + " is no table of hues: it must be 64 wide, with two rows a hue");
    std::vector<HueStep> out(image.rgba.size() / 8);
    const auto code = [&](std::size_t row, std::size_t step, std::size_t c) { return image.rgba[(row * kHueSteps + step) * 4 + c] / 65535.0; };
    const auto shift = [](double v) { return std::abs(v - 0.5) < 0.6 / 255.0 ? 0.0 : (v - 0.5) * 2.0; };  // neither 127 nor 128 is half
    for (std::size_t i = 0; i < out.size(); ++i) {
        const std::size_t row = i / kHueSteps * 2, step = i % kHueSteps;
        out[i] = {{ToLight(code(row, step, 0)), ToLight(code(row, step, 1)), ToLight(code(row, step, 2))}, code(row, step, 3),
                  shift(code(row + 1, step, 0)), shift(code(row + 1, step, 1))};
    }
    return out;
}

double Brightness(const Vec3& light) { return std::max(0.2126 * light.x + 0.7152 * light.y + 0.0722 * light.z, 1e-6); }

/// A texel while it is dyed.
struct Dyed {
    Vec3 light, glow;
    double rough = 0.0, metal = 0.0;
};

/// Lays a hue over `texel` where its area has the share `mask`. `brightness` is that of the paint before any hue.
void Dye(Dyed& texel, std::span<const HueStep> strip, double brightness, double middle, double mask) {
    const double at = std::clamp(0.5 + std::log2(brightness / middle) / kHueStops, 0.0, 1.0) * (kHueSteps - 1);
    const std::size_t step = std::min(static_cast<std::size_t>(at), kHueSteps - 2);
    const HueStep &a = strip[step], &b = strip[step + 1];
    const auto between = [&](double from, double to) { return std::lerp(from, to, at - static_cast<double>(step)); };
    const Vec3 colour{between(a.light.x, b.light.x), between(a.light.y, b.light.y), between(a.light.z, b.light.z)};
    const double glow = between(a.glow, b.glow) * mask;
    texel.light = {std::lerp(texel.light.x, colour.x, mask), std::lerp(texel.light.y, colour.y, mask), std::lerp(texel.light.z, colour.z, mask)};
    texel.glow = {texel.glow.x + colour.x * glow, texel.glow.y + colour.y * glow, texel.glow.z + colour.z * glow};
    texel.rough = std::clamp(texel.rough + between(a.rough, b.rough) * mask, 0.0, 1.0);
    texel.metal = std::clamp(texel.metal + between(a.metal, b.metal) * mask, 0.0, 1.0);
}

// ── The sources ─────────────────────────────────────────────────────────────────────────────────

/// What one source gives while its maps are in memory.
struct Loaded {
    std::array<std::optional<mesh::ImageRgba16>, kRoles> maps;
    std::map<std::string, mesh::ImageRgba16> masks;  ///< of its dye areas, by the name of the file
};

struct Job {
    const MergePlan& plan;
    std::vector<PlanMaps> maps;       ///< by source, those of the variant in their places
    std::vector<Role> roles;          ///< to write
    std::map<const PlanRange*, std::vector<std::size_t>> areas;  ///< that are dyed or in the dye mask, by range
    bool dye = false;                 ///< `roles` has the dye mask
    std::vector<std::size_t> hue;     ///< by dye area: the number of its hue, 0 as painted; empty without hues
    std::vector<double> middle;       ///< by dye area: the light in the middle of its paint
    std::vector<std::size_t> order;   ///< of the dye areas: the channels of a mask are dyed from r to a
    std::vector<HueStep> strips;
};

mesh::ImageRgba16 ReadMap(const PlanSource& source, const PlanFile& file) {
    mesh::ImageRgba16 image = mesh::DecodePng(ReadChecked(file));
    if (image.width > source.size[0] || image.height > source.size[1]) {
        throw SurfaceError(file.name + " is " + std::to_string(image.width) + " x " + std::to_string(image.height) + ", larger than sources." + source.name +
                           ".size");
    }
    return image;
}

/// The value of a role over a texel, from the mean of its samples; without a map, from the factors and what
/// a map that is not there means.
Sample Finished(Role role, const PlanSource& source, bool has_map, const Sample& mean, bool green_down) {
    if (role == Role::normal) {
        if (!has_map) return Blank(MapKind::normal);
        return NormalCode({mean[0], green_down ? -mean[1] : mean[1], mean[2], 1.0});
    }
    if (role == Role::dye_mask) return mean;
    Sample out{1.0, 1.0, 1.0, 1.0};
    if (role == Role::orm) {
        const std::array<double, 3> factor{1.0, source.roughness.value_or(1.0), source.metallic.value_or(1.0)};
        for (std::size_t c = 0; c < 3; ++c) out[c] = (has_map && source.orm[c] >= 0 ? mean[static_cast<std::size_t>(source.orm[c])] : 1.0) * factor[c];
        return out;
    }
    const auto& factor = role == Role::base_color ? source.base_color : source.emissive;
    const double none = role == Role::emissive && !has_map ? 0.0 : 1.0;
    for (std::size_t c = 0; c < 3; ++c) out[c] = FromLight((has_map ? mean[c] : 1.0) * (factor ? (*factor)[c] : none));
    return out;
}

/// The old UV of a place on the new sheet.
std::array<double, 2> OldUv(const Shown& shown, std::size_t triangle, const std::array<double, 3>& weights) {
    std::array<double, 2> out{};
    for (std::size_t k = 0; k < 3; ++k) {
        out[0] += weights[k] * shown.from.uv[triangle][k].u;
        out[1] += weights[k] * shown.from.uv[triangle][k].v;
    }
    return out;
}

/// The middle brightness of the paint in dye area `a`, on the first set that shows it.
double MiddleOf(const Job& job, const Loaded& loaded, const std::vector<Set>& sets, std::size_t a) {
    const DyeArea& area = job.plan.dye_areas[a];
    const PlanSource& source = job.plan.sources[area.source];
    const mesh::ImageRgba16& mask = loaded.masks.at(area.mask.name);
    const auto& paint = loaded.maps[Index(Role::base_color)];
    const std::array<double, 3> factor = source.base_color.value_or(std::array{1.0, 1.0, 1.0});
    for (const Set& set : sets) {
        std::vector<double> seen;
        for (const std::uint32_t texel : set.texels.covered) {
            const std::size_t owner = U(set.texels.triangle[texel]);
            if (std::ranges::count(job.areas.at(set.shown.range[owner]), a) == 0) continue;
            const auto [u, v] = OldUv(set.shown, owner, set.texels.Weights(set.shown.to, texel));
            if (At(mask, MapKind::data, u, v, source.repeat)[area.from] < kInArea) continue;
            const Sample light = paint ? At(*paint, MapKind::colour, u, v, source.repeat) : Sample{1.0, 1.0, 1.0, 1.0};
            seen.push_back(Brightness({light[0] * factor[0], light[1] * factor[1], light[2] * factor[2]}));
        }
        if (seen.empty()) continue;
        const auto half = seen.begin() + static_cast<std::ptrdiff_t>(seen.size() / 2);
        std::ranges::nth_element(seen, half);
        return std::max(*half, 1e-4);
    }
    throw SurfaceError("dye area '" + area.piece + "/" + area.id + "' has a hue, and its mask " + area.mask.name + " is nowhere on the piece");
}

/// Paints the texels of `set` whose source is in `loaded`.
void Paint(const Job& job, const std::vector<std::optional<Loaded>>& loaded, Set& set) {
    const Shown& shown = set.shown;
    const Texels& texels = set.texels;
    std::vector<exporter::PngImage*> images;
    for (const Role role : job.roles) images.push_back(&set.images.at(role));
    const double green_in = job.plan.green_down_in ? -1.0 : 1.0;
    const auto place_of = [&](Role role) { return static_cast<std::size_t>(std::ranges::find(job.roles, role) - job.roles.begin()); };
    const std::size_t base = place_of(Role::base_color), orm = place_of(Role::orm), glow = place_of(Role::emissive);
    ForRanges(texels.covered.size(), [&](std::size_t first, std::size_t last) {
        std::vector<Texels::Place> places;
        std::vector<Sample> sum(job.roles.size()), done(job.roles.size());
        std::vector<double> dyed(job.hue.size());
        for (std::size_t i = first; i < last; ++i) {
            const std::uint32_t texel = texels.covered[i];
            const std::size_t owner = U(texels.triangle[texel]), s = shown.range[owner]->source;
            if (!loaded[s]) continue;
            const PlanSource& source = job.plan.sources[s];
            const std::uint32_t side = shown.side[owner];
            places.clear();
            for (std::uint32_t k = 0; side > 1 && k < side * side; ++k) {
                const auto place = texels.At(shown.to, texel, (k % side + 0.5) / side - 0.5, (k / side + 0.5) / side - 0.5);
                if (place && shown.range[place->triangle]->source == s) places.push_back(*place);
            }
            if (places.empty()) places.push_back({owner, texels.Weights(shown.to, texel)});
            std::ranges::fill(sum, Sample{});
            std::ranges::fill(dyed, 0.0);
            for (const Texels::Place& place : places) {
                const auto [u, v] = OldUv(shown, place.triangle, place.weights);
                if (!dyed.empty()) {
                    for (const std::size_t a : job.areas.at(shown.range[place.triangle])) {
                        const DyeArea& area = job.plan.dye_areas[a];
                        dyed[a] += At(loaded[s]->masks.at(area.mask.name), MapKind::data, u, v, source.repeat)[area.from];
                    }
                }
                for (std::size_t r = 0; r < job.roles.size(); ++r) {
                    const Role role = job.roles[r];
                    Sample sample{};
                    if (role == Role::dye_mask) {
                        for (const std::size_t a : job.areas.at(shown.range[place.triangle])) {
                            const DyeArea& area = job.plan.dye_areas[a];
                            sample[area.to] = std::max(sample[area.to], At(loaded[s]->masks.at(area.mask.name), MapKind::data, u, v, source.repeat)[area.from]);
                        }
                    } else if (const auto& map = loaded[s]->maps[Index(role)]) {
                        sample = At(*map, KindOf(role), u, v, source.repeat);
                        if (role == Role::normal) {
                            const Vec3 code{2.0 * sample[0] - 1.0, green_in * (2.0 * sample[1] - 1.0), 2.0 * sample[2] - 1.0};
                            const Vec3 turned = Turned(code, FrameAt(shown.from, place.triangle, place.weights), FrameAt(shown.to, place.triangle, place.weights));
                            sample = {turned.x, turned.y, turned.z, 1.0};
                        }
                    }
                    for (std::size_t c = 0; c < 4; ++c) sum[r][c] += sample[c];
                }
            }
            for (std::size_t r = 0; r < job.roles.size(); ++r) {
                for (double& each : sum[r]) each /= static_cast<double>(places.size());
                const bool has_map = loaded[s]->maps[Index(job.roles[r])].has_value();
                done[r] = Finished(job.roles[r], source, has_map, sum[r], job.plan.green_down_out);
            }
            if (!dyed.empty()) {
                const auto light = [&](std::size_t r) { return r < done.size() ? Vec3{ToLight(done[r][0]), ToLight(done[r][1]), ToLight(done[r][2])} : Vec3{}; };
                Dyed now{light(base), light(glow), orm < done.size() ? done[orm][1] : 0.0, orm < done.size() ? done[orm][2] : 0.0};
                const double brightness = Brightness(now.light);
                bool any = false;
                for (const std::size_t a : job.order) {
                    if (!(dyed[a] > 0.0)) continue;
                    any = true;
                    Dye(now, std::span(job.strips).subspan((job.hue[a] - 1) * kHueSteps, kHueSteps), brightness, job.middle[a], dyed[a] / static_cast<double>(places.size()));
                }
                const auto code = [](const Vec3& of) { return Sample{FromLight(std::min(of.x, 1.0)), FromLight(std::min(of.y, 1.0)), FromLight(std::min(of.z, 1.0)), 1.0}; };
                if (any) {
                    done[base] = code(now.light);
                    if (orm < done.size()) done[orm] = {done[orm][0], now.rough, now.metal, 1.0};
                    if (glow < done.size()) done[glow] = code(now.glow);
                }
            }
            for (std::size_t r = 0; r < job.roles.size(); ++r) Put(*images[r], texel, done[r]);
        }
    });
}

/// The roles that the merged material has: those a source has a map for, or a factor that says something.
std::vector<Role> RolesOf(const MergePlan& plan, const std::vector<PlanMaps>& maps) {
    const auto not_one = [](const std::optional<double>& factor) { return factor && *factor != 1.0; };
    std::vector<Role> out;
    for (const Role role : {Role::base_color, Role::normal, Role::orm, Role::emissive}) {
        bool any = false;
        for (std::size_t s = 0; s < maps.size(); ++s) {
            const PlanSource& source = plan.sources[s];
            any = any || maps[s][Index(role)].has_value();
            if (role == Role::orm) any = any || not_one(source.roughness) || not_one(source.metallic);
            if (role == Role::base_color) any = any || (source.base_color && *source.base_color != std::array<double, 3>{1.0, 1.0, 1.0});
            if (role == Role::emissive) any = any || (source.emissive && !maps[s][Index(role)] && *source.emissive != std::array<double, 3>{});
        }
        if (any) out.push_back(role);
    }
    for (std::size_t s = 0; s < maps.size(); ++s) {
        const PlanSource& source = plan.sources[s];
        const auto need = [&](Role role, bool has, const char* what) {
            if (std::ranges::count(out, role) > 0 && !has) {
                throw SurfaceError("sources." + source.name + " has no " + what + ", in a map or in factors, and there is no neutral one");
            }
        };
        const bool orm = maps[s][Index(Role::orm)].has_value();
        need(Role::base_color, maps[s][Index(Role::base_color)] || source.base_color, "base_color");
        need(Role::orm, (orm && source.orm[1] >= 0) || source.roughness, "roughness");
        need(Role::orm, (orm && source.orm[2] >= 0) || source.metallic, "metallic");
    }
    return out;
}

/// 16 when a map of `role` has 16 bits, else 8. Read from the headers, for every source is painted with one depth
/// and their maps are not in memory at the same time.
std::uint32_t DepthOf(Role role, const std::vector<PlanMaps>& maps) {
    constexpr std::size_t kDepth = 24;  // after the signature, the length and name of IHDR, width and height
    for (const PlanMaps& of : maps) {
        if (!of[Index(role)]) continue;
        std::array<char, kDepth + 1> header{};
        std::ifstream(of[Index(role)]->path, std::ios::binary).read(header.data(), header.size());
        if (header[kDepth] == 16) return 16;
    }
    return 8;
}

/// Gives `job` the hues of a variant and returns the maps they change; one that glows gets an emissive map when `all` has none.
std::set<Role> TakeHues(const PlanVariant& variant, Job& job, std::vector<Role>& all, Array& notes) {
    if (variant.hues.empty()) return {};
    const MergePlan& plan = job.plan;
    if (std::ranges::count(all, Role::base_color) == 0) throw SurfaceError("variant '" + variant.name + "' has hues, and no source has a colour to dye");
    job.strips = ReadStrips(*plan.hue_strips);
    job.hue.assign(plan.dye_areas.size(), 0);
    job.middle.assign(plan.dye_areas.size(), 1.0);
    job.order.resize(plan.dye_areas.size());
    std::iota(job.order.begin(), job.order.end(), std::size_t{0});
    std::ranges::stable_sort(job.order, {}, [&](std::size_t a) { return plan.dye_areas[a].from; });
    const std::size_t known = job.strips.size() / kHueSteps;
    bool shifts = false, glows = false;
    for (const PlanHues& hues : variant.hues) {
        for (std::size_t a = 0; a < plan.dye_areas.size(); ++a) {
            if (plan.dye_areas[a].piece != hues.piece) continue;
            job.hue[a] = hues.numbers[plan.dye_areas[a].from];
            if (job.hue[a] > known) {
                throw SurfaceError("hue " + std::to_string(job.hue[a]) + " of variant '" + variant.name + "' is not in " + plan.hue_strips->name + ", which has " + std::to_string(known));
            }
            if (job.hue[a] == 0) continue;
            for (const HueStep& step : std::span(job.strips).subspan((job.hue[a] - 1) * kHueSteps, kHueSteps)) {
                shifts = shifts || step.rough != 0.0 || step.metal != 0.0;
                glows = glows || step.glow > 0.0;
            }
        }
    }
    std::set<Role> out{Role::base_color};
    if (shifts && std::ranges::count(all, Role::orm) > 0) {
        out.insert(Role::orm);
    } else if (shifts) {
        notes.push_back("the hues change the roughness or the metal, and the set has no ORM map to say so");
    }
    if (glows) {
        out.insert(Role::emissive);
        if (std::ranges::count(all, Role::emissive) == 0) {
            all.push_back(Role::emissive);
            notes.push_back("the hues glow: this variant has an Emissive map that the set without a variant has not");
        }
    }
    return out;
}

/// Reads the maps of the sources, as many at a time as `kDecodedBytes` holds, and paints every set with them.
/// Returns the texels of the maps read, a file that two sources share once.
std::uint64_t PaintAll(Job& job, std::vector<Set>& sets, Array& notes) {
    const MergePlan& plan = job.plan;
    struct Need {
        std::size_t source = 0;
        const PlanFile* file = nullptr;
        std::optional<Role> role;  ///< none: a dye mask
    };
    std::uint64_t texels = 0;
    std::set<std::string> counted;
    for (std::size_t next = 0; next < plan.sources.size();) {
        std::vector<std::optional<Loaded>> loaded(plan.sources.size());
        std::vector<Need> needs;
        std::uint64_t bytes = 0;
        for (; next < plan.sources.size(); ++next) {
            std::vector<Need> own;
            for (const Role role : job.roles) {
                if (const auto& file = job.maps[next][Index(role)]) own.push_back({next, &*file, role});
            }
            std::map<std::string, const PlanFile*> masks;
            for (std::size_t a = 0; a < plan.dye_areas.size(); ++a) {
                const DyeArea& area = plan.dye_areas[a];
                if (area.source == next && (job.dye || (!job.hue.empty() && job.hue[a] > 0))) masks.emplace(area.mask.name, &area.mask);
            }
            for (const auto& [name, file] : masks) own.push_back({next, file, std::nullopt});
            const std::uint64_t more = own.size() * std::uint64_t{8} * plan.sources[next].size[0] * plan.sources[next].size[1];
            if (!needs.empty() && bytes + more > kDecodedBytes) break;
            bytes += more;
            loaded[next].emplace();
            needs.insert(needs.end(), own.begin(), own.end());
        }
        std::vector<mesh::ImageRgba16> images(needs.size());
        uv::ParallelFor(needs.size(), uv::Workers(), [&](std::size_t i) { images[i] = ReadMap(plan.sources[needs[i].source], *needs[i].file); });
        for (std::size_t i = 0; i < needs.size(); ++i) {
            const Need& need = needs[i];
            if (counted.insert(need.file->sha256).second) texels += std::uint64_t{images[i].width} * images[i].height;
            if (need.role == Role::base_color) {
                for (std::size_t c = 3; c < images[i].rgba.size(); c += 4) {
                    if (images[i].rgba[c] == 65535) continue;
                    notes.push_back("the alpha of " + need.file->name + " is not in the merged material, which is opaque");
                    break;
                }
            }
            if (need.role) {
                loaded[need.source]->maps[Index(*need.role)] = std::move(images[i]);
            } else {
                loaded[need.source]->masks.emplace(need.file->name, std::move(images[i]));
            }
        }
        for (std::size_t a = 0; a < job.hue.size(); ++a) {
            const DyeArea& area = plan.dye_areas[a];
            if (job.hue[a] > 0 && loaded[area.source]) job.middle[a] = area.middle ? *area.middle : MiddleOf(job, *loaded[area.source], sets, a);
        }
        for (Set& set : sets) Paint(job, loaded, set);
    }
    return texels;
}

// ── The report ──────────────────────────────────────────────────────────────────────────────────

/// Mebibytes of `texels` in BC7 with mips.
double Memory(std::uint64_t texels) { return Rounded(static_cast<double>(texels) * 4.0 / 3.0 / (1 << 20)); }

/// The parts, each a piece in one source: their texels per centimetre, in the first level that shows them.
void ReportParts(const MergePlan& plan, const std::vector<Set>& sets, Object& report) {
    std::map<std::pair<std::string, std::size_t>, Object> parts;
    std::map<std::pair<std::string, std::size_t>, double> keeps;
    for (const Set& set : sets) {
        const Shown& shown = set.shown;
        std::map<std::pair<std::string, std::size_t>, std::size_t> level;
        for (std::size_t t = 0; t < shown.range.size(); ++t) level.try_emplace({shown.range[t]->piece, shown.range[t]->source}, shown.level[t]);
        for (const auto& [part, at] : level) {
            const auto of = [&](std::size_t t) { return shown.level[t] == at && shown.range[t]->source == part.second && shown.range[t]->piece == part.first; };
            const PlanSource& source = plan.sources[part.second];
            const Area to = AreaOf(shown.to, of), from = AreaOf(shown.from, of);
            const double before = to.space > 0.0 ? std::sqrt(from.sheet * source.size[0] * source.size[1] / to.space) : 0.0;
            const double after = to.space > 0.0 ? std::sqrt(to.sheet / to.space) * set.size : 0.0;
            auto [entry, added] = parts.try_emplace(part);
            if (added) {
                entry->second = Object{{"piece", part.first}, {"source", source.name}, {"material", source.material}, {"surface_cm2", Rounded(to.space)},
                                       {"texels_per_cm", Object{{"before", Rounded(before)}}}};
                keeps[part] = before > 0.0 ? after / before : 1.0;
            }
            std::get<Object>(entry->second["texels_per_cm"].data)[set.name] = Rounded(after);
        }
    }
    Array list, lost;
    for (auto& [part, entry] : parts) {
        if (keeps[part] < kSameDetail) lost.push_back(Object{{"piece", part.first}, {"source", plan.sources[part.second].name}, {"keeps", Rounded(keeps[part])}});
        list.push_back(std::move(entry));
    }
    report["parts"] = std::move(list);
    report["lost_detail"] = std::move(lost);
}

/// Repeats the edge of the islands over the gutter, and says what of the sheet is what.
Object FillGutter(Set& set) {
    const std::vector<std::uint32_t> nearest = NearestTexels(set.texels, set.gutter);
    for (auto& [role, image] : set.images) Fill(image, nearest, Blank(KindOf(role)));
    const auto covered = Count(set.texels.covered.size()), empty = static_cast<std::int64_t>(std::ranges::count(nearest, kNoTexel));
    const std::int64_t all = std::int64_t{set.size} * set.size;
    std::int64_t unpainted = 0;
    const auto at = [&](double side) { return static_cast<std::size_t>(std::clamp(side * set.size, 0.0, set.size - 1.0)); };
    for (const auto& uv : set.shown.to.uv) {
        const double u = (double{uv[0].u} + uv[1].u + uv[2].u) / 3.0, v = (double{uv[0].v} + uv[1].v + uv[2].v) / 3.0;
        if (nearest[at(1.0 - v) * set.size + at(u)] == kNoTexel) ++unpainted;
    }
    Array levels;
    for (std::size_t i = set.first_level; i < set.last_level; ++i) levels.push_back(Count(i));
    const auto widest = static_cast<std::int64_t>(*std::ranges::max_element(set.shown.side));
    return Object{{"size", static_cast<std::int64_t>(set.size)},
                  {"gutter_texels", static_cast<std::int64_t>(set.gutter)},
                  {"levels", std::move(levels)},
                  {"samples", widest * widest},
                  {"texels", Object{{"covered", covered}, {"gutter", all - covered - empty}, {"empty", empty}}},
                  {"uncovered", Rounded(1.0 - static_cast<double>(covered) / static_cast<double>(all))},
                  {"overlapping_texels", set.overlap},
                  {"unpainted_triangles", unpainted}};
}

}  // namespace

Object MergeMaps(const MergeFiles& files) {
    const std::string text = uv::ReadFile(files.plan);
    const MergePlan plan = ReadMergePlan(text, files.plan.parent_path());
    const PlanVariant* variant = nullptr;
    if (files.variant) {
        const auto found = std::ranges::find(plan.variants, *files.variant, &PlanVariant::name);
        if (found == plan.variants.end()) throw SurfaceError("the plan has no variant '" + *files.variant + "'");
        variant = &*found;
    }

    Job job{.plan = plan, .maps = {}, .roles = {}, .areas = {}, .dye = false, .hue = {}, .middle = {}, .order = {}, .strips = {}};
    for (const PlanSource& source : plan.sources) job.maps.push_back(source.maps);
    if (variant != nullptr) {
        for (std::size_t s = 0; s < job.maps.size(); ++s) {
            for (std::size_t r = 0; r < kRoles; ++r) {
                if (variant->maps[s][r]) job.maps[s][r] = variant->maps[s][r];
            }
        }
    }
    std::vector<Role> all = RolesOf(plan, job.maps);
    Array as_base, notes;
    const std::set<Role> hued = variant != nullptr ? TakeHues(*variant, job, all, notes) : std::set<Role>{};
    for (const Role role : all) {
        const bool differs = variant == nullptr || hued.contains(role) ||
                             std::ranges::any_of(variant->maps, [&](const PlanMaps& maps) { return maps[Index(role)].has_value(); });
        if (differs) {
            job.roles.push_back(role);
        } else {
            as_base.push_back(NameOf(role));
        }
    }
    if (plan.dye_in_mask) {
        job.dye = variant == nullptr;
        if (job.dye) {
            job.roles.push_back(Role::dye_mask);
        } else {
            as_base.push_back(NameOf(Role::dye_mask));
        }
    }
    if (job.roles.empty()) throw SurfaceError("no source has a map or a factor to write");
    for (const PlanLevel& level : plan.levels) {
        for (const PlanRange& range : level.ranges) {
            std::vector<std::size_t>& areas = job.areas[&range];
            for (std::size_t a = 0; a < plan.dye_areas.size(); ++a) {
                const DyeArea& area = plan.dye_areas[a];
                const bool part = area.parts.empty() || std::ranges::count(area.parts, range.region) > 0;
                const bool used = plan.dye_in_mask || (!job.hue.empty() && job.hue[a] > 0);
                if (used && area.source == range.source && area.piece == range.piece && part) areas.push_back(a);
            }
        }
    }

    // Each set is for the levels that show it.
    std::vector<Set> sets(plan.far_size > 0 ? 2 : 1);
    sets[0].name = "near";
    sets[0].size = plan.size;
    sets[0].gutter = plan.gutter;
    sets[0].last_level = plan.far_from_level;
    if (sets.size() > 1) {
        sets[1].name = "far";
        sets[1].size = plan.far_size;
        sets[1].gutter = plan.gutter / (plan.size / plan.far_size);
        sets[1].first_level = plan.far_from_level;
        sets[1].last_level = plan.levels.size();
    }
    uv::ParallelFor(sets.size(), uv::Workers(), [&](std::size_t i) { LayOut(plan, sets[i]); });
    for (Set& set : sets) {
        for (const Role role : job.roles) {
            exporter::PngImage& image = set.images[role];
            image.width = image.height = set.size;
            image.channels = role == Role::dye_mask ? 4 : 3;
            image.bitDepth = DepthOf(role, job.maps);
            image.samples.assign(std::size_t{set.size} * set.size * image.channels, 0);
        }
    }
    const std::uint64_t before = PaintAll(job, sets, notes);

    Object report{{"schema", "uz/merge-report/1"}, {"name", plan.name}, {"plan_sha256", core::Sha256Hex(text)}, {"left_out", plan.left_out}};
    if (variant != nullptr) {
        report["variant"] = variant->name;
        report["same_as_base"] = std::move(as_base);
        Array hues;
        for (std::size_t a = 0; a < job.hue.size(); ++a) {
            if (job.hue[a] == 0) continue;
            const DyeArea& area = plan.dye_areas[a];
            hues.push_back(Object{{"piece", area.piece}, {"id", area.id}, {"hue", Count(job.hue[a])}, {"middle", std::round(job.middle[a] * 1e5) / 1e5}});
        }
        if (!hues.empty()) report["hues"] = std::move(hues);
    }
    if (plan.size > 4096) report["allow_8192"] = plan.allow_8192;
    report["materials"] = Object{{"before", Count(plan.sources.size())}, {"after", 1}};
    Array baked;
    for (std::size_t s = 0; s < plan.sources.size(); ++s) {
        if (std::ranges::any_of(sets, [&](const Set& set) { return set.shown.repeats.contains(s); })) baked.push_back(plan.sources[s].name);
    }
    report["repeats_baked"] = std::move(baked);
    if (job.dye) {
        Array areas;
        for (const DyeArea& area : plan.dye_areas) areas.push_back(Object{{"piece", area.piece}, {"id", area.id}, {"channel", std::string(1, "rgba"[area.to])}});
        report["dye_areas"] = std::move(areas);
    }
    ReportParts(plan, sets, report);
    Object memory{{"before", Memory(before)}}, described;
    const fs::path folder = variant != nullptr ? files.out / uv::FromUtf8(variant->name) : files.out;
    std::vector<std::pair<std::string, std::string>> written;
    for (Set& set : sets) {
        Object entry = FillGutter(set);
        memory[set.name] = Memory(std::uint64_t{set.size} * set.size * job.roles.size());
        Array maps;
        for (auto& [role, image] : set.images) {
            const std::string name = plan.name + (set.name == "far" ? "_Far_" : "_") + NameOf(role) + ".png";
            written.emplace_back(name, exporter::EncodePngInBlocks(image));
            maps.push_back(Object{{"file", name}, {"role", NameOf(role)}, {"bits", static_cast<std::int64_t>(image.bitDepth)},
                                  {"sha256", core::Sha256Hex(written.back().second)}});
            image = {};
        }
        entry["maps"] = std::move(maps);
        described[set.name] = std::move(entry);
    }
    report["sets"] = std::move(described);
    report["memory_mib"] = std::move(memory);
    report["notes"] = std::move(notes);

    std::vector<fs::path> inputs{files.plan};
    for (const PlanLevel& level : plan.levels) inputs.push_back(level.mesh.path);
    for (const DyeArea& area : plan.dye_areas) inputs.push_back(area.mask.path);
    if (plan.hue_strips) inputs.push_back(plan.hue_strips->path);
    const auto add = [&](const PlanMaps& maps) {
        for (const auto& file : maps) {
            if (file) inputs.push_back(file->path);
        }
    };
    for (const PlanSource& source : plan.sources) add(source.maps);
    for (const PlanVariant& each : plan.variants) std::ranges::for_each(each.maps, add);
    for (const auto& [name, png] : written) {
        std::error_code ignored;
        for (const fs::path& input : inputs) {
            if (fs::equivalent(folder / name, input, ignored)) throw SurfaceError(name + " would be written over a file of the plan, which is only read");
        }
    }
    fs::create_directories(folder);
    for (const auto& [name, png] : written) uv::WriteFile(folder / name, png);
    uv::WriteFile(folder / "merge-report.json", core::json::WriteCanonical(report) + "\n");
    return report;
}

}  // namespace uzp::surface
