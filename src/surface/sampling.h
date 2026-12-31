#pragma once

// Maps read between their texels and written again on another UV, as `transfer` and `merge` do it: a
// colour is averaged as light, a normal is turned from one tangent frame to another.

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include "export/png_writer.h"
#include "mesh/mask_image.h"
#include "surface/surface.h"

namespace uzp::surface {

/// `colour` is averaged as light (its samples are sRGB), `data` as it is, `normal` is turned from the
/// tangent frame of the source to that of the target.
enum class MapKind { data, colour, normal };

using Sample = std::array<double, 4>;

/// The code from 0 to 1 of an sRGB sample for its light, and back.
double FromLight(double light);
double ToLight(double code);

/// The map at (u, v) between its four nearest texels: light for a colour, the code from 0 to 1 for the
/// rest. Beyond the sheet its edge goes on, or with `repeat` the sheet begins again.
Sample At(const mesh::ImageRgba16& image, MapKind kind, double u, double v, bool repeat = false);

/// The tangent frame of a triangle at `w`, as the shading reads it: the interpolated normal and
/// tangent and the bitangent they make, not made unit again (MikkTSpace).
struct Frame {
    Vec3 tangent, bitangent, normal;
};
Frame FrameAt(const Surface& surface, std::size_t triangle, const std::array<double, 3>& w);

/// `v`, of the frame `from`, in the frame `to`, as long as it was; straight up when `to` is flat.
Vec3 Turned(Vec3 v, const Frame& from, const Frame& to);

/// The code from 0 to 1 of the mean of normals: of the codes' own length, within what they can say; unit
/// where samples made it shorter.
Sample NormalCode(const Sample& mean);

/// What the triangles that `of` accepts have in space, in square centimetres, and on the sheet, where
/// the whole sheet is 1.
struct Area {
    double space = 0.0, sheet = 0.0;
};
Area AreaOf(const Surface& surface, const std::function<bool(std::size_t)>& of);

/// Writes `sample`, from 0 to 1, as the codes of `image`; its two channels are the first and the last.
void Put(exporter::PngImage& image, std::size_t texel, const Sample& sample);

/// Gives each texel the codes of the one `nearest` names (`NearestTexels`), and `blank` where it names none.
void Fill(exporter::PngImage& image, const std::vector<std::uint32_t>& nearest, const Sample& blank);

/// Straight up for a normal, black for the rest.
Sample Blank(MapKind kind);

}  // namespace uzp::surface
