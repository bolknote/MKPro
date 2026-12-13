#pragma once

#include "mkpro/core/reduction_payload_guard.hpp"
#include "mkpro/core/layout_search_artifact.hpp"

namespace mkpro::core {

struct PayloadSeedDomain {
  std::string family;
  int original, minimum, maximum;
};

// The caller supplies an independently proved home exchange, sign placement
// and order-translation domain. No encoded address or layout is an input.
std::optional<LayoutSearchArtifact> schedule_reduction_payload(
    const LayoutSearchArtifact& original, const LayoutSearchArtifact& projected,
    const ReductionPayloadGuard& guard, const AuthoritativePostLayoutControlFlow& flow,
    const PostLayoutControlFlowOptions& control, const PayloadSeedDomain& domain,
    const CompileOptions& options,
    std::optional<LayoutSearchArtifact>* contracted = nullptr);
}
