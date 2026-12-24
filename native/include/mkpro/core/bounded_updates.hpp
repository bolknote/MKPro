#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/result.hpp"

#include <vector>

namespace mkpro::core {

void fold_bounded_updates(V2Program& program, std::vector<OptimizationReport>& reports);

} // namespace mkpro::core
