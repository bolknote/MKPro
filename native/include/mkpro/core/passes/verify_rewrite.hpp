#pragma once

#include "mkpro/core/ir.hpp"

namespace mkpro::core::passes {

enum class RewriteViolation {
  None,
  DuplicateLabel,
  DanglingTarget,
  ProtectedOperation,
  Observation,
};

// Additional invariants common to every pass. A pass still has to prove its
// value transformation, including live registers, hidden stack and aliases.
RewriteViolation verify_rewrite(const std::vector<IrOp>& before, const std::vector<IrOp>& after);

} // namespace mkpro::core::passes
