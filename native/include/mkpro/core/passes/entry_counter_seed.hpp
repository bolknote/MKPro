#pragma once

#include "mkpro/core/ir.hpp"
#include "mkpro/core/result.hpp"

#include <optional>
#include <vector>

namespace mkpro {
struct LoweringContext;

namespace core::passes {

// The returned seed is part of the transformation, not an optional hint.
std::optional<PreloadReport> seed_entry_counter(std::vector<MachineItem>& items,
                                                 const LoweringContext& context,
                                                 const CompileOptions& options);

} // namespace core::passes
} // namespace mkpro
