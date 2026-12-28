#pragma once

#include "mkpro/core/passes/hardware_representations.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mkpro::core::passes {

// Only a candidate: the normal emitter, allocator, finalizer and size
// comparison still have to accept the entire lowered program.
std::size_t normalize_private_countdowns(V2Program& program);

void append_domain_representations(const CompileResult& program, const CompileOptions& options,
                                   std::vector<HardwareRewrite>& candidates);

// Inverse of the stock 5F screen for normalized integer words. This is
// deliberately not an alternative spelling for a normal decimal display.
std::optional<std::string> terminal_word_integer(std::string_view display);

} // namespace mkpro::core::passes
