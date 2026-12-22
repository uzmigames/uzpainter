#include "evaluator/production_effects.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "evaluator/error.h"
#include "evaluator/parallel.h"

namespace uzp::evaluator {

namespace {

/// The reference generator's parameters, by the names, defaults and ranges its panel lists
/// (docs/analysis/proc-generator-families/01-parameter-discovery.md): the map's four, then the result's.
constexpr std::array<OwnParameter, 8> kOcclusionParameters{{{"ao_balance", 0.5, 1.0, false},
                                                            {"ao_blur", 0.0, 16.0, false},
                                                            {"ao_contrast", 0.0, 1.0, false},
                                                            {"ao_invert", 0.0, 1.0, true},
                                                            {"global_balance", 0.5, 1.0, false},
                                                            {"global_blur", 0.0, 16.0, false},
                                                            {"global_contrast", 0.0, 1.0, false},
                                                            {"global_invert", 0.0, 1.0, true}}};
/// The same of the reference filter (docs/analysis/proc-filter-families/01-parameter-discovery.md), less its
/// wrap switch: this Blur always wraps.
constexpr std::array<OwnParameter, 1> kBlurParameters{{{"intensity", 0.5, 16.0, false}}};

constexpr std::array<OwnEffect, 2> kEffects{
    {{kProductionGeneratorFamily, "ambient-occlusion", "Ambient Occlusion", kOcclusionParameters},
     {kProductionFilterFamily, "blur", "Blur", kBlurParameters}}};

/// One sigma of the Blur at intensity 1, as a part of the sheet's side.
constexpr double kBlurUnit = 1.0 / 512.0;

std::optional<double> NumberOf(const core::json::Value& value, bool integer) {
    if (const auto* whole = std::get_if<std::int64_t>(&value.data)) return static_cast<double>(*whole);
    const auto* number = std::get_if<double>(&value.data);
    return number != nullptr && !integer ? std::optional(*number) : std::nullopt;
}

/// The weights of a Gaussian of `sigma` texels at the distances 0, 1, ... up to 3 sigma, whose sum
/// over both sides is 1.
std::vector<double> Kernel(double sigma) {
    std::vector<double> kernel(static_cast<size_t>(std::ceil(3.0 * sigma)) + 1);
    double sum = 0.0;
    for (size_t k = 0; k < kernel.size(); ++k) {
        const auto distance = static_cast<double>(k);
        kernel[k] = std::exp(-0.5 * distance * distance / (sigma * sigma));
        sum += k == 0 ? kernel[k] : 2.0 * kernel[k];
    }
    for (double& weight : kernel) weight /= sum;
    return kernel;
}

/// `values` through `kernel` along the rows of the sheet, which repeats.
std::vector<float> AlongRows(const std::vector<float>& values, size_t width, size_t height,
                             const std::vector<double>& kernel) {
    std::vector<float> out(values.size());
    const size_t radius = kernel.size() - 1;
    ForEachRange(height, [&](size_t first, size_t last) {
        std::vector<float> row(width + 2 * radius);
        std::vector<double> sum(width);
        for (size_t y = first; y < last; ++y) {
            const float* line = &values[y * width];
            for (size_t x = 0; x < row.size(); ++x) row[x] = line[(x + width * (radius / width + 1) - radius) % width];
            for (size_t x = 0; x < width; ++x) sum[x] = kernel[0] * row[x + radius];
            for (size_t k = 1; k <= radius; ++k) {
                const double weight = kernel[k];
                const float* before = &row[radius - k];
                const float* after = &row[radius + k];
                for (size_t x = 0; x < width; ++x) sum[x] += weight * (static_cast<double>(before[x]) + after[x]);
            }
            for (size_t x = 0; x < width; ++x) out[y * width + x] = static_cast<float>(sum[x]);
        }
    });
    return out;
}

/// The same along the columns.
std::vector<float> AlongColumns(const std::vector<float>& values, size_t width, size_t height,
                                const std::vector<double>& kernel) {
    std::vector<float> out(values.size());
    const size_t radius = kernel.size() - 1;
    ForEachRange(height, [&](size_t first, size_t last) {
        std::vector<double> sum(width);
        for (size_t y = first; y < last; ++y) {
            const float* line = &values[y * width];
            for (size_t x = 0; x < width; ++x) sum[x] = kernel[0] * line[x];
            for (size_t k = 1; k <= radius; ++k) {
                const double weight = kernel[k];
                const float* before = &values[(y + height * (k / height + 1) - k) % height * width];
                const float* after = &values[(y + k) % height * width];
                for (size_t x = 0; x < width; ++x) sum[x] += weight * (static_cast<double>(before[x]) + after[x]);
            }
            for (size_t x = 0; x < width; ++x) out[y * width + x] = static_cast<float>(sum[x]);
        }
    });
    return out;
}

/// 1 - v, taken on the 16-bit code when `v` is one.
float Inverted(float v) {
    const float code = std::round(v * 65535.0f);
    return code / 65535.0f == v ? (65535.0f - code) / 65535.0f : 1.0f - v;
}

template <typename Rule>
void Each(std::vector<float>& values, const Rule& rule) {
    ForEachRange(values.size(), [&](size_t first, size_t last) {
        for (size_t t = first; t < last; ++t) values[t] = rule(values[t]);
    });
}

}  // namespace

std::span<const OwnEffect> OwnEffects() { return kEffects; }

const OwnEffect* OwnEffectOf(std::string_view asset) {
    for (const OwnEffect& effect : kEffects) {
        if (asset == "uzasset://" + std::string(effect.family) + "/" + std::string(effect.id) + "@1") return &effect;
    }
    return nullptr;
}

render::Result<std::vector<double>> ReadOwnParameters(const OwnEffect& effect, const core::json::Object& params,
                                                      core::Id node) {
    std::vector<double> out;
    for (const OwnParameter& parameter : effect.parameters) out.push_back(parameter.value);
    for (const auto& [name, value] : params) {
        const auto known = std::find_if(effect.parameters.begin(), effect.parameters.end(),
                                        [&](const OwnParameter& p) { return p.name == name; });
        const std::string what = std::string(effect.replaces) + ": ";
        if (known == effect.parameters.end()) {
            return EvalFail(EvalErrorKind::InvalidArgument, what + "unknown parameter " + name, node);
        }
        const std::optional<double> number = NumberOf(value, known->integer);
        if (!number || !(*number >= 0.0 && *number <= known->most)) {
            return EvalFail(EvalErrorKind::InvalidArgument,
                            what + name + " is " + (known->integer ? "0 or 1" : "a number in [0, " +
                                std::to_string(static_cast<int>(known->most)) + "]"),
                            node);
        }
        out[static_cast<size_t>(known - effect.parameters.begin())] = *number;
    }
    return out;
}

std::vector<float> OwnBlur(std::vector<float> values, uint32_t width, uint32_t height, double intensity) {
    if (!(intensity > 0.0)) return values;
    values = AlongRows(values, width, height, Kernel(intensity * kBlurUnit * width));
    return AlongColumns(values, width, height, Kernel(intensity * kBlurUnit * height));
}

std::vector<float> OwnOcclusion(std::vector<float> occlusion, uint32_t width, uint32_t height,
                                std::span<const double> parameters) {
    Each(occlusion, [](float v) { return v >= 0.0f ? std::min(v, 1.0f) : 0.0f; });
    // The map's balance, blur, contrast and invert, then the result's.
    for (size_t stage = 0; stage < 2; ++stage) {
        const double balance = parameters[stage * 4];
        const double contrast = parameters[stage * 4 + 2];
        if (parameters[stage * 4 + 3] != 0.0) Each(occlusion, Inverted);
        if (balance != 0.5 || contrast != 0.0) {
            const auto shift = static_cast<float>(2.0 * balance - 1.5);
            const auto band = static_cast<float>(std::max(1.0 - contrast, 1.0 / 256.0));
            Each(occlusion, [&](float v) { return std::clamp((v + shift) / band + 0.5f, 0.0f, 1.0f); });
        }
        occlusion = OwnBlur(std::move(occlusion), width, height, parameters[stage * 4 + 1]);
    }
    // The model of generator/occlusion@2: the value leaves as 1 - (1 - v).
    Each(occlusion, [](float v) { return 1.0f - (1.0f - v); });
    return occlusion;
}

}  // namespace uzp::evaluator
