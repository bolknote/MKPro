#pragma once

#include "mkpro/core/emit/machine_emitter.hpp"

#include <cmath>
#include <functional>
#include <optional>

namespace mkpro::core::emit {

// For an integer divisor containing only factors 2 and 5, scaling the
// fractional quotient back does not introduce recurring decimal digits.
inline bool terminating_remainder_divisor(double divisor) {
  double n = std::abs(divisor);
  if (n == 0 || !std::isfinite(n) || std::trunc(n) != n)
    return false;
  for (const int factor : {2, 5})
    while (std::fmod(n, factor) == 0)
      n /= factor;
  return n == 1;
}

// The dividend is in X. Evaluate each operand exactly once, including calls.
// Use frac(a / b) * b for terminating quotients. Otherwise compute
// a - int(a / b) * b, since frac(7 / 3) * 3 gives 0.9999999 on the MK-61.
template <typename LowerDivisor>
bool emit_remainder(MachineEmitter& emitter, std::optional<double> divisor,
                    LowerDivisor lower_divisor, const std::function<void()>& recall_dividend = {}) {
  const bool scale = divisor && terminating_remainder_divisor(*divisor);
  if (scale && std::abs(*divisor) == 1) {
    emitter.emit_op(0x35, "К {x}", "remainder modulo one");
    return true;
  }
  const bool on_stack = !scale && !recall_dividend;
  if (on_stack) {
    emitter.emit_op(0x0e, "В↑", "preserve dividend");
    emitter.items.back().roles.push_back("preserve-dependent-current-x");
    // A digit immediately after В↑ overwrites X. Request a separator only
    // when the next operand starts with numeric entry.
    emitter.machine_entry_open = true;
  }
  auto start = emitter.items.size();
  if (!lower_divisor())
    return false;
  if (start < emitter.items.size() && emitter.items[start].kind == MachineItemKind::Op &&
      emitter.items[start].opcode == 0x0e) {
    if (on_stack)
      emitter.items[start].roles.push_back("preserve-dependent-current-x");
    ++start;
  }
  // Re-enter a single digit or recall a register in one cell. A longer
  // divisor costs only two cells to recover from X1 just after division.
  std::optional<MachineItem> reload;
  if (start + 1 == emitter.items.size()) {
    const auto& item = emitter.items[start];
    if (item.kind == MachineItemKind::Op &&
        (item.opcode <= 9 || (item.opcode >= 0x60 && item.opcode <= 0x6e)))
      reload = item;
  }
  const auto restore = [&] {
    recall_dividend();
    emitter.emit_op(0x14, "<->", "restore remainder operand order");
  };
  if (!scale && recall_dividend)
    restore();
  emitter.emit_op(0x13, "/", "remainder quotient");
  if (!reload) {
    emitter.emit_op(0x0f, "F Вx", "restore divisor");
    emitter.emit_op(0x14, "<->", "restore quotient");
  }
  if (scale)
    emitter.emit_op(0x35, "К {x}", "remainder fractional part");
  else
    emitter.emit_op(0x34, "К [x]", "truncate quotient");
  if (reload)
    emitter.emit_op(reload->opcode, reload->mnemonic, reload->comment, reload->source_line,
                    reload->raw);
  emitter.emit_op(0x12, "*", "remainder scale");
  if (!scale) {
    if (recall_dividend)
      restore();
    emitter.emit_op(0x11, "-", "remainder");
  }
  return true;
}

} // namespace mkpro::core::emit
