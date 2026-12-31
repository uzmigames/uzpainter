#include "evaluator/evaluate.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <utility>

#include "evaluator/arith.h"
#include "evaluator/hwmath.h"
#include "evaluator/cpu_store.h"
#include "evaluator/error.h"
#include "evaluator/projection_uv.h"
#include "evaluator/sources.h"
#include "evaluator/tile_area.h"

namespace uzp::evaluator {

namespace {

/// The flat normal's 8-bit blue code: the lowest blue of an imported 8-bit normal map (decision 226).
constexpr uint32_t kFlatNormalBlue8 = 127u;

/// A bitmap as the Normal channel samples it: a 16-bit UNORM texture whose filtered result is
/// written as a 16-bit code before the channel stores it (`DecodedImage::unorm16Target`).
/// - A colour image is an imported normal map: every green code c becomes max - c (blend-modes.json
///   `blend-normal-channel-import`), and an 8-bit blue code below 127, the flat normal's code,
///   becomes 127 (a negative z clamped to 0 before the filter).
/// - A grey image feeds its code to the three components, green not inverted and blue not raised.
///   `CheckNormalTexture` then refuses it: neither its value nor whether its filtered result
///   passes through the 16-bit code is recorded (decision 249).
/// An 8-bit code c becomes 257 c, the same value c / 255 (P20-A, decision 226). 8- and 16-bit
/// colour images and 8-bit grey ones only (a 16-bit grey one is not recorded).
render::Result<std::shared_ptr<const DecodedImage>> NormalTexture(const DecodedImage& image, core::Id node) {
    const bool eight = image.encoding == render::TexelEncoding::Unorm8;
    if (image.channels == 1 && !eight) {
        return EvalFail(EvalErrorKind::UnsupportedSource,
                        "a grey bitmap on the Normal channel is recorded only as an 8-bit image "
                        "(phase1-fill-channel-defaults; phase1.15_compositor-colour-fits item 2.9, decision 226)",
                        node);
    }
    if ((image.channels != 1 && image.channels < 3) || (!eight && image.encoding != render::TexelEncoding::Unorm16)) {
        return EvalFail(EvalErrorKind::UnsupportedSource,
                        "a Normal-channel bitmap must be an 8- or 16-bit RGB image or an 8-bit grey one", node);
    }
    auto texture = std::make_shared<DecodedImage>(image);
    texture->encoding = render::TexelEncoding::Unorm16;
    texture->unorm16Target = true;
    const uint32_t max = eight ? 255u : 65535u;
    const uint32_t scale = eight ? 257u : 1u;
    for (size_t i = 0; i < texture->values.size(); ++i) {
        uint32_t code = texture->values[i];
        if (image.channels >= 3 && i % image.channels == 1) code = max - code;
        if (image.channels >= 3 && i % image.channels == 2 && eight && code < kFlatNormalBlue8) {
            code = kFlatNormalBlue8;
            texture->blueRaised = true;
        }
        texture->values[i] = code * scale;
    }
    return std::shared_ptr<const DecodedImage>(std::move(texture));
}

/// Whether `projection` is the identity transform: scale 1, rotation 0 and offset 0.
bool Identity(const UvProjection& projection) {
    return projection.scale[0] == 1.0 && projection.scale[1] == 1.0 && projection.cosR == 1.0 &&
           projection.sinR == 0.0 && projection.offset[0] == 0.0 && projection.offset[1] == 0.0;
}

/// Whether `projection` samples `image` 1:1 on a `width` x `height` set: the image is the set's size and the
/// projection is the identity.
bool OneToOne(const UvProjection& projection, uint32_t width, uint32_t height, const DecodedImage& image) {
    return image.width == width && image.height == height && Identity(projection);
}

/// Fails unless the bitmap `image`, sampled by `source`'s projection on the Normal channel of a `width` x `height` set
/// through its `NormalTexture` `texture`, is a use the recordings hold (decision 249):
/// - a colour image at 1:1 or under Nearest whose import raised no blue code: decision 226 changes none of these
///   samples, in any channel format or convention (normal-a, normal-b and normal-a-8bit at 1:1; normal-a under Nearest
///   at 2x and 4x, export-resize s0);
/// - an 8-bit colour image magnified as P20-A records it: on an RGB16F Normal channel in an OpenGL project
///   (`DagSource::p20aNormal`), by a bilinear filter, with Repeat, an upright projection at scale 1 and offset 0, and an
///   image 16 times smaller than the set on each axis (decision 226).
/// A grey image is not recorded: P20-A sees its grey only through NormalMapDetail, whose decode normalises it, so neither
/// its value nor whether its filter result passes through the 16-bit code is shown (its transitions are exact both
/// ways there), and a plain fill stores either value (at a weight of 184 / 256, 0.71875 or 0.71826171875). A 16-bit image resampled by a bilinear filter misses export-resize s3 under decision
/// 226's rule (2 048 of 262 144 texels at 512, 6 880 of 1 048 576 at 1024); bilinear minification, any other
/// magnification, transform, channel format or convention, and a raised blue code at 1:1 or under Nearest are not
/// recorded.
render::Result<void> CheckNormalTexture(const DagSource& source, uint32_t width, uint32_t height,
                                        const DecodedImage& image, const DecodedImage& texture, core::Id node) {
    const UvProjection& projection = source.projection;
    const bool nearest = projection.filter == core::FilteringMode::Nearest;
    std::string what;
    if (image.channels == 1) {
        what = "a grey bitmap is not recorded (P20-A's grey does not show whether its filter result is written as a "
               "16-bit code)";
    } else if (nearest || OneToOne(projection, width, height, image)) {
        if (!texture.blueRaised) return {};
        what = std::string("an 8-bit normal map with a blue code below 127 is recorded only magnified 16 times by a "
                           "bilinear filter, not ") +
               (nearest ? "under Nearest" : "at 1:1");
    } else if (Minifies(projection, width, height, image)) {
        what = "bilinear minification is not recorded";
    } else if (image.encoding != render::TexelEncoding::Unorm8) {
        what = "a 16-bit bitmap resampled by a bilinear filter misses export-resize s3";
    } else if (!source.p20aNormal) {
        what = "an 8-bit bitmap is recorded magnified only on an RGB16F Normal channel in an OpenGL project";
    } else if (projection.wrap != core::UVWrapMode::Repeat || !Identity(projection) || width != 16 * image.width ||
               height != 16 * image.height) {
        what = "an 8-bit bitmap is recorded magnified only 16 times, with Repeat, by a projection at scale 1, "
               "rotation 0 and offset 0";
    } else {
        return {};
    }
    return EvalFail(EvalErrorKind::UnsupportedSource,
                    "on the Normal channel, " + what +
                        " (phase1.15_compositor-colour-fits item 2.9, decision 226; decision 249)",
                    node);
}

/// An sRGB bitmap as the texture the reference program samples (sources.h): a float32 image of its
/// linear values, the bitmap's size and channel count. A 16-bit code is the GPU's float32 decode of
/// x = float32(c / 65535): x float32(1 / 12.92) up to 0.04045, above it
/// pow(fma(x, r, float32(0.055) r), 2.4) with r = float32(1 / 1.055) (the shader's contracted
/// (x + 0.055) r) and the GPU's pow (hw::Pow). An 8-bit code c is the recording GPU's sRGB8
/// decode `Srgb8Operand(c)`, or with `l8Material` (an L8 BaseColor, Specular or Emissive,
/// decision 208) the same float32 decode of x = float32(c / 255) rounded toward zero to a binary16.
render::Result<std::shared_ptr<const DecodedImage>> SrgbDecoded(const DecodedImage& image, bool l8Material,
                                                                core::Id node) {
    const bool sixteen = image.encoding == render::TexelEncoding::Unorm16;
    if (!sixteen && image.encoding != render::TexelEncoding::Unorm8) {
        return EvalFail(EvalErrorKind::UnsupportedSource, "an sRGB bitmap is an 8- or 16-bit image", node);
    }
    auto decoded = std::make_shared<DecodedImage>(image);
    decoded->encoding = render::TexelEncoding::Float32;
    decoded->srgb8 = !sixteen && !l8Material;
    const float invLow = static_cast<float>(1.0 / 12.92);
    const float invHigh = static_cast<float>(1.0 / 1.055);
    auto shaderDecode = [&](float x) {
        const float base = std::fma(x, invHigh, 0.055f * invHigh);
        const float high = hw::Pow(base, 2.4f);
        return x <= 0.04045f ? x * invLow : high;
    };
    for (uint32_t& value : decoded->values) {
        float linear = 0.0f;
        if (sixteen) {
            linear = shaderDecode(arith::UnormOperand(value, 16));
        } else if (l8Material) {
            linear = arith::HalfToFloat(arith::HalfTowardZero(shaderDecode(arith::UnormOperand(value, 8))));
        } else {
            linear = arith::Srgb8Operand(value);
        }
        value = std::bit_cast<uint32_t>(linear);
    }
    return std::shared_ptr<const DecodedImage>(std::move(decoded));
}

/// A colour bitmap read by a one-channel tile (a mono channel or a mask source) as the texture
/// the reference program samples (sources.h, decision 218): an R16F image of the mean of each
/// texel's three float32(c / 255) values, ((r + g) + b) / 3, taken as the signed 2 m - 1 on the
/// Height channel, rounded toward zero to a binary16. Its bilinear filter returns a binary16
/// (projection_uv.cpp).
std::shared_ptr<const DecodedImage> GreyTexture(const DecodedImage& image, bool signedRange) {
    auto grey = std::make_shared<DecodedImage>();
    grey->width = image.width;
    grey->height = image.height;
    grey->channels = 1;
    grey->encoding = render::TexelEncoding::Float16;
    grey->values.resize(size_t{image.width} * image.height);
    for (size_t t = 0; t < grey->values.size(); ++t) {
        const float r = arith::UnormOperand(image.values[t * 3], 8);
        const float g = arith::UnormOperand(image.values[t * 3 + 1], 8);
        const float b = arith::UnormOperand(image.values[t * 3 + 2], 8);
        float mean = ((r + g) + b) / 3.0f;
        if (signedRange) mean = RangeValue(mean, true);
        grey->values[t] = std::bit_cast<uint32_t>(arith::HalfToFloat(arith::HalfTowardZero(mean)));
    }
    return grey;
}

/// Fails unless the colour `image` sampled by `projection` into a one-channel tile is what P20-A
/// records (decision 218): an 8-bit image, magnified or at 1:1 by a bilinear filter, where `source`
/// takes the grey texture (`DagSource::greyTexture`).
render::Result<void> CheckGreyTexture(const DagSource& source, uint32_t width, uint32_t height,
                                      const DecodedImage& image, core::Id node) {
    if (source.greyTexture && image.encoding == render::TexelEncoding::Unorm8 &&
        source.projection.filter != core::FilteringMode::Nearest &&
        !Minifies(source.projection, width, height, image)) {
        return {};
    }
    return EvalFail(EvalErrorKind::UnsupportedSource,
                    "a colour bitmap on a one-channel channel or as a mask source is recorded only as an 8-bit image "
                    "magnified by a bilinear filter on an L8 or L16F channel or in a mask (phase1-fill-channel-defaults; "
                    "phase1.15_compositor-colour-fits item 2.9, decision 218)",
                    node);
}

/// Fails unless `image` sampled by `projection` on a `width` x `height` set is what decision 208
/// records for an sRGB bitmap on an L8 BaseColor, Specular or Emissive: a grey image at 1:1 (the
/// image is the set's size and the projection is the identity).
render::Result<void> CheckSrgbL8MaterialBitmap(const UvProjection& projection, uint32_t width, uint32_t height,
                                               const DecodedImage& image, core::Id node) {
    const bool oneToOne = OneToOne(projection, width, height, image);
    if (image.channels == 1 && oneToOne) return {};
    return EvalFail(EvalErrorKind::UnsupportedSource,
                    "on an L8 BaseColor, Specular or Emissive, only a grey sRGB bitmap sampled 1:1 is recorded "
                    "(export-l8-material; phase1.15_compositor-colour-fits, decision 208)",
                    node);
}

/// An 8-bit Raw bitmap under OCIO with the reference program's shipped config as the texture the
/// reference program samples (sources.h, decision 190): each code c is float32(c / 255) rounded
/// toward zero to a binary16. Exact on all 256 codes of `export-ocio-encode` s4 (the authored 8-bit
/// ramp at 1:1 on BaseColor), r1 and r2; c / 255 itself stores one sRGB8 code higher for c = 176,
/// 245, 247 and 254, and the binary16 rounded to nearest one code higher for c = 120, 123 and 126.
std::shared_ptr<const DecodedImage> OcioRawDecoded(const DecodedImage& image) {
    auto decoded = std::make_shared<DecodedImage>(image);
    decoded->encoding = render::TexelEncoding::Float32;
    for (uint32_t& value : decoded->values) {
        value = std::bit_cast<uint32_t>(arith::HalfToFloat(arith::HalfTowardZero(arith::UnormOperand(value, 8))));
    }
    return decoded;
}

/// Fails unless `image` sampled by `projection` on a `width` x `height` set is the bitmap use
/// `role` names, at 1:1: the image is the set's size and the projection is the identity (the only
/// sampling Session O records under OCIO; decision 190). The support check refuses the same uses
/// before mutation from the PNG header (sources.h `OcioBitmapRecorded`, support.h).
render::Result<void> CheckOcioBitmap(const DagSource& source, uint32_t width, uint32_t height,
                                     const DecodedImage& image, core::Id node) {
    const BitmapShape shape{image.width, image.height, image.channels, image.encoding};
    const DagSource::Ocio role = source.ocio;
    const OcioBitmapUse use = role == DagSource::Ocio::Grey16Mask ? OcioBitmapUse::Grey16Mask
                              : role == DagSource::Ocio::Raw8Fill ? OcioBitmapUse::RawFill
                              : role == DagSource::Ocio::DataFill ? OcioBitmapUse::DataFill
                                                                  : OcioBitmapUse::SrgbFill;
    const bool sixteenSrgb = use == OcioBitmapUse::SrgbFill && image.encoding == render::TexelEncoding::Unorm16;
    if (OcioBitmapRecorded(use, source.projection, width, height, shape) && (!sixteenSrgb || source.ocioSoleFill)) {
        return {};
    }
    if (sixteenSrgb && OcioBitmapRecorded(use, source.projection, width, height, shape)) {
        return EvalFail(EvalErrorKind::UnsupportedSource,
                        "under OCIO, a 16-bit colour bitmap in sRGB on an sRGB8 channel is recorded as the one fill "
                        "of its stack, in Normal mode at opacity 1 without mask or effects, only (R-322, decision 422)",
                        node);
    }
    if (use == OcioBitmapUse::DataFill) {
        return EvalFail(EvalErrorKind::UnsupportedSource,
                        "under OCIO, only a 16-bit bitmap in Data, DataSigned or NormalXYZLeft sampled 1:1 is recorded "
                        "on a channel that is not sRGB8 (R-322; phase1.15_compositor-colour-fits, decision 422)",
                        node);
    }
    return EvalFail(EvalErrorKind::UnsupportedSource,
                    std::string("under OCIO, only ") +
                        (role == DagSource::Ocio::Grey16Mask ? "a 16-bit grey mask source"
                                                             : "an 8-bit colour bitmap on an sRGB8 channel") +
                        " sampled 1:1 is recorded (Session O; phase1.15_compositor-colour-fits, decision 190)",
                    node);
}

/// A 16-bit sRGB colour bitmap filled alone on an sRGB8 channel under OCIO (decision 422): each
/// code c is the sRGB8 operand of the code the reference program stores for it (`OcioSrgb16Code`),
/// so the fill's store writes that code. Valid at 1:1 as the one Normal fill at opacity 1 only
/// (CheckOcioBitmap).
std::shared_ptr<const DecodedImage> OcioSrgb16Decoded(const DecodedImage& image) {
    auto decoded = std::make_shared<DecodedImage>(image);
    decoded->encoding = render::TexelEncoding::Float32;
    for (uint32_t& value : decoded->values) value = std::bit_cast<uint32_t>(arith::Srgb8Operand(OcioSrgb16Code(value)));
    return decoded;
}

}  // namespace

render::Result<PreparedBitmap> PrepareBitmap(const TileGrid& grid, const DagSource& source, uint32_t channels,
                                             std::shared_ptr<const DecodedImage> image, BitmapTextures& textures,
                                             core::Id node) {
    std::string imageKey = source.sha256;
    if (source.invertGreen) {
        imageKey += "/normal-texture";
        std::shared_ptr<const DecodedImage>& texture = textures.normalTextures[source.sha256];
        if (!texture) {
            render::Result<std::shared_ptr<const DecodedImage>> made = NormalTexture(*image, node);
            if (!made) return render::Unexpected(made.error());
            texture = *made;
        }
        render::Result<void> recorded =
            CheckNormalTexture(source, grid.width, grid.height, *image, *texture, node);
        if (!recorded) return render::Unexpected(recorded.error());
        image = texture;
    }
    render::Result<void> sampling = CheckSampling(source.projection, grid.width,
                                                  grid.height, *image, source.signedRange, node);
    if (!sampling) return render::Unexpected(sampling.error());
    if (source.ocio != DagSource::Ocio::None) {
        render::Result<void> recorded = CheckOcioBitmap(source, grid.width, grid.height, *image, node);
        if (!recorded) return render::Unexpected(recorded.error());
    }
    const bool ocioSrgb16 =
        source.ocio == DagSource::Ocio::Srgb8Fill && image->encoding == render::TexelEncoding::Unorm16;
    if (source.ocio == DagSource::Ocio::Raw8Fill) {
        imageKey += "/ocio-raw";
        std::shared_ptr<const DecodedImage>& decoded = textures.ocioRawDecoded[source.sha256];
        if (!decoded) decoded = OcioRawDecoded(*image);
        image = decoded;
    }
    if (ocioSrgb16) {
        imageKey += "/ocio-srgb16";
        std::shared_ptr<const DecodedImage>& decoded = textures.ocioRawDecoded[source.sha256 + "/srgb16"];
        if (!decoded) decoded = OcioSrgb16Decoded(*image);
        image = decoded;
    } else if (source.srgbDecode) {
        if (source.l8Material) {
            render::Result<void> recorded = CheckSrgbL8MaterialBitmap(source.projection, grid.width,
                                                                      grid.height, *image, node);
            if (!recorded) return render::Unexpected(recorded.error());
        }
        if (image->encoding == render::TexelEncoding::Unorm8 &&
            ReadsMipLevels(source.projection, grid.width, grid.height, *image)) {
            return EvalFail(EvalErrorKind::UnsupportedSource,
                            "bilinear minification of an 8-bit sRGB bitmap that reads its mip levels is a "
                            "release gap: the reference program's sRGB8 mip levels are not measured "
                            "(phase1.15_compositor-colour-fits item 2.7, decision 219)", node);
        }
        imageKey += source.l8Material ? "/srgb-l8" : "/srgb";
        std::shared_ptr<const DecodedImage>& decoded =
            textures.srgbDecoded[source.l8Material ? source.sha256 + "/l8" : source.sha256];
        if (!decoded) {
            render::Result<std::shared_ptr<const DecodedImage>> made = SrgbDecoded(*image, source.l8Material, node);
            if (!made) return render::Unexpected(made.error());
            decoded = *made;
        }
        image = decoded;
    }
    bool signedRange = source.signedRange;
    if (image->channels == 3 && channels == 1) {
        render::Result<void> recorded =
            CheckGreyTexture(source, grid.width, grid.height, *image, node);
        if (!recorded) return render::Unexpected(recorded.error());
        imageKey += signedRange ? "/grey-signed" : "/grey";
        std::shared_ptr<const DecodedImage>& grey = textures.greyTextures[imageKey];
        if (!grey) grey = GreyTexture(*image, signedRange);
        image = grey;
        signedRange = false;  // the texture holds the signed values
    }
    return PreparedBitmap{std::move(image), std::move(imageKey), signedRange};
}

RasterSource UnrecordedBitmap(const DagSource& source) {
    RasterSource raster;
    raster.kind = RasterSource::Kind::Bitmap;
    raster.image = source.sha256;
    raster.projection = source.projection;
    raster.srgbDecode = source.srgbDecode;
    raster.signedRange = source.signedRange;
    raster.invertGreen = source.invertGreen;
    return raster;
}

namespace {

/// One tile evaluation: pins, deferred unpins and the retry that flushes the store when the
/// budget is full of tiles whose operations are only queued.
class TileEvaluation {
public:
    TileEvaluation(const ChannelDag& dag, uint32_t tx, uint32_t ty, EvalEnvironment& env,
                   EvaluationStats& stats)
        : m_dag(dag), m_tx(tx), m_ty(ty), m_env(env), m_stats(stats),
          m_width(dag.grid.TileWidth(tx)), m_height(dag.grid.TileHeight(ty)),
          m_masksFirst(dag.profile.production && env.cache.onePass()) {}

    ~TileEvaluation() {
        for (const TileHandle tile : m_pinned) m_env.cache.Unpin(tile);
        for (const TileHandle tile : m_deferred) m_env.cache.Unpin(tile);
    }

    render::Result<Operand> Run() {
        if (!m_dag.root.isolated) {
            return EvaluateList(m_dag.root, Operand::Constant(m_dag.base, 1.0f), true);
        }
        if (m_dag.root.layers.empty()) return Operand::Constant(m_dag.base, 1.0f);
        // Isolated root (profile.h): the layers composite from a transparent start, then the
        // result is composited over the base once, v = base + (C - base) a, stored with the
        // channel's write rule (the Replace mix at opacity 1, whose alpha is the coverage).
        const CacheKey key{m_dag.root.owner, CacheKind::Readout, m_dag.readoutHash, m_tx, m_ty};
        render::Result<std::optional<TileHandle>> cached = Lookup(key);
        if (!cached) return render::Unexpected(cached.error());
        if (*cached) return Operand::Of(**cached);
        render::Result<Operand> stack =
            EvaluateList(m_dag.root, Operand::Constant({0.0f, 0.0f, 0.0f}, 0.0f), true);
        if (!stack) return stack;
        render::Result<TileHandle> dst = Allocate(key, m_dag.tileFormat);
        if (!dst) return render::Unexpected(dst.error());
        BlendOp op;
        op.dst = *dst;
        op.acc = Operand::Constant(m_dag.readoutBase, 1.0f);
        op.source = *stack;
        op.mode = core::BlendingMode::Replace;
        op.opacity = 1.0f;
        op.fusedReadout = m_dag.profile.fusedReadout;
        render::Result<void> queued = m_env.store.Blend(op);
        if (!queued) return render::Unexpected(queued.error());
        ++m_stats.blends;
        Defer(*stack);
        return Operand::Of(*dst);
    }

    /// The isolated root composited over `base` before the channel's write rule: a constant for
    /// an empty stack, else a 32-bit float tile (raw), which stays pinned after this evaluation.
    render::Result<Operand> RunFloat32Readout(const std::array<float, 3>& base) {
        if (!m_dag.root.isolated) {
            return EvalFail(EvalErrorKind::UnsupportedSource,
                            "the float32 read-out needs a profile whose root list is isolated");
        }
        if (m_dag.root.layers.empty()) return Operand::Constant(base, 1.0f);
        HashWriter hash;
        hash.Sub(m_dag.readoutHash).Str("float32-readout").F32(base[0]).F32(base[1]).F32(base[2]);
        const CacheKey key{m_dag.root.owner, CacheKind::Readout, hash.Finish(), m_tx, m_ty};
        render::Result<std::optional<TileHandle>> cached = Lookup(key);
        if (!cached) return render::Unexpected(cached.error());
        if (*cached) return Keep(Operand::Of(**cached));
        render::Result<Operand> stack =
            EvaluateList(m_dag.root, Operand::Constant({0.0f, 0.0f, 0.0f}, 0.0f), true);
        if (!stack) return stack;
        TileFormat format;
        format.encoding = render::TexelEncoding::Float32;
        format.channels = m_dag.tileFormat.channels;
        render::Result<TileHandle> dst = Allocate(key, format);
        if (!dst) return render::Unexpected(dst.error());
        BlendOp op;
        op.dst = *dst;
        op.acc = Operand::Constant(base, 1.0f);
        op.source = *stack;
        op.mode = core::BlendingMode::Replace;
        op.opacity = 1.0f;
        op.fusedReadout = m_dag.profile.fusedReadout;
        op.rawOutput = true;
        render::Result<void> queued = m_env.store.Blend(op);
        if (!queued) return render::Unexpected(queued.error());
        ++m_stats.blends;
        Defer(*stack);
        return Keep(Operand::Of(*dst));
    }

    /// The isolated root list from a transparent start (EvaluateIsolatedRoot).
    render::Result<Operand> RunIsolatedRoot() {
        if (!m_dag.root.isolated) {
            return EvalFail(EvalErrorKind::UnsupportedSource,
                            "the root list before its read-out needs a profile whose root list is isolated");
        }
        if (m_dag.root.layers.empty()) return Operand::Constant({0.0f, 0.0f, 0.0f}, 0.0f);
        render::Result<Operand> stack =
            EvaluateList(m_dag.root, Operand::Constant({0.0f, 0.0f, 0.0f}, 0.0f), true);
        if (!stack) return stack;
        return Keep(*stack);
    }

    /// The mask `layer` blends with on this tile (pinned until the end of the tile), made on `area` only.
    render::Result<Operand> RunMask(const DagLayer& layer, const MaskArea* area) {
        if (area != nullptr) {
            m_area = {area->tiles[size_t{m_ty} * m_dag.grid.TilesX() + m_tx], area->hash};
            if (m_area.texels && m_area.texels->Count() == 0) return Operand::Constant({0.0f, 0.0f, 0.0f}, 1.0f);
        }
        return MaskOf(layer);
    }

private:
    /// The texels a list, a mask or a content is evaluated on: where the masks of the groups around it,
    /// and for a content its layer's own, are above zero. Without `texels`, the whole tile.
    struct Area {
        std::shared_ptr<const TileArea> texels;
        /// What `texels` was made from: the hashes of those masks.
        Digest hash{};
    };

    /// The key of a tile made on `m_area`: `hash` itself on the whole tile.
    CacheKey KeyOf(core::Id node, CacheKind kind, const Digest& hash) const {
        if (!m_area.texels && !m_wholeContents) return {node, kind, hash, m_tx, m_ty};
        HashWriter writer;
        writer.Sub(hash).Str("area").Sub(m_area.hash).Bool(m_wholeContents);
        return {node, kind, writer.Finish(), m_tx, m_ty};
    }

    /// Whether `mode` turns the accumulator by the source's normal: it then reads the source's colour
    /// at mask 0, and under a coverage of 0, too (arith.cpp `TowardFlat`).
    static bool Rotates(core::BlendingMode mode) {
        using M = core::BlendingMode;
        return mode == M::NormalMapCombine || mode == M::NormalMapDetail || mode == M::NormalMapInverseDetail;
    }

    /// Takes `operand`'s pin out of this evaluation's hands: the caller unpins it.
    Operand Keep(const Operand& operand) {
        for (auto it = m_pinned.begin(); it != m_pinned.end(); ++it) {
            if (*it == operand.tile) {
                m_pinned.erase(it);
                break;
            }
        }
        return operand;
    }

    render::Result<std::optional<TileHandle>> Lookup(const CacheKey& key) {
        const uint64_t evictionsBefore = m_env.cache.stats().evictions;
        std::optional<TileHandle> tile = m_env.cache.Lookup(key);
        m_stats.evictions += m_env.cache.stats().evictions - evictionsBefore;
        if (tile) {
            ++m_stats.cacheHits;
            m_pinned.push_back(*tile);
        } else {
            ++m_stats.cacheMisses;
        }
        return tile;
    }

    /// A new cached tile; when the budget holds only pinned tiles, the queued operations are run
    /// so the tiles they read can be released, then the allocation is retried once.
    render::Result<TileHandle> Allocate(const CacheKey& key, const TileFormat& format) {
        const uint64_t evictionsBefore = m_env.cache.stats().evictions;
        render::Result<TileHandle> tile =
            m_env.cache.Allocate(key, format, m_width, m_height, m_env.store);
        if (!tile && EvalErrorKindOf(tile.error()) == EvalErrorKind::TileBudgetExceeded &&
            !m_deferred.empty()) {
            render::Result<void> flushed = m_env.store.Flush();
            if (!flushed) return render::Unexpected(flushed.error());
            ++m_stats.flushes;
            for (const TileHandle deferred : m_deferred) m_env.cache.Unpin(deferred);
            m_deferred.clear();
            tile = m_env.cache.Allocate(key, format, m_width, m_height, m_env.store);
        }
        m_stats.evictions += m_env.cache.stats().evictions - evictionsBefore;
        if (!tile) return tile;
        m_pinned.push_back(*tile);
        return tile;
    }

    /// Marks a pinned input as done once the operation reading it is queued; it is unpinned at
    /// the end of the tile, or earlier when a flush makes room.
    void Defer(const Operand& operand) {
        if (operand.kind != Operand::Kind::Tile) return;
        for (auto it = m_pinned.begin(); it != m_pinned.end(); ++it) {
            if (*it == operand.tile) {
                m_pinned.erase(it);
                // Soft limits are the CPU store's, which has run the operation by now.
                if (m_env.cache.limits().soft) {
                    m_env.cache.Unpin(operand.tile);
                } else {
                    m_deferred.push_back(operand.tile);
                }
                return;
            }
        }
    }

    /// The source of a layer or fill effect: a constant, or its projected tile of `format`.
    render::Result<Operand> SourceOperand(core::Id node, const DagSource& source, TileFormat format) {
        if (source.kind == DagSource::Kind::Uniform) {
            return Operand::Constant(source.uniform, 1.0f);
        }
        const CacheKey key = KeyOf(node, CacheKind::Content, source.hash);
        render::Result<std::optional<TileHandle>> cached = Lookup(key);
        if (!cached) return render::Unexpected(cached.error());
        if (*cached) return Operand::Of(**cached);
        if (source.kind == DagSource::Kind::Raster) return RasterOperand(key, node, *source.raster, format);
        if (source.kind == DagSource::Kind::Procedural) {
            if (!source.procedural || !m_env.procedurals || !m_env.procedurals->Available(*source.procedural))
                return EvalFail(EvalErrorKind::MissingResource, "procedural snapshot is unavailable", node);
            auto tile = Allocate(key, format);
            if (!tile) return render::Unexpected(tile.error());
            auto uploaded = m_env.store.Upload(*tile, source.procedural->image, m_tx * kTileSize, m_ty * kTileSize);
            if (!uploaded) return render::Unexpected(uploaded.error());
            ++m_stats.uploads;
            return Operand::Of(*tile);
        }
        if (m_env.resources == nullptr) {
            return EvalFail(EvalErrorKind::MissingResource,
                            "no resource provider for bitmap " + source.sha256, node);
        }
        std::shared_ptr<const DecodedImage> image = m_env.resources->Fetch(source.sha256);
        if (!image) {
            return EvalFail(EvalErrorKind::MissingResource,
                            "bitmap " + source.sha256 + " is not available", node);
        }
        render::Result<PreparedBitmap> prepared =
            PrepareBitmap(m_dag.grid, source, format.channels, std::move(image), m_env.textures, node);
        if (!prepared) {
            if (m_dag.profile.production && source.ocio == DagSource::Ocio::None &&
                EvalErrorKindOf(prepared.error()) == EvalErrorKind::UnsupportedSource) {
                return RasterOperand(key, node, UnrecordedBitmap(source), format);
            }
            return render::Unexpected(prepared.error());
        }
        // A wrap mode that can leave texels uncovered gives the content a coverage plane: the
        // fill keeps the value below there (resampling.json, RepeatNone).
        format.alpha = source.projection.MayUncover();
        return Projected(key, format, prepared->image, prepared->key, source.projection, prepared->signedRange);
    }

    /// A raster source's tile of `format` (production_sources.h).
    render::Result<Operand> RasterOperand(const CacheKey& key, core::Id node, const RasterSource& raster,
                                          TileFormat format) {
        format.alpha = raster.MayUncover();
        render::Result<DecodedImage> image =
            ProductionTile(raster, format, m_dag.grid.width, m_dag.grid.height, m_tx * kTileSize, m_ty * kTileSize,
                           m_width, m_height, m_area.texels, m_env.resources, m_env.geometry, m_env.production, node);
        if (!image) return render::Unexpected(image.error());
        render::Result<TileHandle> tile = Allocate(key, format);
        if (!tile) return render::Unexpected(tile.error());
        render::Result<void> uploaded = m_env.store.Upload(*tile, *image, 0, 0);
        m_env.production.spare = std::move(image->values);
        if (!uploaded) return render::Unexpected(uploaded.error());
        ++m_stats.uploads;
        return Operand::Of(*tile);
    }

    /// What a production mask's own Blur `effect` reads (production_effects.h): the mask under it, the
    /// chain `below` over the constant `start`, blurred over the whole sheet. The first tile that asks
    /// evaluates `below` on every tile; each then takes its window.
    render::Result<Operand> BlurredOperand(core::Id owner, const Operand& start, std::span<const DagEffect> below,
                                           const DagEffect& effect, const TileFormat& format) {
        const CacheKey key = KeyOf(effect.uid, CacheKind::Content, effect.hash);
        render::Result<std::optional<TileHandle>> cached = Lookup(key);
        if (!cached) return render::Unexpected(cached.error());
        if (*cached) return Operand::Of(**cached);
        const TileGrid& grid = m_dag.grid;
        std::shared_ptr<const std::vector<uint16_t>>& sheet = m_env.production.blurred[Hex(effect.hash)];
        if (!sheet) {
            std::vector<float> codes(size_t{grid.width} * grid.height);
            for (uint32_t ty = 0; ty < grid.TilesY(); ++ty) {
                for (uint32_t tx = 0; tx < grid.TilesX(); ++tx) {
                    TileEvaluation tile(m_dag, tx, ty, m_env, m_stats);
                    render::Result<Operand> value = tile.RunEffects(owner, CacheKind::Mask, start, below, format);
                    if (!value) return value;
                    render::Result<TileImage> image = m_env.store.Read(value->tile);
                    if (!image) return render::Unexpected(image.error());
                    const std::byte* from = image->texels.data();
                    for (uint32_t y = 0; y < image->height; ++y) {
                        float* to = &codes[(size_t{ty} * kTileSize + y) * grid.width + size_t{tx} * kTileSize];
                        for (uint32_t x = 0; x < image->width; ++x, from += sizeof(uint16_t)) {
                            uint16_t code = 0;
                            std::memcpy(&code, from, sizeof(code));
                            to[x] = static_cast<float>(code);
                        }
                    }
                }
            }
            codes = OwnBlur(std::move(codes), grid.width, grid.height, effect.intensity);
            auto rounded = std::make_shared<std::vector<uint16_t>>(codes.size());
            std::transform(codes.begin(), codes.end(), rounded->begin(), [](float code) {
                return static_cast<uint16_t>(std::clamp(code + 0.5f, 0.0f, 65535.0f));
            });
            sheet = std::move(rounded);
        }
        DecodedImage window;
        window.width = m_width;
        window.height = m_height;
        window.channels = 1;
        window.encoding = render::TexelEncoding::Unorm16;
        window.values.reserve(size_t{m_width} * m_height);
        for (uint32_t y = 0; y < m_height; ++y) {
            const auto row = sheet->begin() + static_cast<std::ptrdiff_t>(
                (size_t{m_ty} * kTileSize + y) * grid.width + size_t{m_tx} * kTileSize);
            window.values.insert(window.values.end(), row, row + m_width);
        }
        render::Result<TileHandle> tile = Allocate(key, format);
        if (!tile) return render::Unexpected(tile.error());
        render::Result<void> uploaded = m_env.store.Upload(*tile, window, 0, 0);
        if (!uploaded) return render::Unexpected(uploaded.error());
        ++m_stats.uploads;
        return Operand::Of(*tile);
    }

    render::Result<Operand> Projected(const CacheKey& key, const TileFormat& format,
                                      std::shared_ptr<const DecodedImage> image, const std::string& imageKey,
                                      const UvProjection& projection, bool signedRange) {
        render::Result<TileHandle> tile = Allocate(key, format);
        if (!tile) return render::Unexpected(tile.error());
        ProjectOp op;
        op.dst = *tile;
        op.image = std::move(image);
        op.imageKey = imageKey;
        op.projection = projection;
        op.setWidth = m_dag.grid.width;
        op.setHeight = m_dag.grid.height;
        op.x0 = m_tx * kTileSize;
        op.y0 = m_ty * kTileSize;
        op.signedRange = signedRange;
        op.area = m_area.texels;
        render::Result<void> projected = m_env.store.Project(op);
        if (!projected) return render::Unexpected(projected.error());
        ++m_stats.uploads;
        return Operand::Of(*tile);
    }

    /// A constant stored in `format` and read back (the operand a tile of it would hold).
    static std::array<float, 4> StoredConstant(const std::array<float, 4>& value, const TileFormat& format) {
        std::array<float, 4> out{0.0f, 0.0f, 0.0f, value[3]};
        for (uint32_t c = 0; c < format.channels; ++c) {
            out[c] = OperandOf(StoreValue(value[c], format, c), format, c);
        }
        return out;
    }

    /// Runs `effects` over `start` (a layer's content or a mask) in `format`, from the highest
    /// cached output up; each output is stored in `format` (whose coverage plane is the start's:
    /// levels keep it, a fill effect over a covered backdrop keeps full coverage) and cached
    /// under (`owner`, `kind`, the effect's chained hash). A mask's fill effect blends through the
    /// effect mix fma(r - a, alpha, a) (masks-levels.json `mask-stack-effect-mix`); a content fill
    /// effect through the layer mix a (1 - alpha) + r alpha (Tier 0 `effect-order`, decision 346).
    render::Result<Operand> RunEffects(core::Id owner, CacheKind kind, Operand start,
                                       std::span<const DagEffect> effects, TileFormat format) {
        const bool effectMix = kind == CacheKind::Mask;
        Operand acc = start;
        size_t first = 0;
        for (size_t i = effects.size(); i > 0; --i) {
            const CacheKey key = KeyOf(owner, kind, effects[i - 1].hash);
            render::Result<std::optional<TileHandle>> cached = Lookup(key);
            if (!cached) return render::Unexpected(cached.error());
            if (*cached) {
                acc = Operand::Of(**cached);
                first = i;
                break;
            }
        }
        for (size_t i = first; i < effects.size(); ++i) {
            const DagEffect& effect = effects[i];
            const CacheKey key = KeyOf(owner, kind, effect.hash);
            if (effect.kind == DagEffect::Kind::Levels) {
                if (acc.kind == Operand::Kind::Constant) {
                    std::array<float, 4> value = acc.value;
                    for (uint32_t c = 0; c < format.channels; ++c) value[c] = arith::Levels(value[c], effect.levels[c]);
                    const std::array<float, 4> stored = StoredConstant(value, format);
                    acc = Operand::Constant({stored[0], stored[1], stored[2]}, stored[3]);
                    continue;
                }
                render::Result<TileHandle> dst = Allocate(key, format);
                if (!dst) return render::Unexpected(dst.error());
                LevelsOp op;
                op.dst = *dst;
                op.src = acc.tile;
                op.components = effect.levels;
                op.area = m_area.texels;
                render::Result<void> queued = m_env.store.Levels(op);
                if (!queued) return render::Unexpected(queued.error());
                ++m_stats.levels;
                Defer(acc);
                acc = Operand::Of(*dst);
                continue;
            }
            if (effect.kind == DagEffect::Kind::RecordedBlur) {
                // The content rounded toward zero to binary16, blended Normal at opacity 1 (the
                // only recorded configuration, decision 346): the result is that value, stored.
                // The recording covers every texel; a content that may leave texels uncovered
                // (a coverage plane) is not recorded.
                if (format.alpha) {
                    return EvalFail(EvalErrorKind::UnsupportedNode,
                                    "the Blur filter over a content with uncovered texels is not recorded "
                                    "(phase3.2_proc-filter-families item 2.5, decision 346)",
                                    effect.uid);
                }
                if (acc.kind == Operand::Kind::Constant) {
                    std::array<float, 4> value = acc.value;
                    for (uint32_t c = 0; c < format.channels; ++c) {
                        value[c] = arith::HalfToFloat(arith::HalfTowardZero(value[c]));
                    }
                    const std::array<float, 4> stored = StoredConstant(value, format);
                    acc = Operand::Constant({stored[0], stored[1], stored[2]}, stored[3]);
                    continue;
                }
                render::Result<TileHandle> dst = Allocate(key, format);
                if (!dst) return render::Unexpected(dst.error());
                BlendOp op;
                op.dst = *dst;
                op.acc = acc;
                op.source = acc;
                op.sourceHalfTowardZero = true;
                op.area = m_area.texels;
                render::Result<void> queued = m_env.store.Blend(op);
                if (!queued) return render::Unexpected(queued.error());
                ++m_stats.blends;
                Defer(acc);
                acc = Operand::Of(*dst);
                continue;
            }
            // A constant mask is its own blur; it is constant on every tile alike.
            render::Result<Operand> source =
                effect.kind != DagEffect::Kind::Blur ? SourceOperand(effect.uid, *effect.source, format)
                : acc.kind == Operand::Kind::Constant
                    ? render::Result<Operand>(acc)
                    : BlurredOperand(owner, start, effects.first(i), effect, format);
            if (!source) return source;
            if (acc.kind == Operand::Kind::Constant && source->kind == Operand::Kind::Constant) {
                arith::CompositeInput in;
                in.acc = acc.value;
                in.src = source->value;
                in.opacity = effect.opacity;
                in.mode = effect.mode;
                in.clampUnorm = format.IsUnorm();
                in.effectMix = effectMix;
                in.channels = format.channels;
                const std::array<float, 4> stored = StoredConstant(arith::Composite(in), format);
                acc = Operand::Constant({stored[0], stored[1], stored[2]}, stored[3]);
                continue;
            }
            render::Result<TileHandle> dst = Allocate(key, format);
            if (!dst) return render::Unexpected(dst.error());
            BlendOp op;
            op.dst = *dst;
            op.acc = acc;
            op.source = *source;
            op.mode = effect.mode;
            op.opacity = effect.opacity;
            op.effectMix = effectMix;
            op.area = m_area.texels;
            render::Result<void> queued = m_env.store.Blend(op);
            if (!queued) return render::Unexpected(queued.error());
            ++m_stats.blends;
            Defer(acc);
            Defer(*source);
            acc = Operand::Of(*dst);
        }
        return acc;
    }

    render::Result<Operand> ContentOf(const DagLayer& layer) {
        render::Result<Operand> source = SourceOperand(layer.uid, *layer.source, m_dag.tileFormat);
        if (!source) return source;
        if (layer.effects.empty()) return source;
        TileFormat format = m_dag.tileFormat;
        format.alpha = layer.source->MayUncover();
        return RunEffects(layer.uid, CacheKind::Effect, *source, layer.effects, format);
    }

    /// The mask a layer blends with: its constant, or its mask raster (16 bits) after its effects
    /// and geometry mask.
    render::Result<Operand> MaskOf(const DagLayer& layer) {
        if (!layer.maskStack) return Operand::Constant({layer.mask, layer.mask, layer.mask}, 1.0f);
        const DagMask& mask = *layer.maskStack;
        const TileFormat format = TileFormatOf(kMaskFormat);
        const CacheKey key = KeyOf(layer.uid, CacheKind::Mask, mask.hash);
        if (m_env.cache.onePass()) m_env.cache.KeepMask(key.hash);
        if (mask.geometry) {
            render::Result<std::optional<TileHandle>> cached = Lookup(key);
            if (!cached) return render::Unexpected(cached.error());
            if (*cached) return Operand::Of(**cached);
        }
        const Operand background = Operand::Constant({mask.background, mask.background, mask.background}, 1.0f);
        render::Result<Operand> value = RunEffects(layer.uid, CacheKind::Mask, background, mask.effects, format);
        if (!value || !mask.geometry) return value;
        if (m_env.geometry == nullptr) {
            return EvalFail(EvalErrorKind::MissingResource, "no geometry mask provider", layer.uid);
        }
        std::shared_ptr<const DecodedImage> raster = m_env.geometry->Coverage(mask.geometry->query);
        if (!raster || raster->width != m_dag.grid.width || raster->height != m_dag.grid.height) {
            return EvalFail(EvalErrorKind::MissingResource, "the geometry mask raster is not available", layer.uid);
        }
        UvProjection identity;
        identity.filter = core::FilteringMode::Nearest;
        const CacheKey geometryKey = KeyOf(layer.uid, CacheKind::Content, mask.geometry->hash);
        render::Result<std::optional<TileHandle>> cachedGeometry = Lookup(geometryKey);
        if (!cachedGeometry) return render::Unexpected(cachedGeometry.error());
        Operand geometry;
        if (*cachedGeometry) {
            geometry = Operand::Of(**cachedGeometry);
        } else {
            const std::string imageKey = "geometry/" + Hex(mask.geometry->hash);
            render::Result<Operand> projected = Projected(geometryKey, format, raster, imageKey, identity, false);
            if (!projected) return projected;
            geometry = *projected;
        }
        // The geometry mask multiplies the mask (0 or 1: the effect mix keeps the product exact).
        render::Result<TileHandle> dst = Allocate(key, format);
        if (!dst) return render::Unexpected(dst.error());
        BlendOp op;
        op.dst = *dst;
        op.acc = *value;
        op.source = geometry;
        op.mode = core::BlendingMode::Multiply;
        op.effectMix = true;
        op.area = m_area.texels;
        render::Result<void> queued = m_env.store.Blend(op);
        if (!queued) return render::Unexpected(queued.error());
        ++m_stats.blends;
        Defer(*value);
        Defer(geometry);
        return Operand::Of(*dst);
    }

    static bool SameTile(const Operand& a, const Operand& b) {
        return a.kind == Operand::Kind::Tile && b.kind == Operand::Kind::Tile && a.tile == b.tile;
    }

    /// `emptyStart`: `start` is the empty start of an isolated list (CompositeInput::emptyBackdrop);
    /// a PassThrough group's children start from the accumulator below the group, which is the
    /// empty start only where the group is the first layer of a list that starts empty.
    render::Result<Operand> EvaluateList(const DagList& list, const Operand& start, bool emptyStart) {
        Operand acc = start;
        TileFormat format = m_dag.tileFormat;
        format.alpha = list.isolated;
        // The highest cached prefix, searched from the top: everything below it is served by
        // that one tile, everything above it is computed.
        size_t first = 0;
        for (size_t i = list.layers.size(); i > 0; --i) {
            const DagLayer& layer = list.layers[i - 1];
            const CacheKey key = KeyOf(list.owner, CacheKind::Prefix, layer.prefixHash);
            render::Result<std::optional<TileHandle>> cached = Lookup(key);
            if (!cached) return render::Unexpected(cached.error());
            if (*cached) {
                acc = Operand::Of(**cached);
                first = i;
                break;
            }
        }
        for (size_t i = first; i < list.layers.size(); ++i) {
            const DagLayer& layer = list.layers[i];
            const CacheKey key = KeyOf(list.owner, CacheKind::Prefix, layer.prefixHash);
            // An export's masks come first: they say where the layer is evaluated.
            render::Result<Operand> mask = Operand{};
            Area area = m_area;
            if (m_masksFirst) {
                mask = MaskOf(layer);
                if (!mask) return mask;
                if (!m_wholeContents && !Rotates(layer.mode) && mask->kind == Operand::Kind::Tile) {
                    area.texels = m_env.store.AreaOf(mask->tile, m_area.texels);
                }
            }
            const bool masked = area.texels != m_area.texels;
            if (masked) {
                HashWriter writer;
                writer.Sub(m_area.hash).Sub(layer.maskStack->hash);
                area.hash = writer.Finish();
            }
            // Nothing of the layer on this tile: the accumulator stays as it is stored, but for a partly
            // covered float colour (cpu_store.cpp `Blend`), which the blend below rounds again. The last
            // layer always has its tile: a later evaluation looks for the list's result under its key.
            if (masked && format.IsUnorm() && i + 1 < list.layers.size() && area.texels->Count() == 0) {
                Defer(*mask);
                continue;
            }
            // A PassThrough group's children start from this accumulator (kept pinned: the
            // group composite reads it again); any other group from a transparent start.
            std::swap(m_area, area);
            const bool wholeContents = std::exchange(m_wholeContents, m_wholeContents || (layer.group && Rotates(layer.mode)));
            render::Result<Operand> source =
                masked && m_area.texels->Count() == 0 ? Operand::Constant({0.0f, 0.0f, 0.0f}, 0.0f)
                : !layer.group ? ContentOf(layer)
                : layer.group->fromBackdrop
                    ? EvaluateList(*layer.group, acc, emptyStart && i == 0)
                    : EvaluateList(*layer.group, Operand::Constant({0.0f, 0.0f, 0.0f}, 0.0f), true);
            m_wholeContents = wholeContents;
            std::swap(m_area, area);
            if (!source) return source;
            if (!m_masksFirst) {
                mask = MaskOf(layer);
                if (!mask) return mask;
            }
            render::Result<TileHandle> dst = Allocate(key, format);
            if (!dst) return render::Unexpected(dst.error());
            BlendOp op;
            op.dst = *dst;
            op.acc = acc;
            op.source = *source;
            op.mask = *mask;
            op.mode = layer.mode;
            op.opacity = layer.opacity;
            op.coverageWeights = m_dag.profile.coverageWeights;
            op.emptyBackdrop = emptyStart && i == 0;
            op.area = m_area.texels;
            op.maskedSource = masked;
            render::Result<void> queued = m_env.store.Blend(op);
            if (!queued) return render::Unexpected(queued.error());
            ++m_stats.blends;
            if (!list.fromBackdrop || !SameTile(acc, start)) Defer(acc);
            Defer(*source);
            Defer(*mask);
            acc = Operand::Of(*dst);
        }
        return acc;
    }

    const ChannelDag& m_dag;
    uint32_t m_tx;
    uint32_t m_ty;
    EvalEnvironment& m_env;
    EvaluationStats& m_stats;
    uint32_t m_width;
    uint32_t m_height;
    /// An export of a production project, which reads each layer once: masks before contents.
    bool m_masksFirst;
    /// Inside a group whose blend reads the colour under a coverage of 0 (`Rotates`).
    bool m_wholeContents = false;
    Area m_area;
    std::vector<TileHandle> m_pinned;
    std::vector<TileHandle> m_deferred;
};

/// The read-out of a 32-bit float channel under a profile that blends the root layers over the
/// base (`RootComposite::OverBase`): every sample re-composited over the channel base once
/// (arith::Float32Readout; blend-modes.json "1 + (v - 1)"). The accumulator tiles stay raw, as
/// the blend fits read their backdrop. An isolated root is composited over the base by its
/// read-out blend instead (`TileEvaluation::Run`), which is this rule at full coverage.
void ReadOut(const ChannelDag& dag, TileResult& tile) {
    if (dag.tileFormat.encoding != render::TexelEncoding::Float32 || dag.root.isolated) return;
    const uint32_t channels = dag.tileFormat.channels;
    const size_t samples = tile.texels.size() / sizeof(float);
    for (size_t i = 0; i < samples; ++i) {
        float value = 0.0f;
        std::memcpy(&value, tile.texels.data() + i * sizeof(float), sizeof(float));
        value = arith::Float32Readout(value, dag.base[i % channels]);
        std::memcpy(tile.texels.data() + i * sizeof(float), &value, sizeof(float));
    }
}

}  // namespace

namespace {

/// After a tile under a one-pass cache (`TileCache::SetOnePass`): releases the contents, effects
/// and accumulators it was made from. The read-outs stay, the layers' masks (`MaskOf`), which do not
/// depend on the channel, and with `root` the accumulator of the whole root list, which the virtual
/// normal's three parts and the values before a read-out read again.
void SweepTile(const ChannelDag& dag, EvalEnvironment& env, bool root) {
    if (!env.cache.onePass()) return;
    if (root && !dag.root.layers.empty()) env.shared.insert(dag.root.layers.back().prefixHash);
    env.cache.Sweep(env.store, [&](const CacheKey& key) {
        return key.kind == CacheKind::Readout ||
               (key.kind == CacheKind::Mask && env.cache.KeepsMask(key.hash)) ||
               (key.kind == CacheKind::Prefix && env.shared.contains(key.hash));
    });
}

}  // namespace

render::Result<Operand> EvaluateFloat32Readout(const ChannelDag& dag, EvalEnvironment& env, uint32_t tx,
                                               uint32_t ty, const std::array<float, 3>& base,
                                               EvaluationStats& stats) {
    render::Result<Operand> readout = TileEvaluation(dag, tx, ty, env, stats).RunFloat32Readout(base);
    SweepTile(dag, env, true);
    return readout;
}

render::Result<Operand> EvaluateIsolatedRoot(const ChannelDag& dag, EvalEnvironment& env, uint32_t tx,
                                             uint32_t ty, EvaluationStats& stats) {
    render::Result<Operand> list = TileEvaluation(dag, tx, ty, env, stats).RunIsolatedRoot();
    SweepTile(dag, env, true);
    return list;
}

render::Result<ChannelResult> EvaluateLayerMask(const ChannelDag& frame, const DagLayer& layer,
                                                EvalEnvironment& env, const MaskArea* area) {
    ChannelResult result;
    result.channel = frame.channel;
    result.format = kMaskFormat;
    result.tileFormat = TileFormatOf(kMaskFormat);
    result.width = frame.grid.width;
    result.height = frame.grid.height;
    for (uint32_t ty = 0; ty < frame.grid.TilesY(); ++ty) {
        for (uint32_t tx = 0; tx < frame.grid.TilesX(); ++tx) {
            TileResult tile;
            tile.x0 = tx * kTileSize;
            tile.y0 = ty * kTileSize;
            tile.width = frame.grid.TileWidth(tx);
            tile.height = frame.grid.TileHeight(ty);
            ++result.stats.tiles;
            {
                TileEvaluation evaluation(frame, tx, ty, env, result.stats);
                render::Result<Operand> mask = evaluation.RunMask(layer, area);
                if (!mask) return render::Unexpected(mask.error());
                if (mask->kind == Operand::Kind::Constant) {
                    tile.constant = std::array<float, 3>{mask->value[0], mask->value[1], mask->value[2]};
                    ++result.stats.constantTiles;
                } else {
                    render::Result<TileImage> image = env.store.Read(mask->tile);
                    if (!image) return render::Unexpected(image.error());
                    tile.texels = std::move(image->texels);
                }
            }
            result.tiles.push_back(std::move(tile));
        }
    }
    return result;
}

render::Result<ChannelResult> EvaluateChannel(const ChannelDag& dag, EvalEnvironment& env) {
    if (!ProceduralInputsAvailable(dag, env.procedurals))
        return EvalFail(EvalErrorKind::MissingResource, "procedural snapshot is unavailable");

    ChannelResult result;
    result.channel = dag.channel;
    result.format = dag.format;
    result.tileFormat = dag.tileFormat;
    result.width = dag.grid.width;
    result.height = dag.grid.height;
    for (uint32_t ty = 0; ty < dag.grid.TilesY(); ++ty) {
        for (uint32_t tx = 0; tx < dag.grid.TilesX(); ++tx) {
            TileResult tile;
            tile.x0 = tx * kTileSize;
            tile.y0 = ty * kTileSize;
            tile.width = dag.grid.TileWidth(tx);
            tile.height = dag.grid.TileHeight(ty);
            ++result.stats.tiles;
            {
                TileEvaluation evaluation(dag, tx, ty, env, result.stats);
                render::Result<Operand> output = evaluation.Run();
                if (!output) return render::Unexpected(output.error());
                if (output->kind == Operand::Kind::Constant) {
                    tile.constant = std::array<float, 3>{output->value[0], output->value[1],
                                                         output->value[2]};
                    ++result.stats.constantTiles;
                } else {
                    render::Result<TileImage> image = env.store.Read(output->tile);
                    if (!image) return render::Unexpected(image.error());
                    tile.texels = std::move(image->texels);
                    ReadOut(dag, tile);
                }
            }
            SweepTile(dag, env, dag.tileFormat.encoding == render::TexelEncoding::Float32);
            result.tiles.push_back(std::move(tile));
        }
    }
    return result;
}

}  // namespace uzp::evaluator
