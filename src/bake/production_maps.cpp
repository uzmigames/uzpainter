#include "bake/production_maps.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <vector>

#include "bake/bake_accounting.h"
#include "uzp_core/types/errors.h"

namespace uzp::bake {

using core::NotYetSupported;
using core::ValueError;
namespace json = core::json;

namespace {

constexpr const char* kDecision = "decision 434";
/// The share of the hit texels `AutoMinMax` keeps inside its bounds, and the least bound.
constexpr double kAutoShare = 0.99;
constexpr double kLeastAutoBound = 0.05;
/// |k r| is at most 4: a probe meets the surface within 2 r of the tangent plane.
constexpr double kMostCurvature = 4.0;

bool Has(const BakeRequest& request, MeshMapUsage usage) {
    return std::find(request.usages.begin(), request.usages.end(), usage) != request.usages.end();
}

bool IsHit(std::uint8_t cls) {
    return cls == static_cast<std::uint8_t>(TexelClass::StraightHit) ||
           cls == static_cast<std::uint8_t>(TexelClass::CageHit);
}

/// Sampled, and no sub-sample of it holds a baked value.
bool IsUnbaked(std::uint8_t cls) { return cls != static_cast<std::uint8_t>(TexelClass::Uncovered) && !IsHit(cls); }

std::uint16_t Code(double value) {
    return static_cast<std::uint16_t>(std::floor(std::clamp(value, 0.0, 1.0) * 65535.0 + 0.5));
}

Vec3d Plus(const Vec3d& a, const Vec3d& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3d Times(const Vec3d& a, double s) { return {a.x * s, a.y * s, a.z * s}; }

/// The mean direction of `count` unit vectors summing to `sum`; `sum` itself for one of them.
Vec3d MeanDirection(const Vec3d& sum, std::uint32_t count) {
    if (count == 1) return sum;
    const double length = std::sqrt(sum.x * sum.x + sum.y * sum.y + sum.z * sum.z);
    return length > 0.0 ? Times(sum, 1.0 / length) : Vec3d{0.0, 0.0, 1.0};
}

/// `value` in mesh units: a fraction of the bounding box's size, or centimetres over the unit scale.
float MeshUnits(const BakeRequest& request, float value, bool relative, const char* name) {
    const double units = relative ? static_cast<double>(value) * BoundingBoxSize(request)
                                  : static_cast<double>(value) / request.scale_to_internal;
    const auto out = static_cast<float>(units);
    if (!std::isfinite(out)) throw ValueError(std::string(name) + " is out of range in mesh units");
    return out;
}

/// The box a Position map is normalised by.
BoundingBox PositionBox(const BakeRequest& request) {
    if (request.position.scale == PositionNormalizationScale::FullScene) {
        if (!request.project_bounds) throw ValueError("Position over the full scene needs the project mesh's bounds");
        return *request.project_bounds;
    }
    constexpr float kMost = std::numeric_limits<float>::max();
    BoundingBox box{{kMost, kMost, kMost}, {-kMost, -kMost, -kMost}};
    for (const BakeMesh* low : request.low) {
        for (const std::uint32_t index : low->indices) {
            const Float3& p = low->positions[index];
            box.lower = {std::min(box.lower.x, p.x), std::min(box.lower.y, p.y), std::min(box.lower.z, p.z)};
            box.upper = {std::max(box.upper.x, p.x), std::max(box.upper.y, p.y), std::max(box.upper.z, p.z)};
        }
    }
    return box;
}

/// The codes of the point `p` under the normalisation of `record`.
std::array<std::uint16_t, 3> PositionCodes(const ProductionRecord& record, const Vec3d& p) {
    const std::array<double, 3> point{p.x, p.y, p.z};
    std::array<std::uint16_t, 3> codes{};
    for (std::size_t c = 0; c < 3; ++c) {
        const double extent = record.position_extent[c];
        codes[c] = Code(extent > 0.0 ? (point[c] - record.position_origin[c]) / extent : 0.5);
    }
    if (record.position.mode == PositionMode::OneAxis) codes.fill(codes[static_cast<std::size_t>(record.position.axis)]);
    return codes;
}

std::array<std::uint16_t, 3> VectorCodes(const Vec3d& n) {
    return {Code(0.5 * n.x + 0.5), Code(0.5 * n.y + 0.5), Code(0.5 * n.z + 0.5)};
}

void Put(std::vector<std::uint16_t>& map, std::size_t texel, const std::array<std::uint16_t, 3>& codes) {
    std::copy(codes.begin(), codes.end(), map.begin() + static_cast<std::ptrdiff_t>(3 * texel));
}

/// Mean of (signed height over the tangent plane) x -2 / r over the probes that meet a front face.
double MeanCurvature(double heights, std::uint32_t met, double r) { return met == 0 ? 0.0 : -2.0 * (heights / met) / r; }

double Curvature(const BakeResult& result, const Vec3d& point, const Vec3d& normal, const RayFunction& front) {
    const std::uint32_t probes = result.production_record.curvature.secondary_rays;
    const double r = result.production_record.curvature_radius;
    const Vec3d inward = Times(normal, -1.0);
    double sum = 0.0;
    std::uint32_t met = 0;
    for (std::uint32_t k = 0; k < probes; ++k) {
        const double angle = 2.0 * std::numbers::pi * k / probes;
        const Vec3d side = AroundNormal(std::cos(angle), std::sin(angle), 0.0, normal);
        const Vec3d origin = Plus(point, Plus(Times(normal, 2.0 * r), Times(side, r)));
        if (const std::optional<float> t = front(origin, inward, 0.0f, static_cast<float>(4.0 * r))) {
            sum += 2.0 * r - static_cast<double>(*t);
            ++met;
        }
    }
    return MeanCurvature(sum, met, r);
}

/// The cosine of the half angle of the Thickness cone.
double ThicknessCone(const ProductionRecord& record) {
    const double half_angle = 0.5 * static_cast<double>(record.thickness.spread_degrees) * std::numbers::pi / 180.0;
    return record.thickness.spread_degrees >= 180.0f ? 0.0 : std::cos(half_angle);
}

double Thickness(const BakeResult& result, std::size_t texel, std::uint32_t sub, const Vec3d& point,
                 const Vec3d& normal, const RayFunction& wall) {
    const ProductionRecord& record = result.production_record;
    const std::uint32_t rays = record.thickness.secondary_rays;
    const double cone = ThicknessCone(record);
    const Vec3d inward = Times(normal, -1.0);
    const double most = record.thickness_max_distance;
    double sum = 0.0;
    for (std::uint32_t s = 0; s < rays; ++s) {
        const Sample2 sample = TexelSample(texel, sub * rays + s, rays * result.subsampling * result.subsampling);
        const Vec3d direction = ConeDirection(record.thickness.distribution, sample, cone, inward);
        const std::optional<float> t =
            wall(point, direction, record.thickness_min_distance, record.thickness_max_distance);
        sum += t ? std::min(static_cast<double>(*t), most) : most;
    }
    return sum / rays / most;
}

/// The bound of an automatic Curvature: `kAutoShare` of the hit texels lie inside it.
double AutoBound(const BakeResult& result, const std::vector<float>& values) {
    constexpr std::size_t kBins = 1u << 14;
    std::vector<std::uint64_t> bins(kBins, 0);
    std::uint64_t hits = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!IsHit(result.texel_class[i])) continue;
        const double share = std::min(std::fabs(static_cast<double>(values[i])) / kMostCurvature, 1.0);
        ++bins[std::min(static_cast<std::size_t>(share * kBins), kBins - 1)];
        ++hits;
    }
    std::uint64_t inside = 0;
    for (std::size_t b = 0; b < kBins; ++b) {
        inside += bins[b];
        if (static_cast<double>(inside) >= kAutoShare * static_cast<double>(hits)) {
            return std::max(kLeastAutoBound, kMostCurvature * static_cast<double>(b + 1) / static_cast<double>(kBins));
        }
    }
    return kLeastAutoBound;
}

/// Turns the values of `usage` into codes: `code(value)` on the hit texels, 0 elsewhere.
template <typename Encode>
void EncodeValues(BakeResult& result, MeshMapUsage usage, Encode&& encode) {
    ProductionMap& map = result.production_maps.at(usage);
    for (std::size_t i = 0; i < map.values.size(); ++i) {
        if (IsHit(result.texel_class[i])) map.raw[i] = encode(static_cast<double>(map.values[i]));
    }
    map.values = {};
}

const char* Label(ThicknessNormalization normalization) {
    return normalization == ThicknessNormalization::RelativeToRayDistances ? "Relative to ray distances"
                                                                           : "Relative to min/max (per UV tile)";
}

}  // namespace

void ValidateProduction(const BakeRequest& request) {
    if (request.neutral_fallback) {
        throw ValueError("a production bake already gives its misses neutral values (" + std::string(kDecision) + ")");
    }
    const bool scaled = std::isfinite(request.scale_to_internal) && request.scale_to_internal > 0.0;
    if (Has(request, MeshMapUsage::Position)) {
        if (request.position.normalization == PositionNormalization::None) {
            throw NotYetSupported(
                "Position Normalization 'None': a distance in centimetres has no 16-bit code; use 'BBox' or 'BSphere' (" +
                std::string(kDecision) + ")");
        }
        if (request.position.scale == PositionNormalizationScale::FullScene && !request.project_bounds) {
            throw ValueError("Position over the full scene needs the project mesh's bounds");
        }
    }
    if (Has(request, MeshMapUsage::Curvature)) {
        const CurvatureSettings& c = request.curvature;
        if (c.secondary_rays == 0 || c.secondary_rays > 65535) {
            throw ValueError("Curvature secondary_rays must be in [1, 65535]");
        }
        if (!(std::isfinite(c.sampling_radius) && c.sampling_radius > 0.0f)) {
            throw ValueError("Curvature needs a finite sampling_radius > 0");
        }
        if (!c.auto_min_max && !(std::isfinite(c.upper_bound) && c.upper_bound > 0.0f && c.lower_bound == -c.upper_bound)) {
            throw NotYetSupported("Curvature TonemappingBounds [" + json::FormatDouble(c.lower_bound) + ", " +
                                  json::FormatDouble(c.upper_bound) +
                                  "]: the bounds must be (-b, b), b > 0; UzPainter's masks read 0.5 as flat (" +
                                  std::string(kDecision) + ")");
        }
        if (scaled && !(MeshUnits(request, c.sampling_radius, c.relative_to_bounding_box, "Curvature sampling_radius") > 0.0f)) {
            throw ValueError("Curvature sampling_radius is 0 in mesh units");
        }
    }
    if (Has(request, MeshMapUsage::Thickness)) {
        const ThicknessSettings& t = request.thickness;
        if (!t.normalization || *t.normalization == ThicknessNormalization::None) {
            throw NotYetSupported(
                "Thickness MaximizeRange 'None': a distance in centimetres has no 16-bit code; use 'Relative to ray "
                "distances' or 'Relative to min/max (per UV tile)' (" + std::string(kDecision) + ")");
        }
        const std::uint64_t samples = static_cast<std::uint64_t>(request.detail.subsampling) * request.detail.subsampling;
        if (t.secondary_rays == 0 || t.secondary_rays * samples > 65535) {
            throw ValueError("Thickness secondary_rays must be >= 1 and secondary_rays x subsampling^2 <= 65535");
        }
        if (!(t.spread_degrees >= 0.0f && t.spread_degrees <= 180.0f)) {
            throw ValueError("Thickness Spread must be in [0, 180] degrees");
        }
        if (!(std::isfinite(t.min_distance) && std::isfinite(t.max_distance) && t.min_distance >= 0.0f)) {
            throw ValueError("Thickness distances need 0 <= min_distance < max_distance, finite");
        }
        if (scaled && !(MeshUnits(request, t.min_distance, t.relative_to_bounding_box, "Thickness min_distance") <
                        MeshUnits(request, t.max_distance, t.relative_to_bounding_box, "Thickness max_distance"))) {
            throw ValueError("Thickness distances need min_distance < max_distance in mesh units");
        }
    }
}

void PrepareProduction(const BakeRequest& request, BakeResult& result) {
    result.production = true;
    ProductionRecord& record = result.production_record;
    record.scale_to_internal = request.scale_to_internal;
    record.position = request.position;
    record.curvature = request.curvature;
    record.thickness = request.thickness;
    const std::size_t texels = static_cast<std::size_t>(result.width) * result.height;
    const auto add = [&](MeshMapUsage usage, std::uint32_t channels, bool values) {
        ProductionMap& map = result.production_maps[usage];
        map.channels = channels;
        map.raw.assign(channels * texels, 0);
        map.map.assign(channels * texels, 0);
        if (values) map.values.assign(texels, 0.0f);
    };
    if (Has(request, MeshMapUsage::WorldSpaceNormal)) add(MeshMapUsage::WorldSpaceNormal, 3, false);
    if (Has(request, MeshMapUsage::Position)) {
        add(MeshMapUsage::Position, 3, false);
        const BoundingBox box = PositionBox(request);
        const std::array<double, 3> lower{box.lower.x, box.lower.y, box.lower.z};
        const std::array<double, 3> upper{box.upper.x, box.upper.y, box.upper.z};
        double diagonal = 0.0;
        for (std::size_t c = 0; c < 3; ++c) diagonal += (upper[c] - lower[c]) * (upper[c] - lower[c]);
        diagonal = std::sqrt(diagonal);
        const bool sphere = request.position.normalization == PositionNormalization::BSphere;
        for (std::size_t c = 0; c < 3; ++c) {
            record.position_extent[c] = sphere ? diagonal : upper[c] - lower[c];
            record.position_origin[c] = sphere ? 0.5 * (lower[c] + upper[c]) - 0.5 * diagonal : lower[c];
        }
    }
    if (Has(request, MeshMapUsage::Curvature)) {
        add(MeshMapUsage::Curvature, 1, true);
        record.curvature_radius = MeshUnits(request, request.curvature.sampling_radius,
                                            request.curvature.relative_to_bounding_box, "Curvature sampling_radius");
    }
    if (Has(request, MeshMapUsage::Thickness)) {
        add(MeshMapUsage::Thickness, 1, true);
        const bool relative = request.thickness.relative_to_bounding_box;
        record.thickness_min_distance = MeshUnits(request, request.thickness.min_distance, relative, "Thickness min_distance");
        record.thickness_max_distance = MeshUnits(request, request.thickness.max_distance, relative, "Thickness max_distance");
    }
}

void AddProductionRays(const BakeResult& result, ProductionTexel& sum, std::size_t texel, std::uint32_t sub,
                       const Vec3d& point, const Vec3d& normal, const RayFunction& front, const RayFunction& wall) {
    if (result.production_maps.contains(MeshMapUsage::Curvature)) sum.curvature += Curvature(result, point, normal, front);
    if (result.production_maps.contains(MeshMapUsage::Thickness)) {
        sum.thickness += Thickness(result, texel, sub, point, normal, wall);
    }
}

void SetProductionRays(const BakeResult& result, RayRules& rules) {
    const ProductionRecord& record = result.production_record;
    if (result.production_maps.contains(MeshMapUsage::Curvature)) {
        rules.probes = record.curvature.secondary_rays;
        rules.probe_radius = static_cast<float>(record.curvature_radius);
    }
    if (result.production_maps.contains(MeshMapUsage::Thickness)) {
        rules.thickness_rays = record.thickness.secondary_rays;
        rules.thickness_cosine = record.thickness.distribution == Distribution::Cosine;
        rules.thickness_cone = static_cast<float>(ThicknessCone(record));
        rules.thickness_near = record.thickness_min_distance;
        rules.thickness_far = record.thickness_max_distance;
    }
}

void AddProductionSums(const BakeResult& result, ProductionTexel& sum, const RaySums& rays) {
    const ProductionRecord& record = result.production_record;
    if (result.production_maps.contains(MeshMapUsage::Curvature)) {
        sum.curvature += MeanCurvature(rays.heights, rays.probes, record.curvature_radius);
    }
    if (result.production_maps.contains(MeshMapUsage::Thickness)) {
        sum.thickness += rays.distances / static_cast<double>(record.thickness.secondary_rays) / record.thickness_max_distance;
    }
}

void WriteProductionTexel(BakeResult& result, std::size_t texel, const ProductionTexel& sum, std::uint32_t covered,
                          std::uint32_t hits) {
    // Without a hit only the two maps the low surface has a value for are written, beside RAW.
    const auto target = [&](ProductionMap& map) -> std::vector<std::uint16_t>& { return hits > 0 ? map.raw : map.map; };
    for (auto& [usage, map] : result.production_maps) {
        if (usage == MeshMapUsage::WorldSpaceNormal) {
            Put(target(map), texel,
                VectorCodes(hits > 0 ? MeanDirection(sum.normal, hits) : MeanDirection(sum.low_normal, covered)));
        } else if (usage == MeshMapUsage::Position) {
            const Vec3d point = hits > 0 ? Times(sum.point, 1.0 / hits) : Times(sum.low_point, 1.0 / covered);
            Put(target(map), texel, PositionCodes(result.production_record, point));
        } else if (hits > 0) {
            const double value = usage == MeshMapUsage::Curvature ? sum.curvature : sum.thickness;
            map.values[texel] = static_cast<float>(value / hits);
        }
    }
}

void FinishProduction(const BakeRequest& request, const DilationPlan& plan, BakeResult& result) {
    ProductionRecord& record = result.production_record;
    if (const auto curvature = result.production_maps.find(MeshMapUsage::Curvature);
        curvature != result.production_maps.end()) {
        record.curvature_bound = request.curvature.auto_min_max ? AutoBound(result, curvature->second.values)
                                                                : static_cast<double>(request.curvature.upper_bound);
        EncodeValues(result, MeshMapUsage::Curvature,
                     [&](double v) { return Code(0.5 + 0.5 * std::clamp(v / record.curvature_bound, -1.0, 1.0)); });
    }
    if (const auto thickness = result.production_maps.find(MeshMapUsage::Thickness);
        thickness != result.production_maps.end()) {
        if (request.thickness.normalization == ThicknessNormalization::RelativeToMinMax) {
            double low = 1.0, high = 0.0;
            for (std::size_t i = 0; i < thickness->second.values.size(); ++i) {
                if (!IsHit(result.texel_class[i])) continue;
                low = std::min(low, static_cast<double>(thickness->second.values[i]));
                high = std::max(high, static_cast<double>(thickness->second.values[i]));
            }
            // One thickness everywhere has no range to stretch.
            if (high - low > 1e-6) {
                record.thickness_low = low;
                record.thickness_high = high;
            }
        }
        const double low = record.thickness_low, high = record.thickness_high;
        EncodeValues(result, MeshMapUsage::Thickness, [&](double v) { return Code((v - low) / (high - low)); });
    }

    const std::size_t texels = static_cast<std::size_t>(result.width) * result.height;
    const std::array<std::uint16_t, 3> flat = NeutralNormalCodes(result.normal_format);
    for (auto& [usage, map] : result.production_maps) {
        for (std::size_t i = 0; i < texels; ++i) {
            if (IsHit(result.texel_class[i])) {
                std::copy_n(map.raw.begin() + static_cast<std::ptrdiff_t>(map.channels * i), map.channels,
                            map.map.begin() + static_cast<std::ptrdiff_t>(map.channels * i));
            } else if (usage == MeshMapUsage::Curvature && IsUnbaked(result.texel_class[i])) {
                map.map[i] = Code(0.5);
            }
        }
        if (usage == MeshMapUsage::WorldSpaceNormal) {
            DilateUnitVectors(plan, map.map);
        } else {
            DilateMean(plan, map.map, map.channels);
        }
    }
    for (std::size_t i = 0; i < texels; ++i) {
        if (!IsUnbaked(result.texel_class[i])) continue;
        ++result.fallback_texels;
        if (!result.normal.empty()) Put(result.normal, i, flat);
        if (!result.ao.empty()) result.ao[i] = 65535;
    }
    if (!result.normal.empty()) DilateUnitVectors(plan, result.normal);
}

json::Object ProductionNormalizationJson(const BakeResult& result, MeshMapUsage usage) {
    const ProductionRecord& r = result.production_record;
    const auto number = [](double value) { return json::Value(value); };
    const auto three = [&](const std::array<double, 3>& v) { return json::Array{number(v[0]), number(v[1]), number(v[2])}; };
    json::Object out;
    switch (usage) {
        case MeshMapUsage::WorldSpaceNormal:
            out = {{"encoding", std::string("0.5 n + 0.5")}, {"axes", std::string("scene")}};
            break;
        case MeshMapUsage::Position:
            out = {{"Mode", std::string(r.position.mode == PositionMode::AllAxis ? "All axis" : "One axis")},
                   {"Axis", std::string(1, "XYZ"[static_cast<std::size_t>(r.position.axis)])},
                   {"Normalization", std::string(r.position.normalization == PositionNormalization::BBox ? "BBox" : "BSphere")},
                   {"NormalizationScale",
                    std::string(r.position.scale == PositionNormalizationScale::PerMaterial ? "Per Material" : "Full Scene")},
                   {"origin", three(r.position_origin)},
                   {"extent", three(r.position_extent)}};
            break;
        case MeshMapUsage::Curvature:
            out = {{"NbSecondary", static_cast<std::int64_t>(r.curvature.secondary_rays)},
                   {"SamplingRadius", number(r.curvature.sampling_radius)},
                   {"MaxDistanceRelativeScale", r.curvature.relative_to_bounding_box},
                   {"AutoMinMax", r.curvature.auto_min_max},
                   {"effective_radius", number(r.curvature_radius)},
                   {"bounds", json::Array{number(-r.curvature_bound), number(r.curvature_bound)}}};
            break;
        case MeshMapUsage::Thickness:
            out = {{"NbSecondary", static_cast<std::int64_t>(r.thickness.secondary_rays)},
                   {"Distribution", std::string(r.thickness.distribution == Distribution::Cosine ? "Cosine" : "Uniform")},
                   {"Spread", number(r.thickness.spread_degrees)},
                   {"MaxDistanceRelativeScale", r.thickness.relative_to_bounding_box},
                   {"MinDistance", number(r.thickness.min_distance)},
                   {"MaxDistance", number(r.thickness.max_distance)},
                   {"MaximizeRange", std::string(Label(r.thickness.normalization.value()))},
                   {"effective_min_distance", number(r.thickness_min_distance)},
                   {"effective_max_distance", number(r.thickness_max_distance)},
                   {"range", json::Array{number(r.thickness_low), number(r.thickness_high)}}};
            break;
        default: return out;
    }
    out["usage"] = std::string(UsageName(usage));
    out["sample_type"] = std::string("uint16");
    out["scale_to_internal"] = r.scale_to_internal;
    out["decision"] = std::string("434");
    return out;
}

std::string ProductionRule(MeshMapUsage usage) {
    switch (usage) {
        case MeshMapUsage::Normal:
            return "Normal: flat where the rays hit nothing, sub-samples and dilation averaged as unit vectors, the "
                   "tangent frame of a transformed object carried into the scene";
        case MeshMapUsage::AO: return "AO: 1 where the rays hit nothing";
        case MeshMapUsage::ID: return "ID: the diffuse colour of the high material, its mean over sub-samples and dilation";
        case MeshMapUsage::WorldSpaceNormal: return "WorldSpaceNormal: 0.5 n + 0.5 in scene axes, RGB16";
        case MeshMapUsage::Position: return "Position: the high point over the box or the sphere around it, RGB16";
        case MeshMapUsage::Curvature:
            return "Curvature: mean height of probes around the hit over its tangent plane, 0.5 flat, convex above, L16";
        case MeshMapUsage::Thickness:
            return "Thickness: mean distance of rays inside a cone around the inward normal, thick is bright, L16";
        default: throw std::logic_error(std::string("no production rule bakes ") + UsageName(usage));
    }
}

}  // namespace uzp::bake
