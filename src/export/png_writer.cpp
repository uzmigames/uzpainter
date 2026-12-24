#include "export/png_writer.h"

#include "evaluator/parallel.h"
#include "uzp_core/manifest/sha256.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string_view>

namespace uzp::exporter {

namespace {

constexpr std::string_view kSignature{"\x89PNG\r\n\x1a\n", 8};
/// pHYs: 2835 pixels per metre (72 per inch) on both axes, unit metre.
constexpr uint32_t kPixelsPerMetre = 2835;
/// The IDAT payload size; the last chunk holds the rest.
constexpr size_t kIdatSize = 8192;

/// The IHDR colour type per channel count: grey, grey and alpha, RGB, RGBA.
constexpr std::array<char, 5> kColourType{0, 0, 4, 2, 6};

enum Filter : uint8_t { kNone = 0, kSub = 1, kUp = 2, kAverage = 3, kPaeth = 4 };

void PutU32(std::string& out, uint32_t v) {
    out.push_back(static_cast<char>(v >> 24));
    out.push_back(static_cast<char>((v >> 16) & 0xFF));
    out.push_back(static_cast<char>((v >> 8) & 0xFF));
    out.push_back(static_cast<char>(v & 0xFF));
}

void PutChunk(std::string& out, std::string_view type, std::string_view data) {
    PutU32(out, static_cast<uint32_t>(data.size()));
    const size_t start = out.size();
    out.append(type);
    out.append(data);
    uLong crc = crc32(0L, Z_NULL, 0);
    const auto* bytes = reinterpret_cast<const Bytef*>(out.data() + start);
    crc = crc32(crc, bytes, static_cast<uInt>(out.size() - start));
    PutU32(out, static_cast<uint32_t>(crc));
}

/// The cost of a filtered byte: its distance from zero as a signed byte.
uint32_t Cost(uint8_t v) { return v < 128 ? v : 256u - v; }

uint8_t Paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return static_cast<uint8_t>(a);
    if (pb <= pc) return static_cast<uint8_t>(b);
    return static_cast<uint8_t>(c);
}

/// Writes to `out` the filter byte and the filtered `row` (above: the previous raw row, zero for the first):
/// the filter among `filters` (in increasing filter type) whose filtered bytes cost least, ties to
/// the earlier.
void FilterRow(const uint8_t* row, const uint8_t* above, size_t stride, size_t bpp, std::span<const Filter> filters,
               std::array<std::vector<uint8_t>, 5>& scratch, uint8_t* out) {
    Filter best = filters.front();
    uint64_t bestCost = std::numeric_limits<uint64_t>::max();
    for (const Filter filter : filters) {
        std::vector<uint8_t>& filtered = scratch[filter];
        uint64_t cost = 0;
        for (size_t i = 0; i < stride; ++i) {
            const int a = i >= bpp ? row[i - bpp] : 0;
            const int b = above[i];
            const int c = i >= bpp ? above[i - bpp] : 0;
            int predictor = 0;
            switch (filter) {
                case kNone: predictor = 0; break;
                case kSub: predictor = a; break;
                case kUp: predictor = b; break;
                case kAverage: predictor = (a + b) >> 1; break;
                case kPaeth: predictor = Paeth(a, b, c); break;
            }
            filtered[i] = static_cast<uint8_t>(row[i] - predictor);
            cost += Cost(filtered[i]);
        }
        if (cost < bestCost) {
            best = filter;
            bestCost = cost;
        }
    }
    *out = best;
    std::copy_n(scratch[best].begin(), stride, out + 1);
}

/// One zlib stream of `data` (level 6, window bits 15, memory level 8, `strategy`).
std::string Deflate(const std::vector<uint8_t>& data, int strategy) {
    z_stream zs{};
    if (deflateInit2(&zs, 6, Z_DEFLATED, 15, 8, strategy) != Z_OK) {
        throw std::runtime_error("png: deflateInit2 failed");
    }
    std::string out;
    std::array<unsigned char, 1 << 16> buffer{};
    size_t offset = 0;
    int status = Z_OK;
    while (status != Z_STREAM_END) {
        if (zs.avail_in == 0 && offset < data.size()) {
            const size_t n = std::min<size_t>(data.size() - offset, std::numeric_limits<uInt>::max() / 2);
            zs.next_in = const_cast<Bytef*>(data.data() + offset);
            zs.avail_in = static_cast<uInt>(n);
            offset += n;
        }
        zs.next_out = buffer.data();
        zs.avail_out = static_cast<uInt>(buffer.size());
        status = deflate(&zs, offset == data.size() ? Z_FINISH : Z_NO_FLUSH);
        if (status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR) {
            deflateEnd(&zs);
            throw std::runtime_error("png: deflate failed");
        }
        out.append(reinterpret_cast<const char*>(buffer.data()), buffer.size() - zs.avail_out);
    }
    deflateEnd(&zs);
    return out;
}

/// One zlib stream of `data` as `Deflate`'s, whose blocks are compressed apart, each after the last 32 KiB
/// of the one before it.
std::string DeflateBlocks(const std::vector<uint8_t>& data, int strategy) {
    constexpr size_t kBlock = size_t{1} << 20, kWindow = size_t{1} << 15;
    struct Block {
        std::string bytes;
        uLong adler = 0;
        size_t size = 0;
    };
    std::vector<Block> blocks(std::max<size_t>(1, (data.size() + kBlock - 1) / kBlock));
    evaluator::ForEachRange(blocks.size(), [&](size_t first, size_t last) {
        for (size_t b = first; b < last; ++b) {
            const size_t begin = b * kBlock;
            Block& block = blocks[b];
            block.size = std::min(kBlock, data.size() - begin);
            block.adler = adler32(adler32(0L, Z_NULL, 0), data.data() + begin, static_cast<uInt>(block.size));
            z_stream zs{};
            if (deflateInit2(&zs, 6, Z_DEFLATED, -15, 8, strategy) != Z_OK) throw std::runtime_error("png: deflateInit2 failed");
            const size_t window = std::min(begin, kWindow);
            if (window > 0) deflateSetDictionary(&zs, data.data() + begin - window, static_cast<uInt>(window));
            // A flush adds an empty stored block to what `deflateBound` counts.
            block.bytes.resize(deflateBound(&zs, static_cast<uLong>(block.size)) + 16);
            zs.next_in = const_cast<Bytef*>(data.data() + begin);
            zs.avail_in = static_cast<uInt>(block.size);
            zs.next_out = reinterpret_cast<Bytef*>(block.bytes.data());
            zs.avail_out = static_cast<uInt>(block.bytes.size());
            const bool end = b + 1 == blocks.size();
            const int status = deflate(&zs, end ? Z_FINISH : Z_SYNC_FLUSH);
            const bool whole = zs.avail_in == 0 && status == (end ? Z_STREAM_END : Z_OK) && zs.avail_out > 0;
            block.bytes.resize(block.bytes.size() - zs.avail_out);
            deflateEnd(&zs);
            if (!whole) throw std::runtime_error("png: deflate failed");
        }
    });
    std::string out("\x78\x9C", 2);
    uLong adler = adler32(0L, Z_NULL, 0);
    for (const Block& block : blocks) {
        out += block.bytes;
        adler = adler32_combine(adler, block.adler, static_cast<z_off_t>(block.size));
    }
    PutU32(out, static_cast<uint32_t>(adler));
    return out;
}

/// A file `EncodePngKept` made, with the layout and the hash of the image it was made from.
struct KeptFile {
    std::array<uint32_t, 4> layout;
    std::string samples;
    std::shared_ptr<const std::string> file;
};

constexpr size_t kKeptBytes = size_t{256} << 20;
std::mutex g_keptMutex;
std::deque<KeptFile> g_kept;  // the newest first

std::array<uint32_t, 4> LayoutOf(const PngImage& image) {
    return {image.width, image.height, image.channels, image.bitDepth};
}

std::string HashSamples(const PngImage& image) {
    return core::Sha256Hex(std::string_view(reinterpret_cast<const char*>(image.samples.data()),
                                            image.samples.size() * sizeof(uint16_t)));
}

/// The kept file of `image`, or null. The image is hashed only when a file of its layout is kept.
std::shared_ptr<const std::string> FindKept(const PngImage& image) {
    const std::array<uint32_t, 4> layout = LayoutOf(image);
    {
        std::lock_guard lock(g_keptMutex);
        if (std::none_of(g_kept.begin(), g_kept.end(), [&](const KeptFile& k) { return k.layout == layout; })) return nullptr;
    }
    const std::string samples = HashSamples(image);
    std::lock_guard lock(g_keptMutex);
    for (const KeptFile& kept : g_kept) {
        if (kept.layout == layout && kept.samples == samples) return kept.file;
    }
    return nullptr;
}

std::string Encode(const PngImage& image, bool in_blocks = false) {
    if (image.width == 0 || image.height == 0) throw std::invalid_argument("png: empty image");
    if (image.channels < 1 || image.channels > 4) {
        throw std::invalid_argument("png: only grey, grey and alpha, RGB and RGBA are written");
    }
    if (image.bitDepth != 8 && image.bitDepth != 16) {
        throw std::invalid_argument("png: only 8 and 16 bits per sample are written");
    }
    if (image.channels == 2 && image.bitDepth == 8) {
        throw std::invalid_argument("png: 8-bit grey and alpha has no recording (decision 103)");
    }
    const size_t samplesPerRow = size_t{image.width} * image.channels;
    if (image.samples.size() != samplesPerRow * image.height) {
        throw std::invalid_argument("png: the sample count does not match the image size");
    }
    const size_t bytesPerSample = image.bitDepth / 8;
    const size_t bpp = size_t{image.channels} * bytesPerSample;
    const size_t stride = samplesPerRow * bytesPerSample;
    // 8-bit grey: all five filters and the default strategy; every other layout: None, Sub and
    // Paeth with Z_FILTERED (decision 103).
    const bool grey8 = image.channels == 1 && image.bitDepth == 8;
    static constexpr std::array<Filter, 5> kAllFilters{kNone, kSub, kUp, kAverage, kPaeth};
    static constexpr std::array<Filter, 3> kThreeFilters{kNone, kSub, kPaeth};
    const std::span<const Filter> filters =
        grey8 ? std::span<const Filter>(kAllFilters) : std::span<const Filter>(kThreeFilters);
    const auto rawRow = [&](size_t y, std::vector<uint8_t>& raw) {
        const uint16_t* samples = image.samples.data() + y * samplesPerRow;
        for (size_t i = 0; i < samplesPerRow; ++i) {
            if (image.bitDepth == 8) {
                if (samples[i] > 0xFF) throw std::invalid_argument("png: an 8-bit sample above 255");
                raw[i] = static_cast<uint8_t>(samples[i]);
            } else {
                raw[2 * i] = static_cast<uint8_t>(samples[i] >> 8);
                raw[2 * i + 1] = static_cast<uint8_t>(samples[i] & 0xFF);
            }
        }
    };
    std::vector<uint8_t> filtered((stride + 1) * image.height);
    evaluator::ForEachRange(image.height, [&](size_t first, size_t last) {
        std::array<std::vector<uint8_t>, 5> scratch;
        for (const Filter filter : filters) scratch[filter].resize(stride);
        std::vector<uint8_t> raw(stride);
        std::vector<uint8_t> above(stride, 0);
        if (first > 0) rawRow(first - 1, above);
        for (size_t y = first; y < last; ++y) {
            rawRow(y, raw);
            FilterRow(raw.data(), above.data(), stride, bpp, filters, scratch, &filtered[y * (stride + 1)]);
            std::swap(raw, above);
        }
    });
    const int strategy = grey8 ? Z_DEFAULT_STRATEGY : Z_FILTERED;
    const std::string compressed = in_blocks ? DeflateBlocks(filtered, strategy) : Deflate(filtered, strategy);

    std::string out(kSignature);
    std::string ihdr;
    PutU32(ihdr, image.width);
    PutU32(ihdr, image.height);
    ihdr.push_back(static_cast<char>(image.bitDepth));
    ihdr.push_back(kColourType[image.channels]);
    ihdr.push_back(0);                                               // deflate
    ihdr.push_back(0);                                               // adaptive filtering
    ihdr.push_back(0);                                               // not interlaced
    PutChunk(out, "IHDR", ihdr);
    std::string phys;
    PutU32(phys, kPixelsPerMetre);
    PutU32(phys, kPixelsPerMetre);
    phys.push_back(1);  // unit: metre
    PutChunk(out, "pHYs", phys);
    for (size_t offset = 0; offset < compressed.size(); offset += kIdatSize) {
        PutChunk(out, "IDAT", std::string_view(compressed).substr(offset, kIdatSize));
    }
    PutChunk(out, "IEND", {});
    return out;
}

}  // namespace

std::string EncodePng(const PngImage& image) {
    if (const std::shared_ptr<const std::string> kept = FindKept(image)) return *kept;
    return Encode(image);
}

std::string EncodePngInBlocks(const PngImage& image) { return Encode(image, true); }

std::string EncodePngKept(const PngImage& image) {
    if (const std::shared_ptr<const std::string> kept = FindKept(image)) return *kept;
    auto file = std::make_shared<const std::string>(Encode(image));
    std::string samples = HashSamples(image);
    std::lock_guard lock(g_keptMutex);
    g_kept.push_front({LayoutOf(image), std::move(samples), file});
    size_t bytes = 0;
    for (auto kept = g_kept.begin(); kept != g_kept.end(); ++kept) {
        bytes += kept->file->size();
        if (bytes > kKeptBytes) {
            g_kept.erase(kept, g_kept.end());
            break;
        }
    }
    return *file;
}

}  // namespace uzp::exporter
