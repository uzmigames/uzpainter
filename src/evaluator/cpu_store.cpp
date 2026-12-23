#include "evaluator/cpu_store.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <vector>

#include "evaluator/arith.h"
#include "evaluator/error.h"
#include "evaluator/height_to_normal.h"
#include "evaluator/parallel.h"
#include "evaluator/projection_uv.h"
#include "evaluator/tile_area.h"
#include "uzp_core/types/host_share.h"

namespace uzp::evaluator {

namespace {

using render::TexelEncoding;

bool IsCoverage(const TileFormat& format, uint32_t plane) { return format.alpha && plane == 3; }

/// Buffers kept for the next tiles: at most 1 GiB of 1024 x 1024 tiles of four planes.
constexpr size_t kFreeBuffers = 64;

/// The memory the mip chains of minified bitmaps may hold: on a set of one tile, and on a larger one.
constexpr uint64_t kOneTileChainBytes = uint64_t{512} << 20;
constexpr uint64_t kChainBytes = uint64_t{4} << 30;

}  // namespace

float OperandOf(uint32_t stored, const TileFormat& format, uint32_t plane) {
    switch (format.encoding) {
        case TexelEncoding::Unorm8:
            if (format.srgb && !IsCoverage(format, plane)) return arith::Srgb8Operand(stored);
            return arith::Unorm8OperandTable()[stored & 0xFF];
        case TexelEncoding::Unorm16: return arith::Unorm16OperandTable()[stored & 0xFFFF];
        case TexelEncoding::Float16:
        case TexelEncoding::Float32: return std::bit_cast<float>(stored);
    }
    return 0.0f;
}

uint32_t StoreValue(float value, const TileFormat& format, uint32_t plane) {
    if (format.halfCoverage && IsCoverage(format, plane) && (!format.halfCoverageFromHalf || value >= 0.5f)) {
        value = arith::HalfToFloat(arith::HalfNearestEven(value));
    }
    switch (format.encoding) {
        case TexelEncoding::Unorm8:
            if (format.srgb && !IsCoverage(format, plane)) return arith::Srgb8Store(value);
            return arith::WriteUnorm(value, 8);
        case TexelEncoding::Unorm16: return arith::WriteUnorm(value, 16);
        case TexelEncoding::Float16:
            return std::bit_cast<uint32_t>(arith::HalfToFloat(arith::HalfTowardZero(value)));
        case TexelEncoding::Float32: return std::bit_cast<uint32_t>(arith::Float32Store(value));
    }
    return 0;
}

const CpuTileStore::Tile* CpuTileStore::Find(TileHandle tile) const {
    const auto it = m_tiles.find(tile);
    return it == m_tiles.end() ? nullptr : &it->second;
}

render::Result<TileHandle> CpuTileStore::Allocate(const TileFormat& format, uint32_t width,
                                                  uint32_t height) {
    if (width == 0 || height == 0 || width > kTileSize || height > kTileSize) {
        return EvalFail(EvalErrorKind::Internal,
                        "a tile is 1 to " + std::to_string(kTileSize) + " texels on each axis");
    }
    Tile tile;
    tile.format = format;
    tile.width = width;
    tile.height = height;
    const size_t values = size_t{width} * height * format.StoredChannels();
    const auto free = std::find_if(m_free.begin(), m_free.end(), [&](const auto& buffer) { return buffer.size() == values; });
    if (free != m_free.end()) {
        tile.values = std::move(*free);
        *free = std::move(m_free.back());
        m_free.pop_back();
    } else {
        tile.values.resize(values);
    }
    const TileHandle handle = m_next++;
    m_bytes += TileBytes(format, width, height);
    m_tiles.emplace(handle, std::move(tile));
    return handle;
}

void CpuTileStore::Release(TileHandle tile) {
    const auto it = m_tiles.find(tile);
    if (it == m_tiles.end()) return;
    m_bytes -= TileBytes(it->second.format, it->second.width, it->second.height);
    if (m_free.size() < kFreeBuffers) m_free.push_back(std::move(it->second.values));
    m_tiles.erase(it);
}

render::Result<void> CpuTileStore::Upload(TileHandle handle, const DecodedImage& image,
                                          uint32_t x0, uint32_t y0) {
    const auto it = m_tiles.find(handle);
    if (it == m_tiles.end()) return EvalFail(EvalErrorKind::Internal, "upload into an unknown tile");
    Tile& tile = it->second;
    if (x0 + tile.width > image.width || y0 + tile.height > image.height) {
        return EvalFail(EvalErrorKind::UnsupportedSource,
                        "the bitmap (" + std::to_string(image.width) + "x" +
                            std::to_string(image.height) + ") does not cover the tile window");
    }
    if (image.channels < tile.format.channels) {
        return EvalFail(EvalErrorKind::UnsupportedSource,
                        "a bitmap with " + std::to_string(image.channels) +
                            " channels cannot fill a " + std::to_string(tile.format.channels) +
                            "-channel tile");
    }
    const bool sameDepth = image.encoding == tile.format.encoding;
    const bool codesToFloat32 = image.encoding == TexelEncoding::Unorm16 &&
                                tile.format.encoding == TexelEncoding::Float32;
    if (!sameDepth && !codesToFloat32) {
        return EvalFail(EvalErrorKind::UnsupportedSource,
                        "bitmap conversion into this channel format is not part of this profile "
                        "(phase1.8_compositor-sources-projection)");
    }
    const uint32_t stored = tile.format.StoredChannels();
    ForEachRange(tile.height, [&](size_t first, size_t last) {
        for (auto y = static_cast<uint32_t>(first); y < last; ++y) {
            ForEachRun(image.area.get(), tile.width, y, [&](uint32_t from, uint32_t to) {
                for (uint32_t x = from; x < to; ++x) {
                    uint32_t* out = &tile.values[(size_t{y} * tile.width + x) * stored];
                    for (uint32_t c = 0; c < tile.format.channels; ++c) {
                        const uint32_t sample = image.At(x0 + x, y0 + y, c);
                        out[c] = codesToFloat32
                                     ? std::bit_cast<uint32_t>(arith::UnormOperand(sample & 0xFFFF, 16))
                                     : sample;
                    }
                    if (stored == 4) {
                        for (uint32_t c = tile.format.channels; c < 3; ++c) out[c] = 0;
                        out[3] = image.coverage ? image.At(x0 + x, y0 + y, 3) : StoreValue(1.0f, tile.format, 3);
                    }
                }
            });
        }
    });
    return {};
}

const tu::Chain& CpuTileStore::ChainOf(const ProjectOp& op) {
    const auto bytes = [](const tu::Chain& chain) { return chain.texels.size() * sizeof(float) + chain.codes.size(); };
    const std::string key = op.imageKey + (op.image->encoding == render::TexelEncoding::Unorm16 ? "/16" : "/8");
    auto kept = m_chains.find(key);
    if (kept == m_chains.end()) {
        kept = m_chains.emplace(key, KeptChain{BitmapChain(*op.image), 0}).first;
        m_chainBytes += bytes(kept->second.chain);
        const bool oneTile = op.setWidth <= kTileSize && op.setHeight <= kTileSize;
        const uint64_t bound = std::min(oneTile ? kOneTileChainBytes : kChainBytes,
                                        core::HostMemory().value_or(std::numeric_limits<uint64_t>::max()) / 4);
        while (m_chainBytes > bound && m_chains.size() > 1) {
            auto oldest = m_chains.end();
            for (auto it = m_chains.begin(); it != m_chains.end(); ++it) {
                if (it != kept && (oldest == m_chains.end() || it->second.read < oldest->second.read)) oldest = it;
            }
            m_chainBytes -= bytes(oldest->second.chain);
            m_chains.erase(oldest);
        }
    }
    kept->second.read = ++m_chainReads;
    return kept->second.chain;
}

render::Result<void> CpuTileStore::Project(const ProjectOp& op) {
    const auto it = m_tiles.find(op.dst);
    if (it == m_tiles.end() || !op.image) {
        return EvalFail(EvalErrorKind::Internal, "projection into an unknown tile or of no bitmap");
    }
    Tile& tile = it->second;
    if (op.projection.MayUncover() && !tile.format.alpha) {
        return EvalFail(EvalErrorKind::Internal, "a projection that may uncover texels needs a coverage plane");
    }
    const DecodedImage& image = *op.image;
    const uint32_t stored = tile.format.StoredChannels();
    const tu::Chain* chain = nullptr;
    if (Minifies(op.projection, op.setWidth, op.setHeight, image)) {
        chain = &ChainOf(op);
    }
    ForEachRange(tile.height, [&](size_t first, size_t last) {
        for (auto y = static_cast<uint32_t>(first); y < last; ++y) {
            ForEachRun(op.area.get(), tile.width, y, [&](uint32_t from, uint32_t to) {
                for (uint32_t x = from; x < to; ++x) {
                    const ProjectedTexel texel = ProjectTexel(op.projection, image, op.x0 + x, op.y0 + y,
                                                              op.setWidth, op.setHeight, op.signedRange, chain);
                    uint32_t* out = &tile.values[(size_t{y} * tile.width + x) * stored];
                    for (uint32_t c = 0; c < tile.format.channels; ++c) {
                        out[c] = StoreValue(texel.covered ? texel.value[c] : 0.0f, tile.format, c);
                    }
                    if (stored == 4) {
                        for (uint32_t c = tile.format.channels; c < 3; ++c) out[c] = 0;
                        out[3] = StoreValue(texel.covered ? 1.0f : 0.0f, tile.format, 3);
                    }
                }
            });
        }
    });
    return {};
}

render::Result<void> CpuTileStore::Blend(const BlendOp& op) {
    const auto dstIt = m_tiles.find(op.dst);
    if (dstIt == m_tiles.end()) return EvalFail(EvalErrorKind::Internal, "blend into an unknown tile");
    Tile& dst = dstIt->second;
    const Tile* acc = op.acc.kind == Operand::Kind::Tile ? Find(op.acc.tile) : nullptr;
    const Tile* src = op.source.kind == Operand::Kind::Tile ? Find(op.source.tile) : nullptr;
    const Tile* mask = op.mask.kind == Operand::Kind::Tile ? Find(op.mask.tile) : nullptr;
    for (const Tile* input : {acc, src, mask}) {
        if (input != nullptr && (input->width != dst.width || input->height != dst.height)) {
            return EvalFail(EvalErrorKind::Internal, "blend operands differ in size");
        }
    }
    if ((op.acc.kind == Operand::Kind::Tile && acc == nullptr) ||
        (op.source.kind == Operand::Kind::Tile && src == nullptr) ||
        (op.mask.kind == Operand::Kind::Tile && mask == nullptr)) {
        return EvalFail(EvalErrorKind::Internal, "blend operand tile unknown");
    }
    if (!arith::HasComposite(op.mode)) {
        return EvalFail(EvalErrorKind::UnsupportedBlendMode,
                        std::string(core::ToString(op.mode)) +
                            " has no blend kernel (a group placement)");
    }
    if (op.rawOutput && (dst.format.encoding != TexelEncoding::Float32 || dst.format.alpha ||
                         (src != nullptr && src->format.channels != dst.format.channels))) {
        return EvalFail(EvalErrorKind::Internal,
                        "a raw blend writes a 32-bit float tile of the source's channel count");
    }
    const uint32_t stored = dst.format.StoredChannels();
    arith::CompositeInput in;
    in.mode = op.mode;
    in.opacity = op.opacity;
    // A raw blend clamps as the source's format would (the channel's own read-out does).
    in.clampUnorm = op.rawOutput && src != nullptr ? src->format.IsUnorm() : dst.format.IsUnorm();
    in.effectMix = op.effectMix;
    in.coverageWeights = op.coverageWeights;
    in.emptyBackdrop = op.emptyBackdrop;
    in.fusedReadout = op.fusedReadout;
    in.channels = dst.format.channels;
    auto load = [](const Tile& tile, size_t texel, std::array<float, 4>& out) {
        const uint32_t planes = tile.format.StoredChannels();
        const uint32_t* values = &tile.values[texel * planes];
        for (uint32_t c = 0; c < tile.format.channels; ++c) {
            out[c] = OperandOf(values[c], tile.format, c);
        }
        for (uint32_t c = tile.format.channels; c < 3; ++c) out[c] = 0.0f;
        out[3] = tile.format.alpha ? OperandOf(values[3], tile.format, 3) : 1.0f;
    };
    // Where a masked source holds no value, the accumulator of the same format as it is stored. A partly
    // covered float colour is the exception: its product with the coverage, divided by it, is rounded
    // once more. Under a coverage of 0 the colour only reaches the next blend as its mode's result times
    // 0, which a NaN survives: a float tile holds the flat normal there, which no mode turns into one.
    const bool sameFormat = acc != nullptr && acc->format == dst.format;
    const uint32_t full = StoreValue(1.0f, dst.format, 3);
    const bool transparent = acc == nullptr && op.acc.value[3] == 0.0f && dst.format.alpha;
    std::array<uint32_t, 4> uncovered{};
    if (!dst.format.IsUnorm() && dst.format.channels == 3) {
        const std::array<float, 3> flat{0.5f, 0.5f, 1.0f};
        for (uint32_t c = 0; c < 3; ++c) uncovered[c] = StoreValue(flat[c], dst.format, c);
    }
    const auto kept = [&](size_t texel) {
        const uint32_t* const from = sameFormat ? &acc->values[texel * stored] : nullptr;
        if (transparent || (from != nullptr && dst.format.alpha && from[3] == 0)) {
            std::copy_n(uncovered.begin(), stored, &dst.values[texel * stored]);
            return true;
        }
        if (from == nullptr || (dst.format.alpha && !dst.format.IsUnorm() && from[3] != full)) return false;
        std::copy_n(from, stored, &dst.values[texel * stored]);
        return true;
    };
    const auto blend = [&, operands = in](size_t first, size_t last) {
        arith::CompositeInput in = operands;  // each range its own operands
        for (size_t texel = first; texel < last; ++texel) {
            const bool empty = op.maskedSource && mask != nullptr &&
                               OperandOf(mask->values[texel * mask->format.StoredChannels()], mask->format, 0) == 0.0f;
            if (empty && kept(texel)) continue;
            if (acc != nullptr) load(*acc, texel, in.acc);
            else in.acc = op.acc.value;
            in.mode = empty && op.mode != core::BlendingMode::PassThrough ? core::BlendingMode::Normal : op.mode;
            if (empty) in.src = {0.0f, 0.0f, 0.0f, 0.0f};
            else if (src != nullptr) load(*src, texel, in.src);
            else in.src = op.source.value;
            if (op.sourceHalfTowardZero) {
                for (int c = 0; c < in.channels; ++c) {
                    const size_t i = static_cast<size_t>(c);
                    in.src[i] = arith::HalfToFloat(arith::HalfTowardZero(in.src[i]));
                }
            }
            if (mask != nullptr) {
                const uint32_t* values = &mask->values[texel * mask->format.StoredChannels()];
                in.mask = OperandOf(values[0], mask->format, 0);
            } else {
                in.mask = op.mask.value[0];
            }
            const std::array<float, 4> out = arith::Composite(in);
            uint32_t* values = &dst.values[texel * stored];
            for (uint32_t c = 0; c < dst.format.channels; ++c) {
                values[c] = StoreValue(out[c], dst.format, c);
            }
            if (stored == 4) {
                for (uint32_t c = dst.format.channels; c < 3; ++c) values[c] = 0;
                values[3] = dst.format.alpha ? StoreValue(out[3], dst.format, 3)
                                             : StoreValue(1.0f, dst.format, 3);
            }
        }
    };
    ForEachRange(dst.height, [&](size_t first, size_t last) {
        for (size_t y = first; y < last; ++y) {
            ForEachRun(op.area.get(), dst.width, static_cast<uint32_t>(y),
                       [&](uint32_t from, uint32_t to) { blend(y * dst.width + from, y * dst.width + to); });
        }
    });
    return {};
}

render::Result<void> CpuTileStore::Levels(const LevelsOp& op) {
    const auto dstIt = m_tiles.find(op.dst);
    const Tile* src = Find(op.src);
    if (dstIt == m_tiles.end() || src == nullptr) {
        return EvalFail(EvalErrorKind::Internal, "levels into or from an unknown tile");
    }
    Tile& dst = dstIt->second;
    if (src->width != dst.width || src->height != dst.height || !(src->format == dst.format)) {
        return EvalFail(EvalErrorKind::Internal, "levels operands differ in size or format");
    }
    const uint32_t stored = dst.format.StoredChannels();
    const auto levels = [&](size_t first, size_t last) {
        for (size_t texel = first; texel < last; ++texel) {
            const uint32_t* in = &src->values[texel * stored];
            uint32_t* out = &dst.values[texel * stored];
            for (uint32_t c = 0; c < stored; ++c) {
                if (c < dst.format.channels) {
                    const float v = OperandOf(in[c], dst.format, c);
                    out[c] = StoreValue(arith::Levels(v, op.components[c]), dst.format, c);
                } else {
                    out[c] = in[c];
                }
            }
        }
    };
    ForEachRange(dst.height, [&](size_t first, size_t last) {
        for (size_t y = first; y < last; ++y) {
            ForEachRun(op.area.get(), dst.width, static_cast<uint32_t>(y),
                       [&](uint32_t from, uint32_t to) { levels(y * dst.width + from, y * dst.width + to); });
        }
    });
    return {};
}

std::shared_ptr<const TileArea> CpuTileStore::AreaOf(TileHandle handle, const std::shared_ptr<const TileArea>& within) {
    const Tile* mask = Find(handle);
    if (mask == nullptr) return within;  // the operation that reads it reports the unknown tile
    const uint32_t stored = mask->format.StoredChannels();
    auto area = std::make_shared<TileArea>(mask->width, mask->height);
    ForEachRange(mask->height, [&](size_t first, size_t last) {
        for (auto y = static_cast<uint32_t>(first); y < last; ++y) {
            uint64_t* const row = area->Row(y);
            ForEachRun(within.get(), mask->width, y, [&](uint32_t from, uint32_t to) {
                const uint32_t* value = &mask->values[(size_t{y} * mask->width + from) * stored];
                for (uint32_t x = from; x < to; ++x, value += stored) {
                    if (OperandOf(*value, mask->format, 0) != 0.0f) row[x / 64] |= uint64_t{1} << (x % 64);
                }
            });
        }
    });
    const size_t count = area->Count();
    if (count == (within ? within->Count() : size_t{mask->width} * mask->height)) return within;
    return area;
}

render::Result<void> CpuTileStore::VirtualNormal(const VirtualNormalOp& op) {
    const auto dstIt = m_tiles.find(op.dst);
    if (dstIt == m_tiles.end()) return EvalFail(EvalErrorKind::Internal, "virtual normal into an unknown tile");
    Tile& dst = dstIt->second;
    if (dst.format.encoding != TexelEncoding::Float32 || dst.format.channels != 3 || dst.format.alpha) {
        return EvalFail(EvalErrorKind::Internal, "a virtual normal tile is a three-channel 32-bit float tile");
    }
    std::array<const Tile*, 9> heights{};
    const bool heightTiles = op.height[4] != kNoTile;
    for (size_t i = 0; i < heights.size(); ++i) {
        if (!heightTiles) continue;
        heights[i] = Find(op.height[i]);
        if (heights[i] == nullptr || heights[i]->width != dst.width || heights[i]->height != dst.height ||
            heights[i]->format.encoding != TexelEncoding::Float32 || heights[i]->format.channels != 1) {
            return EvalFail(EvalErrorKind::Internal, "virtual normal height tiles: grey 32-bit float of the tile's size");
        }
    }
    const Tile* normal = op.normal.kind == Operand::Kind::Tile ? Find(op.normal.tile) : nullptr;
    if (op.normal.kind == Operand::Kind::Tile &&
        (normal == nullptr || normal->width != dst.width || normal->height != dst.height ||
         normal->format.channels != 3 || !normal->format.alpha || normal->format.srgb)) {
        return EvalFail(EvalErrorKind::Internal,
                        "virtual normal channel tile: a colour tile with coverage of the tile's size");
    }
    const Tile* mesh = op.mesh.kind == Operand::Kind::Tile ? Find(op.mesh.tile) : nullptr;
    if (op.mesh.kind == Operand::Kind::Tile &&
        (mesh == nullptr || mesh->width != dst.width || mesh->height != dst.height ||
         mesh->format.encoding != TexelEncoding::Float32 || mesh->format.channels != 3)) {
        return EvalFail(EvalErrorKind::Internal, "virtual normal mesh tile: three-channel 32-bit float of the tile's size");
    }
    const int width = static_cast<int>(dst.width);
    const int height = static_cast<int>(dst.height);
    // The height at (x + dx, y + dy), read from the neighbouring tile across a tile edge.
    auto at = [&](int x, int y) -> float {
        if (!heightTiles) return op.heightConstant;
        const int ox = x < 0 ? -1 : (x >= width ? 1 : 0);
        const int oy = y < 0 ? -1 : (y >= height ? 1 : 0);
        const Tile& tile = *heights[static_cast<size_t>((oy + 1) * 3 + ox + 1)];
        const int lx = x - ox * width;
        const int ly = y - oy * height;
        return std::bit_cast<float>(tile.values[static_cast<size_t>(ly) * dst.width + static_cast<size_t>(lx)]);
    };
    const uint32_t stored = dst.format.StoredChannels();
    ForEachRange(static_cast<size_t>(height), [&](size_t first, size_t last) {
        for (auto y = static_cast<int>(first); y < static_cast<int>(last); ++y) {
            for (int x = 0; x < width; ++x) {
                HeightNeighbourhood h{};
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) h[static_cast<size_t>((dy + 1) * 3 + dx + 1)] = at(x + dx, y + dy);
                }
                const size_t texel = static_cast<size_t>(y) * dst.width + static_cast<size_t>(x);
                NormalInputs inputs;
                inputs.channel = {op.normal.value[0], op.normal.value[1], op.normal.value[2]};
                inputs.coverage = op.normal.value[3];
                if (normal != nullptr) {
                    const uint32_t* values = &normal->values[texel * normal->format.StoredChannels()];
                    for (uint32_t c = 0; c < 3; ++c) inputs.channel[c] = OperandOf(values[c], normal->format, c);
                    inputs.coverage = OperandOf(values[3], normal->format, 3);
                }
                inputs.hasMesh = mesh != nullptr;
                inputs.meshDirectX = op.meshDirectX;
                if (mesh != nullptr) {
                    const uint32_t* values = &mesh->values[texel * mesh->format.StoredChannels()];
                    for (uint32_t c = 0; c < 3; ++c) inputs.mesh[c] = std::bit_cast<float>(values[c]);
                }
                const std::array<float, 3> e =
                    VirtualNormalTexel(HeightVector(op.method, h, op.z), inputs, op.convention, op.component);
                uint32_t* out = &dst.values[texel * stored];
                for (uint32_t c = 0; c < 3; ++c) out[c] = std::bit_cast<uint32_t>(arith::Float32Store(e[c]));
                out[3] = std::bit_cast<uint32_t>(1.0f);
            }
        }
    });
    return {};
}

render::Result<TileImage> CpuTileStore::Read(TileHandle handle) {
    const Tile* tile = Find(handle);
    if (tile == nullptr) return EvalFail(EvalErrorKind::Internal, "read of an unknown tile");
    TileImage image;
    image.format = tile->format;
    image.width = tile->width;
    image.height = tile->height;
    const uint32_t stored = tile->format.StoredChannels();
    const uint32_t bytesPerChannel = tile->format.BytesPerChannel();
    image.texels.resize(size_t{tile->width} * tile->height * tile->format.channels * bytesPerChannel);
    ForEachRange(size_t{tile->width} * tile->height, [&](size_t first, size_t last) {
        std::byte* out = image.texels.data() + first * tile->format.channels * bytesPerChannel;
        for (size_t texel = first; texel < last; ++texel) {
            const uint32_t* values = &tile->values[texel * stored];
            for (uint32_t c = 0; c < tile->format.channels; ++c) {
                uint32_t bits = values[c];
                if (tile->format.encoding == TexelEncoding::Float16) {
                    bits = arith::HalfTowardZero(std::bit_cast<float>(bits));
                }
                std::memcpy(out, &bits, bytesPerChannel);
                out += bytesPerChannel;
            }
        }
    });
    return image;
}

}  // namespace uzp::evaluator
