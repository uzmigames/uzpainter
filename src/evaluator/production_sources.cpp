#include "evaluator/production_sources.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <utility>

#include "evaluator/arith.h"
#include "evaluator/cpu_store.h"
#include "evaluator/error.h"
#include "evaluator/parallel.h"
#include "evaluator/production_patterns.h"
#include "evaluator/surface_raster.h"
#include "evaluator/tile_area.h"

namespace uzp::evaluator {

namespace {

using render::TexelEncoding;

/// Raise it when any raster of this file changes for the same source.
constexpr uint32_t kProductionSourcesVersion = 1;
/// The blur radii below are in texels of a set of this width.
constexpr float kMaskReferenceWidth = 4096.0f;

/// The IEC 61966-2-1 decode.
float DecodeSrgb(float x) { return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f); }

std::optional<double> NumberOf(const core::json::Value& value) {
    if (const auto* integer = std::get_if<std::int64_t>(&value.data)) return static_cast<double>(*integer);
    if (const auto* number = std::get_if<double>(&value.data)) return *number;
    return std::nullopt;
}

/// A code of `image` as a value.
float ValueOf(const DecodedImage& image, uint32_t stored) {
    switch (image.encoding) {
        case TexelEncoding::Unorm8: return static_cast<float>(stored) / 255.0f;
        case TexelEncoding::Unorm16: return static_cast<float>(stored) / 65535.0f;
        case TexelEncoding::Float16:
        case TexelEncoding::Float32: return std::bit_cast<float>(stored);
    }
    return 0.0f;
}

struct Recipe {
    ProductionMask mask;
    /// The selection t = min(occlusion o + fine c + broad C + offset, cap) + breakup (g - 1/2)
    /// + grain (n - 1/2), less `bite` with a sharp rim where g is darker than `rim`. o = 1 - AO, c and
    /// C are the curvature above flat blurred over 2 and 8 texels, g is the breakup pattern and n one
    /// independent value a texel (`texel-grain`), into which the transition dissolves. The mask is
    /// low + (high - low) / (1 + exp(-t)): a bite takes a selected place back to `low`, and `cap`
    /// keeps the strongest edges within a bite's reach.
    float occlusion;
    float fine;
    float broad;
    float offset;
    float cap;
    float low;
    float high;
    std::string_view pattern;
    float breakup;
    float grain;
    float bite;
    float rim;
    /// Tiles of the pattern along the mesh's longest side.
    float tiles;
    /// The mask is the pattern's peaks on upright surfaces instead: runs of liquid.
    bool runs = false;
    /// Weights in t of the occlusion and of the curvature as they were baked, not blurred: the one-texel
    /// speckle of the map is what breaks the transition, wherever the shadow is neither open nor full.
    float speckleOcclusion = 0.0f;
    float speckleCurvature = 0.0f;
};

/// Before the name of a pattern in `ProductionCache::mips`; a bitmap has its SHA-256 there.
const std::string kPatternKey = "pattern/";

constexpr float kUncapped = std::numeric_limits<float>::infinity();

/// Tuned on one production asset (its baked maps at 4096 and the masks its accepted paint shows).
/// Version 2 matches the lightness and the detail bands of that paint, by region and by depth of
/// shadow (PRODUCTION.md section 4); version 1 stays for the projects that name it.
constexpr std::array<Recipe, 7> kRecipes{{
    {{"occlusion-strong", "Occlusion Strong", "2"}, -4.0f, -12.8f, -18.5f, -7.44f, kUncapped, 0.0f, 0.9f, "soil-breakup", 4.3f, 6.1f, 0.0f, 0.0f, 14.0f, false, 36.0f, -29.0f},
    {{"edges-uber", "Edges Uber", "2"}, 0.0f, 4.4f, 0.0f, -3.07f, kUncapped, 0.0f, 1.0f, "wear-breakup", 12.0f, 5.8f, 0.0f, 0.0f, 5.0f, false, -6.0f, 18.7f},
    {{"dirt-cavities", "Dirt Cavities", "2"}, 0.0f, -3.0f, -25.0f, -3.78f, kUncapped, 0.067f, 0.97f, "soil-breakup", 0.0f, 7.2f, 0.0f, 0.0f, 14.0f, false, 9.75f, -10.8f},
    {{"occlusion-strong", "Occlusion Strong", "1", true}, 26.0f, -10.0f, -15.5f, -4.45f, kUncapped, 0.0f, 1.0f, "soil-breakup", 1.0f, 4.3f, 0.0f, 0.0f, 14.0f},
    {{"edges-uber", "Edges Uber", "1", true}, -15.0f, 95.0f, 68.0f, -4.6f, 4.0f, 0.11f, 0.70f, "wear-breakup", 2.0f, 1.0f, 8.0f, 0.21f, 5.0f},
    {{"dirt-cavities", "Dirt Cavities", "1", true}, 32.5f, -22.0f, -18.0f, -4.6f, kUncapped, 0.065f, 1.0f, "soil-breakup", -1.2f, 5.2f, 0.0f, 0.0f, 14.0f},
    {{"water-drips", "Water Drips"}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.55f, "run-leaks", 0.0f, 0.0f, 0.0f, 0.0f, 4.0f, true},
}};

/// What a `RasterSource` calls a mask: the bare id for version 1, so that stored results keep their keys.
std::string KeyOf(const ProductionMask& mask) {
    std::string key(mask.id);
    if (mask.version != "1") key.append("@").append(mask.version);
    return key;
}

const Recipe* RecipeOf(std::string_view key) {
    const auto it = std::find_if(kRecipes.begin(), kRecipes.end(), [&](const Recipe& r) { return KeyOf(r.mask) == key; });
    return it == kRecipes.end() ? nullptr : &*it;
}

}  // namespace

/// An image as float32 values with its mip chain, each level the area average of the one above.
struct ProductionCache::Mips {
    struct Level {
        uint32_t width = 0;
        uint32_t height = 0;
        std::vector<float> values;
    };
    uint32_t channels = 1;
    std::vector<Level> levels;
};

/// The mesh maps a mask reads, over the set: the occlusion and the curvatures of `Recipe`.
struct ProductionCache::MaskInputs {
    std::vector<float> occlusion;
    std::vector<float> fine;
    std::vector<float> broad;
    std::vector<float> speckleOcclusion;
    std::vector<float> speckleCurvature;
};

namespace {

using Mips = ProductionCache::Mips;
using MaskInputs = ProductionCache::MaskInputs;

/// The area average of `from` along one axis: `count` cells of `stride`-spaced texels, on every line.
void Halve(const std::vector<float>& from, uint32_t channels, uint32_t lines, uint32_t fromCount, uint32_t toCount,
           bool alongRows, uint32_t rowTexels, uint32_t toRowTexels, std::vector<float>& to) {
    const double ratio = static_cast<double>(fromCount) / toCount;
    ForEachRange(lines, [&](size_t first, size_t last) {
        for (size_t line = first; line < last; ++line) {
            for (uint32_t t = 0; t < toCount; ++t) {
                const double begin = t * ratio;
                const double end = begin + ratio;
                for (uint32_t c = 0; c < channels; ++c) {
                    double sum = 0.0;
                    for (auto s = static_cast<uint32_t>(begin); s < fromCount && s < end; ++s) {
                        const double weight = std::min(end, s + 1.0) - std::max(begin, static_cast<double>(s));
                        const size_t texel = alongRows ? line * rowTexels + s : size_t{s} * rowTexels + line;
                        sum += weight * from[texel * channels + c];
                    }
                    const size_t texel = alongRows ? line * toRowTexels + t : size_t{t} * toRowTexels + line;
                    to[texel * channels + c] = static_cast<float>(sum / ratio);
                }
            }
        }
    });
}

void BuildLevels(Mips& mips) {
    while (mips.levels.back().width > 1 || mips.levels.back().height > 1) {
        const Mips::Level& above = mips.levels.back();
        Mips::Level next;
        next.width = std::max(1u, above.width / 2);
        next.height = std::max(1u, above.height / 2);
        std::vector<float> narrowed(size_t{next.width} * above.height * mips.channels);
        Halve(above.values, mips.channels, above.height, above.width, next.width, true, above.width, next.width, narrowed);
        next.values.resize(size_t{next.width} * next.height * mips.channels);
        Halve(narrowed, mips.channels, next.width, above.height, next.height, false, next.width, next.width, next.values);
        mips.levels.push_back(std::move(next));
    }
}

/// `std::floor`, without the library call: it runs several times a sample.
float Floor(float x) {
    if (!(std::fabs(x) < 8388608.0f)) return x;  // 2^23: no fraction from there on
    const float whole = static_cast<float>(static_cast<int32_t>(x));
    return whole > x ? whole - 1.0f : whole;
}

/// The value of `level` between its four texels around (`u`, `row`), the image's unit coordinates
/// (row downwards), repeated.
void Bilinear(const Mips::Level& level, uint32_t channels, float u, float row, float* out) {
    const float x = (u - Floor(u)) * static_cast<float>(level.width) - 0.5f;
    const float y = (row - Floor(row)) * static_cast<float>(level.height) - 0.5f;
    const float bx = Floor(x);
    const float by = Floor(y);
    const float tx = x - bx;
    const float ty = y - by;
    const auto wrap = [](int32_t i, uint32_t n) {
        const auto count = static_cast<int32_t>(n);
        return static_cast<size_t>(i < 0 ? i + count : i >= count ? i - count : i);
    };
    const size_t x0 = wrap(static_cast<int32_t>(bx), level.width);
    const size_t x1 = wrap(static_cast<int32_t>(bx) + 1, level.width);
    const size_t y0 = wrap(static_cast<int32_t>(by), level.height) * level.width;
    const size_t y1 = wrap(static_cast<int32_t>(by) + 1, level.height) * level.width;
    const float* v = level.values.data();
    for (uint32_t c = 0; c < channels; ++c) {
        const float top = v[(y0 + x0) * channels + c] * (1.0f - tx) + v[(y0 + x1) * channels + c] * tx;
        const float bottom = v[(y1 + x0) * channels + c] * (1.0f - tx) + v[(y1 + x1) * channels + c] * tx;
        out[c] = top * (1.0f - ty) + bottom * ty;
    }
}

/// The two mip levels around `lod` and the weight of the coarser one.
struct Lod {
    size_t level = 0;
    float next = 0.0f;
};

Lod LodOf(const Mips& mips, float lod) {
    const float top = static_cast<float>(mips.levels.size() - 1);
    const float clamped = std::clamp(lod, 0.0f, top);
    const float base = Floor(clamped);
    return {static_cast<size_t>(base), clamped - base};
}

void Trilinear(const Mips& mips, const Lod& lod, float u, float row, float* out) {
    Bilinear(mips.levels[lod.level], mips.channels, u, row, out);
    if (lod.next <= 0.0f) return;
    std::array<float, 3> coarser{};
    Bilinear(mips.levels[lod.level + 1], mips.channels, u, row, coarser.data());
    for (uint32_t c = 0; c < mips.channels; ++c) out[c] += (coarser[c] - out[c]) * lod.next;
}

/// One sample of an image: the point and its change per column and per row of the set, all in the
/// image's unit coordinates (row downwards).
struct Tap {
    std::array<float, 2> at{};
    std::array<float, 2> perColumn{};
    std::array<float, 2> perRow{};
};

void Filter(const Mips& mips, core::FilteringMode filter, const Tap& tap, float* out) {
    const auto w = static_cast<float>(mips.levels.front().width);
    const auto h = static_cast<float>(mips.levels.front().height);
    if (filter == core::FilteringMode::Nearest) {
        const Mips::Level& level = mips.levels.front();
        const auto x = std::min(static_cast<uint32_t>((tap.at[0] - Floor(tap.at[0])) * w), level.width - 1);
        const auto y = std::min(static_cast<uint32_t>((tap.at[1] - Floor(tap.at[1])) * h), level.height - 1);
        for (uint32_t c = 0; c < mips.channels; ++c) out[c] = level.values[(size_t{y} * level.width + x) * mips.channels + c];
        return;
    }
    const float column = std::hypot(tap.perColumn[0] * w, tap.perColumn[1] * h);
    const float row = std::hypot(tap.perRow[0] * w, tap.perRow[1] * h);
    const float footprint = std::max(column, row);
    if (footprint <= 1.0f) {
        Bilinear(mips.levels.front(), mips.channels, tap.at[0], tap.at[1], out);
        return;
    }
    if (filter == core::FilteringMode::BilinearSharp) {
        Trilinear(mips, LodOf(mips, std::log2(footprint) - 1.5f), tap.at[0], tap.at[1], out);
        return;
    }
    const Lod lod = LodOf(mips, std::log2(footprint / 3.0f));
    std::array<float, 3> sum{};
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const float a = static_cast<float>(dx) / 3.0f;
            const float b = static_cast<float>(dy) / 3.0f;
            const float weight = (dx == 0 ? 2.0f : 1.0f) * (dy == 0 ? 2.0f : 1.0f) / 16.0f;
            std::array<float, 3> value{};
            Trilinear(mips, lod, tap.at[0] + a * tap.perColumn[0] + b * tap.perRow[0],
                      tap.at[1] + a * tap.perColumn[1] + b * tap.perRow[1], value.data());
            for (uint32_t c = 0; c < mips.channels; ++c) sum[c] += weight * value[c];
        }
    }
    const float fade = std::clamp(std::min(column, row) - 1.0f, 0.0f, 1.0f);
    if (fade < 1.0f) {
        std::array<float, 3> plain{};
        Bilinear(mips.levels.front(), mips.channels, tap.at[0], tap.at[1], plain.data());
        for (uint32_t c = 0; c < mips.channels; ++c) sum[c] = plain[c] + (sum[c] - plain[c]) * fade;
    }
    for (uint32_t c = 0; c < mips.channels; ++c) out[c] = sum[c];
}

/// The UV transformation of projection_uv.h on `tap`, whose coordinates are (u, v) with v upwards;
/// the result is (u', row) with the row downwards.
Tap Transformed(const UvProjection& p, const Tap& tap) {
    const auto linear = [&](float u, float v) {
        const double a = u * p.scale[0];
        const double b = v * p.scale[1];
        return std::array<float, 2>{static_cast<float>(p.cosR * a + p.sinR * b),
                                    static_cast<float>(p.sinR * a - p.cosR * b)};
    };
    Tap out;
    out.at = linear(tap.at[0] - 0.5f - static_cast<float>(p.offset[0]), tap.at[1] - 0.5f - static_cast<float>(p.offset[1]));
    out.at[0] += 0.5f;
    out.at[1] += 0.5f;
    out.perColumn = linear(tap.perColumn[0], tap.perColumn[1]);
    out.perRow = linear(tap.perRow[0], tap.perRow[1]);
    return out;
}

/// `mips` through the triplanar projection at a surface point.
void Triplanar(const Mips& mips, const UvProjection& projection, float band, const SurfacePoint& point, float* out) {
    std::array<float, 3> weight{};
    float largest = 0.0f;
    for (size_t a = 0; a < 3; ++a) {
        weight[a] = point.normal[a] * point.normal[a];
        largest = std::max(largest, weight[a]);
    }
    float total = 0.0f;
    for (float& w : weight) {
        w = std::max(w - largest + band, 0.0f);
        total += w;
    }
    for (uint32_t c = 0; c < mips.channels; ++c) out[c] = 0.0f;
    for (size_t axis = 0; axis < 3; ++axis) {
        if (weight[axis] <= 0.0f) continue;
        const float facing = point.normal[axis] < 0.0f ? -1.0f : 1.0f;
        const auto plane = [&](const std::array<float, 3>& q) -> std::array<float, 2> {
            switch (axis) {
                case 0: return {-facing * q[2], q[1]};
                case 1: return {q[0], -facing * q[2]};
                default: return {facing * q[0], q[1]};
            }
        };
        Tap tap;
        tap.at = plane(point.position);
        tap.at[0] += 0.5f;
        tap.at[1] += 0.5f;
        tap.perColumn = plane(point.perColumn);
        tap.perRow = plane(point.perRow);
        std::array<float, 3> value{};
        Filter(mips, projection.filter, Transformed(projection, tap), value.data());
        for (uint32_t c = 0; c < mips.channels; ++c) out[c] += value[c] * weight[axis] / total;
    }
}

/// `image` as the float32 values the tile samples: decoded, with the Normal channel's green
/// inverted, and averaged to grey when the tile is grey.
std::shared_ptr<const Mips> MipsOf(const DecodedImage& image, const RasterSource& source, uint32_t tileChannels) {
    auto mips = std::make_shared<Mips>();
    const bool colour = image.channels >= 3;
    mips->channels = colour && tileChannels == 3 ? 3 : 1;
    Mips::Level base;
    base.width = image.width;
    base.height = image.height;
    base.values.resize(size_t{image.width} * image.height * mips->channels);
    ForEachRange(size_t{image.width} * image.height, [&](size_t first, size_t last) {
        for (size_t t = first; t < last; ++t) {
            std::array<float, 3> v{};
            for (uint32_t c = 0; c < (colour ? 3u : 1u); ++c) {
                v[c] = ValueOf(image, image.values[t * image.channels + c]);
                if (source.srgbDecode) v[c] = DecodeSrgb(v[c]);
            }
            if (colour && source.invertGreen) v[1] = 1.0f - v[1];
            if (colour && mips->channels == 1) v[0] = (v[0] + v[1] + v[2]) / 3.0f;
            for (uint32_t c = 0; c < mips->channels; ++c) base.values[t * mips->channels + c] = v[c];
        }
    });
    mips->levels.push_back(std::move(base));
    BuildLevels(*mips);
    return mips;
}

std::shared_ptr<const Mips> PatternMips(std::string_view id, ProductionCache& cache) {
    std::shared_ptr<const Mips>& made = cache.mips[kPatternKey + std::string(id)];
    if (!made) {
        const std::shared_ptr<const ProductionPattern> pattern = ProductionPatternOf(id);
        auto mips = std::make_shared<Mips>();
        mips->levels.push_back({pattern->size, pattern->size, pattern->values});
        BuildLevels(*mips);
        made = std::move(mips);
    }
    return made;
}

/// `values` (width x height) blurred by a Gaussian of `sigma` texels, reading only covered texels.
std::vector<float> Blurred(const std::vector<float>& values, const std::vector<float>& cover, uint32_t width,
                           uint32_t height, float sigma) {
    const int radius = std::max(1, static_cast<int>(std::ceil(sigma * 3.0f)));
    std::vector<float> kernel(static_cast<size_t>(radius) + 1);
    for (int k = 0; k <= radius; ++k) kernel[static_cast<size_t>(k)] = std::exp(-0.5f * static_cast<float>(k * k) / (sigma * sigma));
    std::vector<float> rows(values.size());
    std::vector<float> rowCover(values.size());
    ForEachRange(height, [&](size_t first, size_t last) {
        for (size_t y = first; y < last; ++y) {
            const float* v = &values[y * width];
            const float* c = &cover[y * width];
            for (int x = 0; x < static_cast<int>(width); ++x) {
                float sum = 0.0f;
                float weight = 0.0f;
                for (int k = std::max(-radius, -x); k <= std::min(radius, static_cast<int>(width) - 1 - x); ++k) {
                    const float w = kernel[static_cast<size_t>(std::abs(k))] * c[x + k];
                    sum += w * v[x + k];
                    weight += w;
                }
                rows[y * width + static_cast<size_t>(x)] = sum;
                rowCover[y * width + static_cast<size_t>(x)] = weight;
            }
        }
    });
    std::vector<float> out(values.size());
    ForEachRange(height, [&](size_t first, size_t last) {
        std::vector<float> sum(width);
        std::vector<float> weight(width);
        for (size_t row = first; row < last; ++row) {
            const int y = static_cast<int>(row);
            std::fill(sum.begin(), sum.end(), 0.0f);
            std::fill(weight.begin(), weight.end(), 0.0f);
            for (int k = std::max(-radius, -y); k <= std::min(radius, static_cast<int>(height) - 1 - y); ++k) {
                const float w = kernel[static_cast<size_t>(std::abs(k))];
                const size_t line = static_cast<size_t>(y + k) * width;
                for (uint32_t x = 0; x < width; ++x) {
                    sum[x] += w * rows[line + x];
                    weight[x] += w * rowCover[line + x];
                }
            }
            for (uint32_t x = 0; x < width; ++x) out[row * width + x] = weight[x] > 0.0f ? sum[x] / weight[x] : 0.0f;
        }
    });
    return out;
}

/// The mesh map `sha256` as a grey raster of the set, `flat` everywhere when there is none.
render::Result<std::vector<float>> MapRaster(const std::string& sha256, float flat, uint32_t width, uint32_t height,
                                             const IResourceProvider* resources, core::Id node) {
    std::vector<float> out(size_t{width} * height, flat);
    if (sha256.empty()) return out;
    const std::shared_ptr<const DecodedImage> image = resources == nullptr ? nullptr : resources->Fetch(sha256);
    if (!image) return EvalFail(EvalErrorKind::MissingResource, "mesh map " + sha256 + " is not available", node);
    RasterSource plain;
    const std::shared_ptr<const Mips> mips = MipsOf(*image, plain, 1);
    ForEachRange(height, [&](size_t first, size_t last) {
        for (size_t y = first; y < last; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                Tap tap;
                tap.at = {(static_cast<float>(x) + 0.5f) / static_cast<float>(width),
                          (static_cast<float>(y) + 0.5f) / static_cast<float>(height)};
                tap.perColumn = {1.0f / static_cast<float>(width), 0.0f};
                tap.perRow = {0.0f, 1.0f / static_cast<float>(height)};
                Filter(*mips, core::FilteringMode::BilinearHQ, tap, &out[y * width + x]);
            }
        }
    });
    return out;
}

render::Result<std::shared_ptr<const MaskInputs>> MaskInputsOf(const RasterSource& source, const SurfaceRaster& surface,
                                                               const IResourceProvider* resources, ProductionCache& cache,
                                                               core::Id node) {
    std::shared_ptr<const MaskInputs>& made =
        cache.maskInputs[source.material + "/" + source.ambientOcclusion + "/" + source.curvature];
    if (made) return made;
    const uint32_t width = surface.Width();
    const uint32_t height = surface.Height();
    render::Result<std::vector<float>> occlusion = MapRaster(source.ambientOcclusion, 1.0f, width, height, resources, node);
    if (!occlusion) return render::Unexpected(occlusion.error());
    render::Result<std::vector<float>> curvature = MapRaster(source.curvature, 0.5f, width, height, resources, node);
    if (!curvature) return render::Unexpected(curvature.error());
    std::vector<float> cover(size_t{width} * height);
    ForEachRange(height, [&](size_t first, size_t last) {
        for (size_t y = first; y < last; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                const size_t t = y * width + x;
                cover[t] = surface.Covered(x, static_cast<uint32_t>(y)) ? 1.0f : 0.0f;
                (*occlusion)[t] = 1.0f - (*occlusion)[t];
                (*curvature)[t] -= 0.5f;
            }
        }
    });
    const float unit = static_cast<float>(width) / kMaskReferenceWidth;
    auto inputs = std::make_shared<MaskInputs>();
    inputs->occlusion = Blurred(*occlusion, cover, width, height, 2.0f * unit);
    inputs->fine = Blurred(*curvature, cover, width, height, 2.0f * unit);
    inputs->broad = Blurred(*curvature, cover, width, height, 8.0f * unit);
    inputs->speckleOcclusion = std::move(*occlusion);
    inputs->speckleCurvature = std::move(*curvature);
    made = std::move(inputs);
    return made;
}

/// The sheet of the own Ambient Occlusion generator over the set. A map of the set's size is read
/// texel for texel, so that its codes stay codes; any other is resampled.
render::Result<std::shared_ptr<const std::vector<float>>> OcclusionSheet(const RasterSource& source, uint32_t width,
                                                                         uint32_t height, const IResourceProvider* resources,
                                                                         ProductionCache& cache, core::Id node) {
    if (source.ambientOcclusion.empty()) {
        return EvalFail(EvalErrorKind::MissingResource,
                        "the Ambient Occlusion generator reads the AO mesh map, which its texture set does not have: "
                        "bake it or bind one",
                        node);
    }
    HashWriter key;
    key.Str(source.ambientOcclusion).U32(width).U32(height);
    for (const double value : source.parameters) key.F64(value);
    std::shared_ptr<const std::vector<float>>& made = cache.occlusion[Hex(key.Finish())];
    if (made) return made;
    const std::shared_ptr<const DecodedImage> image =
        resources == nullptr ? nullptr : resources->Fetch(source.ambientOcclusion);
    std::vector<float> values;
    if (image && image->width == width && image->height == height) {
        values.resize(size_t{width} * height);
        ForEachRange(values.size(), [&](size_t first, size_t last) {
            for (size_t t = first; t < last; ++t) {
                const uint32_t* texel = &image->values[t * image->channels];
                const float v = ValueOf(*image, texel[0]);
                const bool grey = image->channels < 3 || (texel[0] == texel[1] && texel[0] == texel[2]);
                values[t] = grey ? v : (v + ValueOf(*image, texel[1]) + ValueOf(*image, texel[2])) / 3.0f;
            }
        });
    } else {
        render::Result<std::vector<float>> read = MapRaster(source.ambientOcclusion, 1.0f, width, height, resources, node);
        if (!read) return render::Unexpected(read.error());
        values = std::move(*read);
    }
    made = std::make_shared<const std::vector<float>>(OwnOcclusion(std::move(values), width, height, source.parameters));
    return made;
}

float Smooth(float lo, float hi, float x) {
    const float t = std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float MaskValue(const Recipe& recipe, const MaskInputs& inputs, const Mips& pattern, const Mips& texelGrain,
                const SurfaceRaster& surface, float unit, uint32_t x, uint32_t y) {
    const SurfacePoint point = surface.At(x, y);
    UvProjection projection;
    projection.scale = {recipe.tiles, recipe.tiles};
    float grain = 0.0f;
    Triplanar(pattern, projection, 1.0f - static_cast<float>(kTriplanarHardness), point, &grain);
    if (recipe.runs) {
        const float upright = 1.0f - point.normal[1] * point.normal[1];
        return recipe.high * Smooth(0.86f, 1.0f, grain) * Smooth(0.15f, 0.75f, upright);
    }
    const uint32_t t = surface.NearestCovered(x, y);
    // One pattern texel a set texel, whatever the resolution.
    projection.scale = {unit, unit};
    float dissolve = 0.0f;
    Triplanar(texelGrain, projection, 1.0f - static_cast<float>(kTriplanarHardness), point, &dissolve);
    const float shape = recipe.occlusion * inputs.occlusion[t] + recipe.fine * inputs.fine[t] +
                        recipe.broad * inputs.broad[t] + recipe.offset +
                        recipe.speckleOcclusion * inputs.speckleOcclusion[t] +
                        recipe.speckleCurvature * inputs.speckleCurvature[t];
    const float select = std::min(shape, recipe.cap) + recipe.breakup * (grain - 0.5f) +
                         recipe.grain * (dissolve - 0.5f) -
                         recipe.bite * (1.0f - Smooth(recipe.rim, recipe.rim + 0.10f, grain));
    return recipe.low + (recipe.high - recipe.low) / (1.0f + std::exp(-select));
}

/// The selection at one code of the ID map.
float Selected(const RasterSource& source, const std::array<float, 3>& code) {
    float best = std::numeric_limits<float>::infinity();
    for (const std::array<float, 3>& colour : source.colours) {
        float distance = 0.0f;
        for (size_t c = 0; c < 3; ++c) distance = std::max(distance, std::fabs(code[c] - colour[c]));
        best = std::min(best, distance);
    }
    const float soft = (1.0f - source.selectionHardness) * source.tolerance;
    if (best <= source.tolerance) return 1.0f;
    return soft > 0.0f ? std::max(0.0f, 1.0f - (best - source.tolerance) / soft) : 0.0f;
}

/// Whether (u, row) lies in the image on the axes `wrap` does not repeat.
bool Inside(core::UVWrapMode wrap, const std::array<float, 2>& at) {
    const bool acrossU = wrap == core::UVWrapMode::Repeat || wrap == core::UVWrapMode::RepeatHorizontally;
    const bool acrossV = wrap == core::UVWrapMode::Repeat || wrap == core::UVWrapMode::RepeatVertically;
    return (acrossU || (at[0] >= 0.0f && at[0] < 1.0f)) && (acrossV || (at[1] >= 0.0f && at[1] < 1.0f));
}

}  // namespace

void RasterSource::Hash(HashWriter& writer) const {
    writer.Str("production").U32(kProductionSourcesVersion).U32(kProductionPatternVersion);
    writer.U32(static_cast<uint32_t>(kind)).Str(image).Bool(triplanar).F64(hardness);
    writer.U32(static_cast<uint32_t>(projection.filter)).U32(static_cast<uint32_t>(projection.wrap));
    for (const double value : {projection.cosR, projection.sinR, projection.scale[0], projection.scale[1],
                               projection.offset[0], projection.offset[1]}) {
        writer.F64(value);
    }
    writer.Bool(srgbDecode).Bool(signedRange).Bool(invertGreen).Str(material);
    writer.U32(static_cast<uint32_t>(colours.size()));
    for (const std::array<float, 3>& colour : colours) writer.F32(colour[0]).F32(colour[1]).F32(colour[2]);
    writer.F32(tolerance).F32(selectionHardness).F32(output);
    writer.Bool(background.has_value()).F32(background.value_or(0.0f));
    writer.Str(ambientOcclusion).Str(curvature);
    if (kind == Kind::Occlusion) {
        writer.U32(kOwnEffectsVersion);
        for (const double value : parameters) writer.F64(value);
    }
}

std::vector<std::string> RasterSource::Resources() const {
    std::vector<std::string> out;
    if (kind == Kind::Bitmap || kind == Kind::ColourSelection) out.push_back(image);
    for (const std::string& map : {ambientOcclusion, curvature}) {
        if (!map.empty()) out.push_back(map);
    }
    return out;
}

std::string RasterSource::Describe() const {
    switch (kind) {
        case Kind::Bitmap:
            return std::string(triplanar ? "a Triplanar projection" : "a UV projection outside the recorded sampling") +
                   " of a bitmap";
        case Kind::Pattern: return "UzPainter's own grunge '" + image + "'" + (triplanar ? ", Triplanar projection" : "");
        case Kind::ColourSelection: return "a colour selection of the ID mesh map";
        case Kind::Mask: {
            const Recipe* recipe = RecipeOf(image);
            if (recipe == nullptr) return "UzPainter's own mask '" + image + "'";
            const ProductionMask& mask = recipe->mask;
            std::string what = "UzPainter's own mask '" + std::string(mask.id) + "', version " + std::string(mask.version);
            if (mask.superseded) what += " (version " + std::string(ProductionMaskFor(mask.replaces)->version) + " has replaced it)";
            return what;
        }
        case Kind::Occlusion: return "UzPainter's own generator '" + image + "'";
    }
    return {};
}

std::string ProductionMask::Asset() const {
    return "uzasset://" + std::string(kProductionMaskFamily) + "/" + std::string(id) + "@" + std::string(version);
}

const ProductionMask* ProductionMaskFor(std::string_view referenceName) {
    for (const ProductionMask& mask : ProductionMasks()) {
        if (mask.replaces == referenceName && !mask.superseded) return &mask;
    }
    return nullptr;
}

const ProductionMask* NewerProductionMask(std::string_view asset) {
    for (const ProductionMask& mask : ProductionMasks()) {
        if (mask.superseded && mask.Asset() == asset) return ProductionMaskFor(mask.replaces);
    }
    return nullptr;
}

const std::vector<ProductionMask>& ProductionMasks() {
    static const std::vector<ProductionMask> masks = [] {
        std::vector<ProductionMask> out;
        for (const Recipe& recipe : kRecipes) out.push_back(recipe.mask);
        return out;
    }();
    return masks;
}

const std::vector<std::pair<std::string_view, std::string_view>>& ProductionGrunges() {
    static const std::vector<std::pair<std::string_view, std::string_view>> grunges{
        {"grunge_dirt_large", "smear-dirt"}, {"grunge_dust_small", "fine-dust"}, {"grunge_humidity", "fibre-damp"},
        {"grunge_leaks", "run-leaks"},       {"veins", "cell-veins"},            {"veiny", "branch-veins"},
        {"noise_clouds_1", "drift-mottle"},  {"noise_clouds_2", "curdle-mottle"}, {"noise_clouds_3", "ridge-mottle"},
        {"cracks_leather", "crackle-net"}};
    return grunges;
}

std::string_view ProductionGrungeFor(std::string_view referenceName) {
    for (const auto& [name, id] : ProductionGrunges()) {
        if (name == referenceName) return id;
    }
    return {};
}

std::optional<std::string> ProductionAssetId(std::string_view asset, std::string_view family) {
    if (family == kProductionMaskFamily) {
        for (const ProductionMask& mask : ProductionMasks()) {
            if (mask.Asset() == asset) return KeyOf(mask);
        }
        return std::nullopt;
    }
    constexpr std::string_view kScheme = "uzasset://";
    constexpr std::string_view kVersion = "@1";
    if (!asset.starts_with(kScheme) || !asset.ends_with(kVersion)) return std::nullopt;
    asset.remove_prefix(kScheme.size());
    asset.remove_suffix(kVersion.size());
    if (!asset.starts_with(family) || asset.size() <= family.size() || asset[family.size()] != '/') return std::nullopt;
    const std::string_view id = asset.substr(family.size() + 1);
    return family == kProductionGrungeFamily && IsProductionPattern(id) ? std::optional(std::string(id)) : std::nullopt;
}

render::Result<void> SetTriplanar(RasterSource& source, const core::Projection& projection, const std::string& material,
                                  core::Id node) {
    const auto refuse = [&](const std::string& what) {
        return EvalFail(EvalErrorKind::UnsupportedSource,
                        what + " of a Triplanar projection is not measured (phase3.4_smart-projections)", node);
    };
    core::Projection planes = projection;
    planes.mode = core::ProjectionMode::UV;
    planes.uv.uv_wrapping_mode = core::UVWrapMode::Repeat;
    render::Result<UvProjection> uv = UvProjectionOf(planes, node);
    if (!uv) return render::Unexpected(uv.error());
    source.triplanar = true;
    source.projection = *uv;
    source.material = material;
    for (const auto& [name, value] : projection.params) {
        if (value.IsNull()) continue;
        if (name == "hardness") {
            const std::optional<double> hardness = NumberOf(value);
            if (!hardness || !(*hardness >= 0.0 && *hardness <= 1.0)) {
                return EvalFail(EvalErrorKind::InvalidArgument, "the hardness of a Triplanar projection is in [0, 1]", node);
            }
            source.hardness = *hardness;
        } else if (name == "projection_3d") {
            const auto* box = std::get_if<core::json::Object>(&value.data);
            if (box == nullptr) return refuse("a malformed projection_3d");
            for (const auto& [part, triple] : *box) {
                if (triple.IsNull()) continue;
                const auto* components = std::get_if<core::json::Array>(&triple.data);
                const double neutral = part == "scale" ? 1.0 : 0.0;
                if (components == nullptr || std::any_of(components->begin(), components->end(), [&](const core::json::Value& v) {
                        return NumberOf(v) != neutral;
                    })) {
                    return refuse("the box " + part);
                }
            }
        } else {
            return refuse("the " + name);
        }
    }
    return {};
}

render::Result<ColourSelection> ColourSelection::Read(const std::optional<core::json::Object>& params, core::Id node) {
    ColourSelection out;
    if (!params) return out;
    const auto bad = [&](std::string_view what) {
        return EvalFail(EvalErrorKind::InvalidArgument, "colour selection: " + std::string(what), node);
    };
    for (const auto& [name, value] : *params) {
        if (name == "colors") {
            const auto* colors = std::get_if<core::json::Array>(&value.data);
            if (colors == nullptr) return bad("colors is a list of RGB triples");
            for (const core::json::Value& entry : *colors) {
                const auto* triple = std::get_if<core::json::Array>(&entry.data);
                if (triple == nullptr || triple->size() != 3) return bad("colors is a list of RGB triples");
                std::array<double, 3> colour{};
                for (size_t c = 0; c < 3; ++c) {
                    const std::optional<double> component = NumberOf((*triple)[c]);
                    if (!component) return bad("colors is a list of RGB triples");
                    colour[c] = *component;
                }
                out.colors.push_back(colour);
            }
        } else if (name == "tolerance" || name == "hardness" || name == "output_value") {
            const std::optional<double> number = NumberOf(value);
            if (!number || !(*number >= 0.0 && *number <= 1.0)) return bad(name + " is a number in [0, 1]");
            (name == "tolerance" ? out.tolerance : name == "hardness" ? out.hardness : out.output_value) = *number;
        } else if (name == "background_color") {
            const auto* text = std::get_if<std::string>(&value.data);
            if (text == nullptr || (*text != "Transparent" && *text != "Black" && *text != "White" && *text != "Gray")) {
                return bad("background_color is Transparent, Black, White or Gray");
            }
            out.background_color = *text;
        } else if (name == "id_mask") {
            if (value.IsNull()) continue;
            const auto* text = std::get_if<std::string>(&value.data);
            if (text == nullptr || text->empty()) return bad("id_mask is a content hash or null");
            out.id_mask = *text;
        } else {
            return bad("unknown parameter " + name);
        }
    }
    return out;
}

core::json::Object ColourSelection::Write() const {
    core::json::Array list;
    for (const std::array<double, 3>& colour : colors) {
        list.push_back(core::json::Array{colour[0], colour[1], colour[2]});
    }
    return {{"background_color", background_color},
            {"colors", std::move(list)},
            {"hardness", hardness},
            {"id_mask", id_mask ? core::json::Value(*id_mask) : core::json::Value(nullptr)},
            {"output_value", output_value},
            {"tolerance", tolerance}};
}

render::Result<RasterSource> ColourSelectionSource(const ColourSelection& selection, const core::TextureSet& set,
                                                   core::Id node) {
    RasterSource source;
    source.kind = RasterSource::Kind::ColourSelection;
    if (selection.id_mask) {
        source.image = *selection.id_mask;
    } else {
        const auto map = set.mesh_maps.find(core::MeshMapUsage::ID);
        if (map == set.mesh_maps.end() || map->second.resource.empty()) {
            return EvalFail(EvalErrorKind::MissingResource,
                            "a colour selection reads the ID mesh map, which texture set '" + set.name +
                                "' does not have: bake it or bind one",
                            node);
        }
        source.image = map->second.resource;
    }
    for (const std::array<double, 3>& colour : selection.colors) {
        std::array<float, 3> code{};
        for (size_t c = 0; c < 3; ++c) code[c] = DecodeSrgb(std::clamp(static_cast<float>(colour[c]), 0.0f, 1.0f));
        source.colours.push_back(code);
    }
    source.tolerance = static_cast<float>(selection.tolerance);
    source.selectionHardness = static_cast<float>(selection.hardness);
    source.output = static_cast<float>(selection.output_value);
    if (selection.background_color != "Transparent") {
        source.background = selection.background_color == "White" ? 1.0f : selection.background_color == "Gray" ? 0.5f : 0.0f;
    }
    return source;
}

RasterSource MaskSource(std::string id, const core::TextureSet& set) {
    RasterSource source;
    source.kind = RasterSource::Kind::Mask;
    source.image = std::move(id);
    source.material = set.material_id;
    const auto map = [&](core::MeshMapUsage usage) {
        const auto it = set.mesh_maps.find(usage);
        return it == set.mesh_maps.end() ? std::string() : it->second.resource;
    };
    source.ambientOcclusion = map(core::MeshMapUsage::AO);
    source.curvature = map(core::MeshMapUsage::Curvature);
    return source;
}

RasterSource OcclusionSource(std::vector<double> parameters, const core::TextureSet& set) {
    RasterSource source;
    source.kind = RasterSource::Kind::Occlusion;
    source.image = "ambient-occlusion";
    const auto map = set.mesh_maps.find(core::MeshMapUsage::AO);
    if (map != set.mesh_maps.end()) source.ambientOcclusion = map->second.resource;
    source.parameters = std::move(parameters);
    return source;
}

std::shared_ptr<const DecodedImage> AtSetSize(std::shared_ptr<const DecodedImage> image, core::MeshMapUsage usage,
                                              uint32_t width, uint32_t height) {
    if (!image || (image->width == width && image->height == height)) return image;
    const uint32_t channels = image->channels >= 3 ? 3 : 1;
    if (usage == core::MeshMapUsage::Normal && channels == 3) {
        auto written = std::make_shared<DecodedImage>(*image);
        const uint32_t one = image->encoding == render::TexelEncoding::Unorm8 ? 0xFFu : 0xFFFFu;
        for (size_t t = 0; t < written->values.size(); t += image->channels) {
            uint32_t* const code = &written->values[t];
            if (code[0] == 0 && code[1] == 0 && code[2] == 0) {
                code[0] = code[1] = (one + 1) / 2;
                code[2] = one;
            }
        }
        image = std::move(written);
    }
    const auto filter =
        usage == core::MeshMapUsage::ID ? core::FilteringMode::Nearest : core::FilteringMode::BilinearHQ;
    const std::shared_ptr<const Mips> mips = MipsOf(*image, RasterSource{}, channels);
    auto out = std::make_shared<DecodedImage>();
    out->width = width;
    out->height = height;
    out->channels = channels;
    out->encoding = render::TexelEncoding::Unorm16;
    out->values.resize(size_t{width} * height * channels);
    ForEachRange(height, [&](size_t first, size_t last) {
        for (size_t y = first; y < last; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                Tap tap;
                tap.at = {(static_cast<float>(x) + 0.5f) / static_cast<float>(width),
                          (static_cast<float>(y) + 0.5f) / static_cast<float>(height)};
                tap.perColumn = {1.0f / static_cast<float>(width), 0.0f};
                tap.perRow = {0.0f, 1.0f / static_cast<float>(height)};
                std::array<float, 3> value{};
                Filter(*mips, filter, tap, value.data());
                for (uint32_t c = 0; c < channels; ++c) {
                    out->values[(y * width + x) * channels + c] = arith::WriteUnorm(arith::Clamp01(value[c]), 16);
                }
            }
        }
    });
    return out;
}

void ProductionCache::KeepShared() {
    std::erase_if(mips, [](const auto& each) { return !each.first.starts_with(kPatternKey); });
    blurred.clear();
}

render::Result<DecodedImage> ProductionTile(
    const RasterSource& source, const TileFormat& format, uint32_t setWidth, uint32_t setHeight, uint32_t x0,
    uint32_t y0, uint32_t width, uint32_t height, std::shared_ptr<const TileArea> area,
    const IResourceProvider* resources, const IGeometryMaskProvider* geometry, ProductionCache& cache, core::Id node) {
    std::shared_ptr<const SurfaceRaster> surface;
    if (source.triplanar || source.kind == RasterSource::Kind::Mask) {
        surface = geometry == nullptr ? nullptr : geometry->Surface(source.material, setWidth, setHeight);
        if (!surface || surface->Empty()) {
            return EvalFail(EvalErrorKind::MissingResource,
                            "the project's mesh has no surface for the material '" + source.material + "'", node);
        }
    }
    std::shared_ptr<const DecodedImage> image;
    if (source.kind == RasterSource::Kind::Bitmap || source.kind == RasterSource::Kind::ColourSelection) {
        image = resources == nullptr ? nullptr : resources->Fetch(source.image);
        if (!image) return EvalFail(EvalErrorKind::MissingResource, "bitmap " + source.image + " is not available", node);
        if (image->width == 0 || image->height == 0 || (image->channels != 1 && image->channels < 3)) {
            return EvalFail(EvalErrorKind::UnsupportedSource, "a bitmap is a grey or a colour image", node);
        }
    }
    std::shared_ptr<const Mips> mips;
    std::shared_ptr<const Mips> texelGrain;
    const float unit = static_cast<float>(setWidth) / kMaskReferenceWidth;
    std::shared_ptr<const MaskInputs> inputs;
    std::shared_ptr<const std::vector<float>> sheet;
    const Recipe* recipe = nullptr;
    switch (source.kind) {
        case RasterSource::Kind::Bitmap: {
            const std::string key = source.image + (source.srgbDecode ? "/srgb" : "/linear") +
                                    (source.invertGreen ? "/normal" : "") + (format.channels == 1 ? "/grey" : "/colour");
            std::shared_ptr<const Mips>& made = cache.mips[key];
            if (!made) made = MipsOf(*image, source, format.channels);
            mips = made;
            break;
        }
        case RasterSource::Kind::Pattern: mips = PatternMips(source.image, cache); break;
        case RasterSource::Kind::Mask: {
            recipe = RecipeOf(source.image);
            if (recipe == nullptr) {
                return EvalFail(EvalErrorKind::UnsupportedSource, "no production mask '" + source.image + "'", node);
            }
            mips = PatternMips(recipe->pattern, cache);
            texelGrain = PatternMips("texel-grain", cache);
            render::Result<std::shared_ptr<const MaskInputs>> read = MaskInputsOf(source, *surface, resources, cache, node);
            if (!read) return render::Unexpected(read.error());
            inputs = *read;
            break;
        }
        case RasterSource::Kind::Occlusion: {
            render::Result<std::shared_ptr<const std::vector<float>>> read =
                OcclusionSheet(source, setWidth, setHeight, resources, cache, node);
            if (!read) return render::Unexpected(read.error());
            sheet = *read;
            break;
        }
        case RasterSource::Kind::ColourSelection: break;
    }

    DecodedImage tile;
    tile.width = width;
    tile.height = height;
    tile.channels = format.alpha ? 4 : format.channels;
    tile.encoding = format.encoding;
    tile.coverage = format.alpha;
    tile.area = std::move(area);
    tile.values = std::move(cache.spare);
    tile.values.resize(size_t{width} * height * tile.channels);
    const float band = std::max(1.0f - static_cast<float>(source.hardness), 1e-3f);
    // The image coordinates of a texel centre and their change per texel.
    Tap across;
    across.perColumn = {1.0f / static_cast<float>(setWidth), 0.0f};
    across.perRow = {0.0f, -1.0f / static_cast<float>(setHeight)};
    ForEachRange(height, [&](size_t first, size_t last) {
        for (size_t row = first; row < last; ++row) {
            const uint32_t y = y0 + static_cast<uint32_t>(row);
            ForEachRun(tile.area.get(), width, static_cast<uint32_t>(row), [&](uint32_t from, uint32_t to) {
                for (uint32_t column = from; column < to; ++column) {
                    const uint32_t x = x0 + column;
                    std::array<float, 3> value{};
                    float covered = 1.0f;
                    switch (source.kind) {
                        case RasterSource::Kind::Bitmap:
                        case RasterSource::Kind::Pattern: {
                            if (source.triplanar) {
                                Triplanar(*mips, source.projection, band, surface->At(x, y), value.data());
                            } else {
                                Tap tap = across;
                                tap.at = {(static_cast<float>(x) + 0.5f) / static_cast<float>(setWidth),
                                          1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(setHeight)};
                                tap = Transformed(source.projection, tap);
                                if (Inside(source.projection.wrap, tap.at)) {
                                    Filter(*mips, source.projection.filter, tap, value.data());
                                } else {
                                    covered = 0.0f;
                                }
                            }
                            if (mips->channels == 1) value = {value[0], value[0], value[0]};
                            if (source.signedRange && covered > 0.0f) {
                                for (float& v : value) v = 2.0f * v - 1.0f;
                            }
                            break;
                        }
                        case RasterSource::Kind::Occlusion: value.fill((*sheet)[size_t{y} * setWidth + x]); break;
                        case RasterSource::Kind::Mask: value.fill(MaskValue(*recipe, *inputs, *mips, *texelGrain, *surface, unit, x, y)); break;
                        case RasterSource::Kind::ColourSelection: {
                            const auto mapX = static_cast<uint32_t>((uint64_t{x} * 2 + 1) * image->width / (uint64_t{setWidth} * 2));
                            const auto mapY = static_cast<uint32_t>((uint64_t{y} * 2 + 1) * image->height / (uint64_t{setHeight} * 2));
                            std::array<float, 3> code{};
                            for (uint32_t c = 0; c < 3; ++c) code[c] = ValueOf(*image, image->At(mapX, mapY, image->channels == 1 ? 0 : c));
                            const float selected = Selected(source, code);
                            if (source.background) {
                                value.fill(*source.background + (source.output - *source.background) * selected);
                            } else {
                                value.fill(source.output);
                                covered = selected;
                            }
                            break;
                        }
                    }
                    uint32_t* out = &tile.values[(row * width + column) * tile.channels];
                    for (uint32_t c = 0; c < format.channels; ++c) out[c] = StoreValue(value[c], format, c);
                    if (format.alpha) {
                        for (uint32_t c = format.channels; c < 3; ++c) out[c] = 0;
                        out[3] = StoreValue(covered, format, 3);
                    }
                }
            });
        }
    });
    return tile;
}

}  // namespace uzp::evaluator
