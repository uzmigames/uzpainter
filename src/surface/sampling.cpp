#include "surface/sampling.h"

#include <algorithm>
#include <cmath>

namespace uzp::surface {

namespace {

const std::vector<double>& LightOfCode() {
    static const std::vector<double> table = [] {
        std::vector<double> out(65536);
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = ToLight(static_cast<double>(i) / 65535.0);
        return out;
    }();
    return table;
}

/// The texel at `at` of a side of `count`.
std::size_t Place(double at, double count, bool repeat) {
    if (repeat) return static_cast<std::size_t>(std::clamp(at - std::floor(at / count) * count, 0.0, count - 1.0));
    return static_cast<std::size_t>(std::clamp(at, 0.0, count - 1.0));
}

}  // namespace

double ToLight(double code) { return code <= 0.04045 ? code / 12.92 : std::pow((code + 0.055) / 1.055, 2.4); }

double FromLight(double light) { return light <= 0.0031308 ? light * 12.92 : 1.055 * std::pow(light, 1.0 / 2.4) - 0.055; }

Sample At(const mesh::ImageRgba16& image, MapKind kind, double u, double v, bool repeat) {
    const double x = u * image.width - 0.5, y = (1.0 - v) * image.height - 0.5;
    const double left = std::floor(x), top = std::floor(y);
    const std::vector<double>& light = LightOfCode();
    Sample out{};
    for (int corner = 0; corner < 4; ++corner) {
        const double dx = corner & 1, dy = corner >> 1;
        const double weight = (dx > 0.0 ? x - left : 1.0 - (x - left)) * (dy > 0.0 ? y - top : 1.0 - (y - top));
        const std::uint16_t* texel =
            image.rgba.data() + 4 * (Place(top + dy, image.height, repeat) * image.width + Place(left + dx, image.width, repeat));
        for (std::size_t c = 0; c < 4; ++c) out[c] += weight * (kind == MapKind::colour && c < 3 ? light[texel[c]] : texel[c] / 65535.0);
    }
    return out;
}

Frame FrameAt(const Surface& surface, std::size_t triangle, const std::array<double, 3>& w) {
    const Vec3 normal = Blend(surface.normals[triangle], w), tangent = Blend(surface.tangents[triangle], w);
    return {tangent, Cross(normal, tangent) * surface.bitangent_sign[triangle], normal};
}

Vec3 Turned(Vec3 v, const Frame& from, const Frame& to) {
    const Vec3 place = from.tangent * v.x + from.bitangent * v.y + from.normal * v.z;
    const Vec3 a = Cross(to.bitangent, to.normal), b = Cross(to.normal, to.tangent), c = Cross(to.tangent, to.bitangent);
    const double volume = Dot(to.tangent, a);
    if (!(std::abs(volume) > 1e-12)) return {0.0, 0.0, Length(v)};
    return Unit(Vec3{Dot(place, a), Dot(place, b), Dot(place, c)} * (1.0 / volume)) * Length(v);
}

Sample NormalCode(const Sample& mean) {
    const double length = Length(Vec3{mean[0], mean[1], mean[2]});
    const double scale = length > 0.0 && std::abs(length - 1.0) > 0.02 ? 1.0 / length : 1.0;
    return {0.5 * mean[0] * scale + 0.5, 0.5 * mean[1] * scale + 0.5, 0.5 * mean[2] * scale + 0.5, mean[3]};
}

Area AreaOf(const Surface& surface, const std::function<bool(std::size_t)>& of) {
    Area out;
    for (std::size_t t = 0; t < surface.triangles.size(); ++t) {
        if (!of(t)) continue;
        const auto p = surface.Corners(t);
        const auto& uv = surface.uv[t];
        out.space += Length(Cross(p[1] - p[0], p[2] - p[0]));
        out.sheet += std::abs((double{uv[1].u} - uv[0].u) * (double{uv[2].v} - uv[0].v) - (double{uv[1].v} - uv[0].v) * (double{uv[2].u} - uv[0].u));
    }
    return {out.space / 2.0, out.sheet / 2.0};
}

void Put(exporter::PngImage& image, std::size_t texel, const Sample& sample) {
    const double most = image.bitDepth == 16 ? 65535.0 : 255.0;
    for (std::size_t c = 0; c < image.channels; ++c) {
        const std::size_t from = image.channels == 2 && c == 1 ? 3 : c;
        image.samples[texel * image.channels + c] = static_cast<std::uint16_t>(std::lround(std::clamp(sample[from], 0.0, 1.0) * most));
    }
}

void Fill(exporter::PngImage& image, const std::vector<std::uint32_t>& nearest, const Sample& blank) {
    for (std::size_t texel = 0; texel < nearest.size(); ++texel) {
        const std::uint32_t from = nearest[texel];
        if (from == texel) continue;
        if (from == kNoTexel) {
            Put(image, texel, blank);
        } else {
            std::copy_n(image.samples.begin() + static_cast<std::ptrdiff_t>(std::size_t{from} * image.channels), image.channels,
                        image.samples.begin() + static_cast<std::ptrdiff_t>(texel * image.channels));
        }
    }
}

Sample Blank(MapKind kind) { return kind == MapKind::normal ? Sample{128.0 / 255.0, 128.0 / 255.0, 1.0, 0.0} : Sample{}; }

}  // namespace uzp::surface
