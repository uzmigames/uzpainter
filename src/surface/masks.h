#pragma once

// The part masks (`SURFACE.md` §2): 16-bit images computed from a mesh and the names of its parts.
// Each is one measure of the surface (the way along a part, the distance to another part or to a
// rim, noise), with the two values between which it goes from 0 to 1.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "mesh/mask_image.h"
#include "surface/surface.h"
#include "uzp_core/manifest/json.h"

namespace uzp::surface {

enum class Measure { along, near, rim, noise };

/// Value noise in space: `cell` is the size of its largest patches, in centimetres.
struct Grain {
    std::array<double, 3> cell{};  ///< along the axes of the file's scene; {across, across, along} a part
    bool with_part = false;
    int octaves = 3;
    std::int64_t seed = 0;
    bool ridge = false;  ///< the thin lines where the noise crosses its middle
};

struct MaskSpec {
    std::string name;
    Measure measure = Measure::along;
    double zero = 0.0, one = 1.0;       ///< the values of the measure where the mask is 0 and 1
    bool linear = false;                ///< else eased at both ends
    std::vector<std::string> on;        ///< where it is painted: part names, `*`, `#RRGGBB`; empty: everywhere
    std::vector<std::string> to;        ///< `near`: what the distance is to
    std::vector<std::string> root;      ///< `along`: the parts a piece grows from; empty: its open rim
    std::optional<double> crease;       ///< `rim`: also the edges that turn by this many degrees
    std::optional<Grain> grain;         ///< what `noise` measures, or what moves another measure
    double by = 0.0;                    ///< how far the grain moves it, in its unit, up and down
    std::vector<std::string> times, minus;  ///< masks above it in the file that multiply it, or cut it
};

/// Reads a recipe, `uzpainter/part-masks/1`. Throws `SurfaceError` naming the key at fault.
std::vector<MaskSpec> ReadMaskRecipe(std::string_view text);

/// The part of each triangle, and the names of the parts.
struct Parts {
    std::vector<std::string> names;
    std::vector<std::int32_t> of;
};

struct MaskImage {
    std::string name;
    std::string png;  ///< one 16-bit channel
    core::json::Object report;
};

struct MaskInputs {
    const Surface& surface;
    const Parts& parts;
    std::int32_t material = 0;
    std::uint32_t size = 4096;
    std::uint32_t padding = 16;           ///< texels the masks go on beyond the islands
    const mesh::ImageRgba16* id = nullptr;  ///< the ID map `#RRGGBB` names colours of
};

/// The masks of `recipe`, in its order. Throws `SurfaceError` naming the mask at fault.
std::vector<MaskImage> ComputeMasks(const MaskInputs& inputs, const std::vector<MaskSpec>& recipe);

/// The noise at `p`, from 0 to 1 around 0.5: octaves of value noise, each half as large and as
/// strong as the one before. The same everywhere for the same numbers.
double NoiseAt(Vec3 p, const Grain& grain);

}  // namespace uzp::surface
