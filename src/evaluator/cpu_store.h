#pragma once

// The CPU tile store: the compositor's operations in plain C++ through arith.h. It is the
// reference the GPU store must equal bit for bit (tests/evaluator/), and the evaluation path on
// a machine without a GPU (hosted CI, `UZP_NO_GPU=1`). Each operation computes its texels on every
// hardware thread, in contiguous ranges under the caller's floating-point control state; every
// texel is the single-threaded result bit for bit (decision 246).

#include "evaluator/texture_unit.h"
#include "evaluator/tile_store.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace uzp::evaluator {

class CpuTileStore final : public ITileStore {
public:
    [[nodiscard]] render::Result<ExecutionIdentity> Execution() const override { return ExecutionIdentity{}; }
    render::Result<TileHandle> Allocate(const TileFormat& format, uint32_t width,
                                        uint32_t height) override;
    void Release(TileHandle tile) override;
    render::Result<void> Upload(TileHandle tile, const DecodedImage& image, uint32_t x0,
                                uint32_t y0) override;
    render::Result<void> Project(const ProjectOp& op) override;
    render::Result<void> Blend(const BlendOp& op) override;
    render::Result<void> Levels(const LevelsOp& op) override;
    render::Result<void> VirtualNormal(const VirtualNormalOp& op) override;
    std::shared_ptr<const TileArea> AreaOf(TileHandle mask, const std::shared_ptr<const TileArea>& within) override;
    render::Result<void> Flush() override { return {}; }
    render::Result<TileImage> Read(TileHandle tile) override;
    [[nodiscard]] uint64_t AllocatedBytes() const override { return m_bytes; }

    [[nodiscard]] size_t TileCount() const { return m_tiles.size(); }

private:
    /// A tile: `StoredChannels()` values per texel, each a UNORM code, or the bits of the
    /// float32 value of a float texel (16-bit floats hold the value of the stored half).
    struct Tile {
        TileFormat format;
        uint32_t width = 0;
        uint32_t height = 0;
        std::vector<uint32_t> values;
    };

    const Tile* Find(TileHandle tile) const;

    std::unordered_map<TileHandle, Tile> m_tiles;
    /// A minified bitmap's mip chain (projection_uv.h `BitmapChain`) and when it was last read.
    struct KeptChain {
        tu::Chain chain;
        uint64_t read = 0;
    };
    /// The chain of `op`'s bitmap, made on its first use. The least recently read ones are dropped above a
    /// bound: a set of one tile reads most of them once, one of several tiles reads each again on every tile.
    const tu::Chain& ChainOf(const ProjectOp& op);
    std::unordered_map<std::string, KeptChain> m_chains;  ///< By image key.
    uint64_t m_chainBytes = 0;
    uint64_t m_chainReads = 0;
    TileHandle m_next = 1;
    uint64_t m_bytes = 0;
    /// Buffers of released tiles for the next ones: the first write to new memory costs as much as a
    /// blend. A new tile's values are undefined until an operation writes them, every one or those of its area.
    std::vector<std::vector<uint32_t>> m_free;
};

/// The operand of a stored plane value of `format` (plane 3 is the coverage, linear).
[[nodiscard]] float OperandOf(uint32_t stored, const TileFormat& format, uint32_t plane);
/// The stored plane value of a composite result (plane 3 is the coverage, linear; through
/// binary16 first when `format.halfCoverage`).
[[nodiscard]] uint32_t StoreValue(float value, const TileFormat& format, uint32_t plane);

}  // namespace uzp::evaluator
