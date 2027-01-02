#pragma once

#include <string>
#include <vector>

namespace uzp::exporter {

enum class UzMaterialBlend { Opaque, Masked, Translucent, Additive };

struct UzMaterialSpec {
    std::string name;
    // The .uzmat is at the delivery root, which the consumer mounts as its VFS root.
    std::string materialPath;
    std::string albedo;
    std::string normal;
    std::string orm;
    std::string emissive;
    // Optional exported map. With `heightDepthCm`, the centimetres from its white down to its black, it is the
    // material's "relief" (UzEngine surface_relief_json.h, from 2676a14a2); without, a gap.
    std::string height;
    double heightDepthCm = 0.0;
    UzMaterialBlend blend = UzMaterialBlend::Opaque;
    bool twoSided = false;
};

struct UzMaterialGap {
    std::string binding;
    std::string path;
    std::string reason;
};

struct UzMaterial {
    std::string materialPath;
    std::string bytes;
    // JSON value for a scene entity's components.material block.
    std::string inlineMaterial;
    std::vector<UzMaterialGap> gaps;
};

// Emits the seven PBROutput bindings and their matching inline scene block from
// the approved UzEngine format (U-UZE-RUNTIME, a703c95), without an engine dependency.
// Texture paths are relative to the delivery root and end in .uztexture. The
// material path is a basename ending in .uzmat. Invalid input throws
// std::invalid_argument. This pure writer does not publish files or infer formats.
[[nodiscard]] UzMaterial WriteUzMaterial(const UzMaterialSpec& spec);

// True when two UTF-8 delivery paths name one file on Windows: CompareStringOrdinal ignoring case,
// over Unicode (so "É.uztexture" and "é.uztexture" are one file). The plan compares every UzEngine
// output with every other output of every stack this way.
[[nodiscard]] bool SameDeliveryPath(const std::string& left, const std::string& right);

}  // namespace uzp::exporter
