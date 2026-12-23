#include "surface/transfer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <optional>

#include "export/png_writer.h"
#include "surface/pairs.h"
#include "uzp_core/manifest/sha256.h"

namespace uzp::surface {

namespace {

using core::json::Array;
using core::json::Object;

constexpr std::uint32_t kMostSamples = 8;  ///< along a side of a texel

std::size_t U(std::int32_t i) { return static_cast<std::size_t>(i); }

double ToLight(double code) { return code <= 0.04045 ? code / 12.92 : std::pow((code + 0.055) / 1.055, 2.4); }
double FromLight(double light) { return light <= 0.0031308 ? light * 12.92 : 1.055 * std::pow(light, 1.0 / 2.4) - 0.055; }

const std::vector<double>& LightOfCode() {
    static const std::vector<double> table = [] {
        std::vector<double> out(65536);
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = ToLight(static_cast<double>(i) / 65535.0);
        return out;
    }();
    return table;
}

using Sample = std::array<double, 4>;

/// The map at (u, v) between its four nearest texels: light for a colour, the code from 0 to 1 for the rest.
Sample At(const SourceMap& map, double u, double v) {
    const mesh::ImageRgba16& image = map.image;
    const double x = u * image.width - 0.5, y = (1.0 - v) * image.height - 0.5;
    const double left = std::floor(x), top = std::floor(y);
    const auto column = [&](double c) { return static_cast<std::size_t>(std::clamp(c, 0.0, image.width - 1.0)); };
    const auto row = [&](double r) { return static_cast<std::size_t>(std::clamp(r, 0.0, image.height - 1.0)); };
    Sample out{};
    for (int corner = 0; corner < 4; ++corner) {
        const double dx = corner & 1, dy = corner >> 1;
        const double weight = (dx > 0.0 ? x - left : 1.0 - (x - left)) * (dy > 0.0 ? y - top : 1.0 - (y - top));
        const std::uint16_t* texel = image.rgba.data() + 4 * (row(top + dy) * image.width + column(left + dx));
        for (std::size_t c = 0; c < 4; ++c) {
            out[c] += weight * (map.kind == MapKind::colour && c < 3 ? LightOfCode()[texel[c]] : texel[c] / 65535.0);
        }
    }
    return out;
}

/// The tangent frame of a triangle at `w`, as the shading reads it: the interpolated normal and
/// tangent and the bitangent they make, not made unit again (MikkTSpace).
struct Frame {
    Vec3 tangent, bitangent, normal;
};
Frame FrameAt(const Surface& surface, std::size_t triangle, const std::array<double, 3>& w) {
    const Vec3 normal = Blend(surface.normals[triangle], w), tangent = Blend(surface.tangents[triangle], w);
    return {tangent, Cross(normal, tangent) * surface.bitangent_sign[triangle], normal};
}

/// `v`, of the frame `from`, in the frame `to`, as long as it was; straight up when `to` is flat.
Vec3 Turned(Vec3 v, const Frame& from, const Frame& to) {
    const Vec3 place = from.tangent * v.x + from.bitangent * v.y + from.normal * v.z;
    const Vec3 a = Cross(to.bitangent, to.normal), b = Cross(to.normal, to.tangent), c = Cross(to.tangent, to.bitangent);
    const double volume = Dot(to.tangent, a);
    if (!(std::abs(volume) > 1e-12)) return {0.0, 0.0, Length(v)};
    return Unit(Vec3{Dot(place, a), Dot(place, b), Dot(place, c)} * (1.0 / volume)) * Length(v);
}

/// Centimetres between the texels of a sheet of `size`, over the whole surface.
double Spacing(const Surface& surface, std::int32_t material, double size) {
    double space = 0.0, sheet = 0.0;
    for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
        if (surface.material[t] != material) continue;
        const auto p = surface.Corners(t);
        const auto& uv = surface.uv[t];
        space += Length(Cross(p[1] - p[0], p[2] - p[0]));
        sheet += std::abs((double{uv[1].u} - uv[0].u) * (double{uv[2].v} - uv[0].v) - (double{uv[1].v} - uv[0].v) * (double{uv[2].u} - uv[0].u));
    }
    return sheet > 0.0 ? std::sqrt(space / sheet) / size : 0.0;
}

std::uint32_t Channels(const mesh::ImageRgba16& image) {
    const bool wide = image.bit_depth == 16;
    switch (image.color_type) {
        case 0: return 1;
        case 2: return 3;
        case 4: return wide ? 2 : 4;  // the writer has no 8-bit grey with alpha
        case 6: return 4;
        default: break;
    }
    for (std::size_t i = 3; i < image.rgba.size(); i += 4) {
        if (image.rgba[i] != 65535) return 4;
    }
    return 3;
}

const char* Name(MapKind kind) { return kind == MapKind::colour ? "colour" : kind == MapKind::normal ? "normal" : "data"; }

double Rounded(double v) { return std::round(v * 1e4) / 1e4; }

}  // namespace

MapKind KindOf(std::string_view stem) {
    const std::size_t at = stem.find_last_of("_- .");
    std::string word(at == std::string_view::npos ? stem : stem.substr(at + 1));
    for (char& c : word) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* name : {"basecolor", "basecolour", "albedo", "diffuse", "emissive", "emission"}) {
        if (word == name) return MapKind::colour;
    }
    return word == "normal" || word == "normals" ? MapKind::normal : MapKind::data;
}

TransferResult Transfer(const TransferInputs& in, const std::vector<SourceMap>& maps) {
    Texels texels = Rasterize(in.to, in.to_material, in.size);

    const Pieces source(in.from, in.from_material), target(in.to, in.to_material);
    const std::vector<std::int32_t> pair = Pair(in.to, target, in.from, source);
    // A piece of the source that has a pair is seen by its pair alone, the others by every piece.
    std::vector<std::int32_t> seen_by(U(source.count), -1);
    for (std::size_t p = 0; p < pair.size(); ++p) {
        if (pair[p] >= 0) seen_by[U(pair[p])] = static_cast<std::int32_t>(p);
    }
    std::vector<std::size_t> of_target(in.to.triangles.size());  // a triangle's place in the list of `target`
    for (std::size_t i = 0; i < target.triangles.size(); ++i) of_target[U(target.triangles[i])] = i;

    std::uint32_t widest = 1;
    for (const SourceMap& map : maps) widest = std::max({widest, map.image.width, map.image.height});
    const double target_step = Spacing(in.to, in.to_material, in.size), source_step = Spacing(in.from, in.from_material, widest);
    // A target texel over several of the source is the mean of as many samples.
    const double shrink = source_step > 0.0 ? target_step / source_step : 1.0;
    const auto side = static_cast<std::uint32_t>(std::clamp(std::ceil(shrink - 0.1), 1.0, double{kMostSamples}));

    std::vector<exporter::PngImage> images(maps.size());
    for (std::size_t m = 0; m < maps.size(); ++m) {
        images[m].width = images[m].height = in.size;
        images[m].channels = Channels(maps[m].image);
        images[m].bitDepth = maps[m].image.bit_depth == 16 ? 16 : 8;
        images[m].samples.assign(std::size_t{in.size} * in.size * images[m].channels, 0);
    }
    const auto put = [&](std::size_t m, std::size_t texel, const Sample& sample) {
        exporter::PngImage& image = images[m];
        const double most = image.bitDepth == 16 ? 65535.0 : 255.0;
        for (std::size_t c = 0; c < image.channels; ++c) {
            const std::size_t from = image.channels == 2 && c == 1 ? 3 : c;
            image.samples[texel * image.channels + c] = static_cast<std::uint16_t>(std::lround(std::clamp(sample[from], 0.0, 1.0) * most));
        }
    };

    std::vector<float> away(texels.covered.size(), -1.0f);
    ForRanges(texels.covered.size(), [&](std::size_t first, std::size_t last) {
        std::vector<Sample> sum(maps.size());
        std::vector<Texels::Place> places;
        for (std::size_t i = first; i < last; ++i) {
            const std::uint32_t texel = texels.covered[i];
            std::ranges::fill(sum, Sample{});
            places.clear();
            for (std::uint32_t s = 0; side > 1 && s < side * side; ++s) {
                const auto place = texels.At(in.to, texel, (s % side + 0.5) / side - 0.5, (s / side + 0.5) / side - 0.5);
                if (place) places.push_back(*place);
            }
            if (places.empty()) places.push_back({U(texels.triangle[texel]), texels.Weights(in.to, texel)});
            double found = 0.0, distance = 0.0;
            for (const Texels::Place& place : places) {
                const std::size_t t = place.triangle;
                std::array<double, 3> w = place.weights;
                // A hair inside the triangle, so that a point of an edge is of the triangle that shows it
                // and not of the one across, whose texels may be elsewhere in the sheet.
                for (double& each : w) each = each * (1.0 - 1e-9) + 1e-9 / 3.0;
                const Vec3 normal = target.facing[of_target[t]];
                const std::int32_t piece = target.piece[of_target[t]];
                const NearestPoint::Hit hit = source.nearest.Find(Blend(in.to.Corners(t), w), in.within_cm, [&](std::int32_t each) {
                    const std::int32_t by = seen_by[U(source.piece[U(each)])];
                    return (by == piece || by < 0 || pair[U(piece)] < 0) && Dot(source.facing[U(each)], normal) > 0.0;
                });
                if (hit.triangle < 0) continue;
                const std::size_t from = U(source.triangles[U(hit.triangle)]);
                double u = 0.0, v = 0.0;
                for (std::size_t k = 0; k < 3; ++k) {
                    u += hit.weights[k] * in.from.uv[from][k].u;
                    v += hit.weights[k] * in.from.uv[from][k].v;
                }
                std::optional<std::array<Frame, 2>> frames;
                for (std::size_t m = 0; m < maps.size(); ++m) {
                    Sample sample = At(maps[m], u, v);
                    if (maps[m].kind == MapKind::normal) {
                        if (!frames) frames = {FrameAt(in.from, from, hit.weights), FrameAt(in.to, t, w)};
                        const double green = in.directx ? -1.0 : 1.0;
                        const Vec3 turned = Turned({2.0 * sample[0] - 1.0, green * (2.0 * sample[1] - 1.0), 2.0 * sample[2] - 1.0}, (*frames)[0], (*frames)[1]);
                        sample = {turned.x, green * turned.y, turned.z, sample[3]};
                    }
                    for (std::size_t c = 0; c < 4; ++c) sum[m][c] += sample[c];
                }
                found += 1.0;
                distance = std::max(distance, hit.distance);
            }
            if (!(found > 0.0)) continue;
            away[i] = static_cast<float>(distance);
            for (std::size_t m = 0; m < maps.size(); ++m) {
                Sample mean = sum[m];
                for (double& each : mean) each /= found;
                if (maps[m].kind == MapKind::colour) {
                    for (std::size_t c = 0; c < 3; ++c) mean[c] = FromLight(mean[c]);
                } else if (maps[m].kind == MapKind::normal) {
                    // Of the codes' own length, within what they can say; unit where samples made it shorter.
                    const double length = Length(Vec3{mean[0], mean[1], mean[2]});
                    const double scale = length > 0.0 && std::abs(length - 1.0) > 0.02 ? 1.0 / length : 1.0;
                    for (std::size_t c = 0; c < 3; ++c) mean[c] = 0.5 * mean[c] * scale + 0.5;
                }
                put(m, texel, mean);
            }
        }
    });

    // What no source is near, by object, and the distances of the rest.
    std::map<std::int32_t, std::pair<std::int64_t, std::int64_t>> objects;
    std::vector<float> reached;
    std::int64_t missed = 0;
    for (std::size_t i = 0; i < away.size(); ++i) {
        std::int32_t& triangle = texels.triangle[texels.covered[i]];
        auto& [none, all] = objects[in.to.object[U(triangle)]];
        ++all;
        if (away[i] < 0.0f) {
            ++none;
            ++missed;
            triangle = -1;
        } else {
            reached.push_back(away[i]);
        }
    }
    if (reached.empty()) {
        throw SurfaceError("no texel of the target has the source within " + core::json::FormatDouble(in.within_cm) + " cm: are the meshes in the same place and unit?");
    }
    const std::vector<std::uint32_t> nearest_texel = NearestTexels(texels, in.padding);
    for (std::size_t m = 0; m < maps.size(); ++m) {
        exporter::PngImage& image = images[m];
        const Sample blank = maps[m].kind == MapKind::normal ? Sample{128.0 / 255.0, 128.0 / 255.0, 1.0, 0.0} : Sample{};
        for (std::size_t texel = 0; texel < nearest_texel.size(); ++texel) {
            const std::uint32_t from = nearest_texel[texel];
            if (from == texel) continue;
            if (from == kNoTexel) {
                put(m, texel, blank);
            } else {
                std::copy_n(image.samples.begin() + static_cast<std::ptrdiff_t>(std::size_t{from} * image.channels), image.channels,
                            image.samples.begin() + static_cast<std::ptrdiff_t>(texel * image.channels));
            }
        }
    }

    const auto share = [&](double part) {
        const auto at = reached.begin() + static_cast<std::ptrdiff_t>(part * static_cast<double>(reached.size() - 1));
        std::ranges::nth_element(reached, at);
        return Rounded(*at);
    };
    TransferResult out;
    out.pngs.resize(maps.size());
    uv::ParallelFor(maps.size(), uv::Workers(), [&](std::size_t m) { out.pngs[m] = exporter::EncodePng(images[m]); });
    Array files, holes;
    for (std::size_t m = 0; m < maps.size(); ++m) {
        files.push_back(Object{{"file", maps[m].name},
                               {"kind", Name(maps[m].kind)},
                               {"from_size", Array{static_cast<std::int64_t>(maps[m].image.width), static_cast<std::int64_t>(maps[m].image.height)}},
                               {"channels", static_cast<std::int64_t>(images[m].channels)},
                               {"bits", static_cast<std::int64_t>(images[m].bitDepth)},
                               {"sha256", core::Sha256Hex(out.pngs[m])}});
    }
    for (const auto& [object, counts] : objects) {
        if (counts.first > 0) holes.push_back(Object{{"object", in.to.objects[U(object)]}, {"missed", counts.first}, {"of", counts.second}});
    }
    const auto covered = static_cast<std::int64_t>(texels.covered.size());
    out.report = Object{{"size", static_cast<std::int64_t>(in.size)},
                        {"samples", static_cast<std::int64_t>(side * side)},
                        {"within_cm", in.within_cm},
                        {"texel_cm", Object{{"from", Rounded(source_step)}, {"to", Rounded(target_step)}}},
                        {"texels", covered},
                        {"missed", missed},
                        {"coverage", Rounded(1.0 - static_cast<double>(missed) / static_cast<double>(covered))},
                        {"missed_objects", std::move(holes)},
                        {"pieces", Object{{"of", static_cast<std::int64_t>(target.count)},
                                          {"paired", static_cast<std::int64_t>(std::ranges::count_if(pair, [](std::int32_t p) { return p >= 0; }))}}},
                        {"distance_cm", Object{{"median", share(0.5)}, {"p99", share(0.99)}, {"max", share(1.0)}}},
                        {"maps", std::move(files)}};
    return out;
}

}  // namespace uzp::surface
