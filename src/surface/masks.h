#pragma once

// The part masks (`SURFACE.md` §2): 16-bit images computed from a mesh and the names of its parts.
// Each is one measure of the surface (the way along a part, the distance to another part or to a rim, how far
// the high stands out, a baked map, noise, a net of cells, a tree of veins, rings), with the two values between
// which it goes from 0 to 1.

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "mesh/mask_image.h"
#include "surface/cells.h"
#include "surface/grain.h"
#include "surface/relief.h"
#include "surface/surface.h"
#include "surface/veins.h"
#include "uzp_core/manifest/json.h"

namespace uzp::surface {

enum class Measure { along, near, rim, noise, relief, map, cells, veins, around };

/// A value of the measure; or how many percent of what the mask is on lie below it.
struct End {
    double value = 0.0;
    bool percent = false;
};

struct MaskSpec {
    std::string name;
    Measure measure = Measure::along;
    End zero{0.0}, one{1.0};            ///< the values of the measure where the mask is 0 and 1
    bool linear = false;                ///< else eased at both ends
    bool round = false;                 ///< else; or as a tube rises out of a surface, for a height
    std::vector<std::string> on;        ///< where it is painted: part names, `*`, `#RRGGBB`; empty: everywhere
    std::vector<std::string> to;        ///< `near`: what the distance is to
    std::vector<std::string> root;      ///< `along`: the parts a piece grows from; empty: its open rim
    std::optional<double> crease;       ///< `rim`: also the edges that turn by this many degrees
    double size = 0.0;                  ///< `relief`: of the smoothing, in centimetres
    std::string from;                   ///< `map`: the last word of the map's name
    std::optional<Net> net;             ///< `cells`
    std::optional<Tree> tree;           ///< `veins`
    std::optional<std::array<double, 3>> axis;    ///< `around`: the way it is seen along
    std::optional<std::array<double, 3>> centre;  ///< `around`: in centimetres; the middle of each piece without it
    std::optional<Grain> grain;         ///< what `noise` measures, or what moves another measure
    double by = 0.0;                    ///< how far the grain moves it, in its unit, up and down
    std::optional<Grain> speckle;       ///< breaks the whole way from 0 to 1 into spots
    double speckled = 1.0;              ///< how much of it, 0 to 1
    double strength = 1.0;              ///< the mask where the measure says 1
    std::vector<std::string> times, minus;  ///< masks above it in the file that multiply it, or cut it
    std::vector<std::string> either;    ///< masks above: the largest of them and this one, also beyond `on`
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
    High* high = nullptr;                   ///< for `relief` and for a grain along the folds
    const std::map<std::string, mesh::ImageRgba16>* maps = nullptr;  ///< for `map`, by `MaskSpec::from`
};

/// The masks of `recipe`, in its order. Throws `SurfaceError` naming the mask at fault.
std::vector<MaskImage> ComputeMasks(const MaskInputs& inputs, const std::vector<MaskSpec>& recipe);

}  // namespace uzp::surface
