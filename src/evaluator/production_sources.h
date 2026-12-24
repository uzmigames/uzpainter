#pragma once

// The sources only the production profile evaluates (profile.h `EvaluatorProfile::production`,
// decision 433). The exact profiles refuse everything that is not recorded against the reference
// program; a production project paints with it instead, by the rules below, and its export receipt
// names every node that used one ("uncertified").
//
// - Bitmap: any 8- or 16-bit image, of any size, through a UV or `Triplanar` projection at any
//   scale. The samples are filtered as float32 values: bilinear when a texel of the set covers at
//   most one of the bitmap; below that `BilinearHQ` takes the nine taps projection_uv.h states, each
//   from the two nearest mip levels at a third of the footprint, and fades from the plain bilinear
//   sample as the footprint grows from one to two texels, and `BilinearSharp` one sample at a LOD
//   bias of -1.5. A mip level is the area average of the one above.
// - Pattern: one of UzPainter's own grunges (production_patterns.h), sampled the same way.
// - `Triplanar` places the image on the three axis planes of the mesh's bounding box, one tile of
//   scale 1 as large as the box's longest side, centred on the box: with q the surface point
//   (surface_raster.h) the plane facing +-x reads u = 1/2 -+ q_z, the plane facing +-y v (upwards)
//   = 1/2 -+ q_z with u = 1/2 + q_x, and the plane facing +-z u = 1/2 +- q_x, with v = 1/2 + q_y on
//   the two upright ones; each then goes through the UV transformation. The planes mix by the
//   vertex normal, w_i = max(n_i^2 - max(n^2) + b, 0) normalised, b = 1 - hardness. Fitted on the
//   exports of a production asset: the six directions and the 1/2 offsets are exact there; the
//   weights and the filter are the closest of the forms tried.
// - Colour selection: 1 where the ID mesh map's code is within `tolerance` of one of the colours on
//   every component, falling to 0 over (1 - hardness) tolerance beyond it, times the output value.
//   The colour given is decoded from sRGB before it meets the map's raw codes, as the reference does.
// - Mask: one of the production masks below, UzPainter's own recipes over the ambient occlusion and
//   curvature mesh maps, tuned until they select what the reference's smart masks of the same
//   purpose select on the same asset. They are not those masks: the breakup is a different grunge.
// - Occlusion: the own Ambient Occlusion generator (production_effects.h) over the AO mesh map.

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "evaluator/formats.h"
#include "evaluator/geometry_mask.h"
#include "evaluator/hash.h"
#include "evaluator/production_effects.h"
#include "evaluator/projection_uv.h"
#include "evaluator/resources.h"
#include "render/backend.h"
#include "uzp_core/types/layers.h"
#include "uzp_core/types/project.h"

namespace uzp::evaluator {

/// `uzasset://production-grunge/<pattern id>@1` and `uzasset://production-mask/<mask id>@<version>`.
inline constexpr std::string_view kProductionGrungeFamily = "production-grunge";
inline constexpr std::string_view kProductionMaskFamily = "production-mask";
/// The hardness of a triplanar projection that states none.
inline constexpr double kTriplanarHardness = 0.8;

struct RasterSource {
    enum class Kind : uint8_t { Bitmap, Pattern, ColourSelection, Mask, Occlusion };
    Kind kind = Kind::Bitmap;
    /// Bitmap: the content hash; ColourSelection: the ID mesh map's. Pattern, Mask and Occlusion: the id.
    std::string image;
    /// Bitmap and Pattern: the transform, wrap and filter, of the UVs or, `triplanar`, of each plane.
    UvProjection projection;
    bool triplanar = false;
    double hardness = kTriplanarHardness;
    /// Bitmap: sRGB codes, decoded before the filter; the Height channel's [-1, 1] range; the green
    /// codes of a normal map inverted (projection_uv.h, dag.h).
    bool srgbDecode = false;
    bool signedRange = false;
    bool invertGreen = false;
    /// The texture set's material, whose surface a triplanar projection or a mask reads.
    std::string material;
    /// ColourSelection: the decoded colours and the parameters.
    std::vector<std::array<float, 3>> colours;
    float tolerance = 0.0f;
    float selectionHardness = 1.0f;
    float output = 1.0f;
    /// ColourSelection: the value outside the selection; none leaves the mask as it is there.
    std::optional<float> background;
    /// Mask: the content hashes of the mesh maps, empty when the set has none (an unoccluded, flat
    /// surface). Occlusion: the AO map's.
    std::string ambientOcclusion;
    std::string curvature;
    /// Occlusion: the generator's parameters (production_effects.h `ReadOwnParameters`).
    std::vector<double> parameters;

    /// Whether the raster leaves texels uncovered (its tiles need a coverage plane).
    [[nodiscard]] bool MayUncover() const {
        return kind == Kind::ColourSelection ? !background : !triplanar && projection.MayUncover();
    }
    void Hash(HashWriter& writer) const;
    /// The content hashes of the resources the raster reads.
    [[nodiscard]] std::vector<std::string> Resources() const;
    /// What the source is, for a receipt: "Triplanar projection of a bitmap", ...
    [[nodiscard]] std::string Describe() const;
};

/// A production mask: an own recipe over the mesh maps. A recipe never changes once a project may name
/// it: a better one is a new version beside it.
struct ProductionMask {
    std::string_view id;
    /// The reference smart mask it stands in for, by name.
    std::string_view replaces;
    std::string_view version = "1";
    /// Whether a newer version has taken over the reference name.
    bool superseded = false;

    /// `uzasset://production-mask/<id>@<version>`.
    [[nodiscard]] std::string Asset() const;
};

/// Every mask this build evaluates, the superseded ones too.
[[nodiscard]] const std::vector<ProductionMask>& ProductionMasks();

/// The mask that stands in for the reference smart mask `referenceName` today, or null.
[[nodiscard]] const ProductionMask* ProductionMaskFor(std::string_view referenceName);

/// The mask that has replaced the one of `asset`, an `uzasset://production-mask/...` URL; null when
/// that one is the current version or no mask of this build.
[[nodiscard]] const ProductionMask* NewerProductionMask(std::string_view asset);

/// The production pattern id of a reference grunge name, or empty.
[[nodiscard]] std::string_view ProductionGrungeFor(std::string_view referenceName);
/// Every (reference name, pattern id) pair `ProductionGrungeFor` knows.
[[nodiscard]] const std::vector<std::pair<std::string_view, std::string_view>>& ProductionGrunges();

/// The id of `asset`, a `uzasset://<family>/<id>@<version>` URL of `family`, when this build has it;
/// `<id>@<version>` for a version other than 1.
[[nodiscard]] std::optional<std::string> ProductionAssetId(std::string_view asset, std::string_view family);

/// Sets `source` to sample through `projection`, a `Triplanar` one: its UV transformation and filter,
/// and from its `params` the `hardness`. Fails with `unsupported_source` for a moved, turned or scaled
/// projection box and a shape crop, which no measurement covers.
[[nodiscard]] render::Result<void> SetTriplanar(RasterSource& source, const core::Projection& projection,
                                                const std::string& material, core::Id node);

/// The parameters of a colour-selection effect as `core::Effect::color_selection` holds them:
/// `colors` (working-space triples as the API gives them), `tolerance`, `hardness`, `output_value`,
/// `background_color` (`Transparent`, `Black`, `White` or `Gray`) and `id_mask` (the content hash of
/// the map to select from, or null for the set's ID mesh map).
struct ColourSelection {
    std::vector<std::array<double, 3>> colors;
    double tolerance = 0.1;
    double hardness = 1.0;
    double output_value = 1.0;
    std::string background_color = "Transparent";
    std::optional<std::string> id_mask;

    /// Fails with `invalid_argument` for a value of the wrong type or outside [0, 1].
    static render::Result<ColourSelection> Read(const std::optional<core::json::Object>& params, core::Id node);
    [[nodiscard]] core::json::Object Write() const;
};

/// The raster of a colour-selection effect on `set`; `missing_resource` when it selects from an ID
/// mesh map the set does not have.
[[nodiscard]] render::Result<RasterSource> ColourSelectionSource(const ColourSelection& selection,
                                                                 const core::TextureSet& set, core::Id node);

/// The raster of the production mask `id` on `set`.
[[nodiscard]] RasterSource MaskSource(std::string id, const core::TextureSet& set);

/// The raster of the own Ambient Occlusion generator with `parameters` on `set`. Its tiles fail with
/// `missing_resource` when the set has no AO mesh map.
[[nodiscard]] RasterSource OcclusionSource(std::vector<double> parameters, const core::TextureSet& set);

/// The mesh map `image` of `usage` at the size of its set, in 16-bit codes: itself when it has that
/// size, else resampled as a bitmap is. An ID map takes its nearest texels, whose colours do not mix;
/// a Normal map is flat where the bake wrote nothing, code 0 in every component.
[[nodiscard]] std::shared_ptr<const DecodedImage> AtSetSize(std::shared_ptr<const DecodedImage> image,
                                                            core::MeshMapUsage usage, uint32_t width, uint32_t height);

/// The decoded inputs the rasters share, kept for one evaluation (evaluate.h `EvalEnvironment`).
struct ProductionCache {
    struct Mips;
    struct MaskInputs;
    std::unordered_map<std::string, std::shared_ptr<const Mips>> mips;
    std::unordered_map<std::string, std::shared_ptr<const MaskInputs>> maskInputs;
    /// The generator's sheets (`RasterSource::Kind::Occlusion`), by map, size and parameters.
    std::unordered_map<std::string, std::shared_ptr<const std::vector<float>>> occlusion;
    /// The 16-bit codes of the blurred mask sheets (dag.h `DagEffect::Kind::Blur`), by the effect's hash.
    std::unordered_map<std::string, std::shared_ptr<const std::vector<uint16_t>>> blurred;
    /// The values of an uploaded tile image, for the next one: new memory costs as much as the raster.
    std::vector<uint32_t> spare;

    /// Drops what belongs to one layer, its bitmaps and its blurred sheets; the patterns and what is made
    /// of the mesh maps stay for the next one.
    void KeepShared();
};

/// The window of `source` at (`x0`, `y0`), `width` x `height` texels of a `setWidth` x `setHeight`
/// set, as the stored codes of a tile of `format` (cpu_store.h `StoreValue`), with the coverage
/// plane when `format` has one: what `ITileStore::Upload` takes. Fails with `missing_resource` when
/// a bitmap or the mesh is not there and with `unsupported_source` for an image it cannot read. With
/// an `area` (tile_area.h) the image holds those texels only.
[[nodiscard]] render::Result<DecodedImage> ProductionTile(
    const RasterSource& source, const TileFormat& format, uint32_t setWidth, uint32_t setHeight, uint32_t x0,
    uint32_t y0, uint32_t width, uint32_t height, std::shared_ptr<const TileArea> area,
    const IResourceProvider* resources, const IGeometryMaskProvider* geometry, ProductionCache& cache, core::Id node);

}  // namespace uzp::evaluator
