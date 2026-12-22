#pragma once

#include "mkpro/core/post_layout_numeric_ranges.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace mkpro::core::detail {

// Item interval [first, last) holds the digits; last is the binary consumer.
// The certificate is local to the supplied graph, not to an opcode prefix.
struct ReloadableIntegerOperand {
  std::size_t first;
  std::size_t last;
  std::string value;
};

std::vector<ReloadableIntegerOperand> reloadable_integer_operands(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow);

// Check the replacement again in its delivered position. The caller owns
// the register/value proof; this checks entry mode, control and stack.
bool prove_integer_reload_at(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    int pc, int reg, int consumer);

} // namespace mkpro::core::detail
