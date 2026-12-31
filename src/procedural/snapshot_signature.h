#pragma once

// The request a stored procedural snapshot answers, read back from its signature (decision 327).

#include "procedural/seam.h"

#include <expected>
#include <string>

namespace uzp::procedural {

/// Reads the complete signature, refusing missing, extra or unrepresentable fields.
/// The result's SignatureJson is the canonical form of the supplied signature.
std::expected<ProceduralRequest, std::string> RequestFromSignature(const core::json::Value& signature);

}  // namespace uzp::procedural
