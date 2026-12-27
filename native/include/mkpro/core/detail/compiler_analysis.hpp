#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/result.hpp"

namespace mkpro {

// Normalize scalar helpers before proving facts about their callers. This
// also recovers the calculator's rounded fractional-residue primitive.
int inline_scalar_returns(V2Program& program, bool inline_formulas);

// Attribute a resolved layout independently of candidate selection.
SizeAttributionReport build_size_attribution_report(
    const std::vector<ResolvedStep>& steps,
    const std::vector<MachineItem>& items,
    const std::vector<CandidateReport>& rejected_candidates,
    const std::vector<OptimizationReport>& optimizations,
    const CompileOptions& options);

} // namespace mkpro
