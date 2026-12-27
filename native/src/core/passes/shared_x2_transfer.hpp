#pragma once

#include "mkpro/core/passes/helpers.hpp"

#include <memory>

namespace mkpro::core::passes {

// Immutable states may be shared between edges, worklist entries and proofs.
// Callers that need to mutate the result use the value API in helpers.hpp.
using SharedX2State = std::shared_ptr<const X2ValueDataflowState>;

SharedX2State shared_x2_edge_transfer(const SharedX2State& input, const IrOp& op,
                                    X2DataflowEdgeKind edge, const X2TransferStateOptions& options,
                                    std::optional<int> producer_index);

} // namespace mkpro::core::passes
