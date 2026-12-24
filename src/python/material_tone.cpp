#include "python/material_tone.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "export/png_writer.h"
#include "mesh/mask_image.h"

namespace uzp::python {

namespace {

constexpr size_t kCodes = 65536;
double ValueOf(size_t code) { return static_cast<double>(code) / (kCodes - 1); }

/// IEC 61966-2-1.
double Linear(double x) { return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4); }
double Encoded(double x) { return x <= 0.0031308 ? x * 12.92 : 1.055 * std::pow(x, 1.0 / 2.4) - 0.055; }

/// How many texels of one channel have each code.
using Counts = std::vector<size_t>;

double Average(const Counts& counts, const std::function<double(double)>& value) {
    double sum = 0.0;
    size_t texels = 0;
    for (size_t code = 0; code < kCodes; ++code) {
        if (counts[code] == 0) continue;
        sum += static_cast<double>(counts[code]) * value(ValueOf(code));
        texels += counts[code];
    }
    return texels == 0 ? 0.0 : sum / static_cast<double>(texels);
}

/// `png` with each colour channel `c` changed by the function `change(c, its counts)` gives, values from 0 to 1.
std::string Changed(std::string_view png, const std::function<std::function<double(double)>(size_t, const Counts&)>& change) {
    const mesh::ImageRgba16 image = mesh::DecodePng(png);
    const size_t colours = image.color_type == 0 || image.color_type == 4 ? 1 : 3;
    const bool alpha = image.color_type == 4 || image.color_type == 6;
    const size_t texels = size_t{image.width} * image.height;
    const size_t channels = colours + (alpha ? 1 : 0);
    exporter::PngImage out{image.width, image.height, static_cast<uint32_t>(channels), 16, std::vector<uint16_t>(texels * channels)};
    for (size_t c = 0; c < colours; ++c) {
        Counts counts(kCodes);
        for (size_t t = 0; t < texels; ++t) ++counts[image.rgba[4 * t + c]];
        const std::function<double(double)> of = change(c, counts);
        std::vector<uint16_t> table(kCodes);
        for (size_t code = 0; code < kCodes; ++code) {
            if (counts[code] != 0) table[code] = static_cast<uint16_t>(std::lround(std::clamp(of(ValueOf(code)), 0.0, 1.0) * (kCodes - 1)));
        }
        for (size_t t = 0; t < texels; ++t) out.samples[t * channels + c] = table[image.rgba[4 * t + c]];
    }
    for (size_t t = 0; alpha && t < texels; ++t) out.samples[t * channels + colours] = image.rgba[4 * t + 3];
    return exporter::EncodePng(out);
}

}  // namespace

std::string TonedColour(std::string_view png, const std::optional<Rgb>& mean, double detail) {
    return Changed(png, [&](size_t c, const Counts& counts) -> std::function<double(double)> {
        const double own = Average(counts, Linear);
        const double wanted = mean ? Linear((*mean)[c]) : own;
        if (own <= 0.0) return [wanted](double) { return Encoded(wanted); };  // a black channel has no detail to keep
        const auto ratio = [own, detail](double x) { return std::pow(Linear(x) / own, detail); };
        const double gain = wanted / Average(counts, ratio);
        return [gain, ratio](double x) { return Encoded(std::min(gain * ratio(x), 1.0)); };
    });
}

std::string TonedValues(std::string_view png, std::optional<double> mean, double detail) {
    return Changed(png, [&](size_t, const Counts& counts) -> std::function<double(double)> {
        const double own = Average(counts, [](double x) { return x; });
        return [own, detail, wanted = mean.value_or(own)](double x) { return wanted + (x - own) * detail; };
    });
}

}  // namespace uzp::python
