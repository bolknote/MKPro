#pragma once

#include "mkpro/core/emit/machine_emitter.hpp"

#include <cmath>
#include <optional>

namespace mkpro::core::emit {

// A small odd factor and any number of squarings. These chains use at
// most two extra stack slots (x^7) and evaluate the base exactly once.
inline std::optional<int> integer_power_exponent(std::optional<double> exponent) {
  if (!exponent || std::abs(*exponent) > 99 || *exponent != std::trunc(*exponent))
    return std::nullopt;
  const int n = static_cast<int>(*exponent);
  int odd = std::abs(n);
  while (odd && odd % 2 == 0)
    odd /= 2;
  if (odd > 9)
    return std::nullopt;
  return n;
}

inline void emit_integer_power(MachineEmitter& emitter, int exponent) {
  if (exponent == 0) {
    // The base can have observable effects. Consume it before returning 1.
    emitter.emit_op(0x0e, "В↑", "zero exponent");
    emitter.emit_op(0x11, "-", "discard base");
    emitter.emit_number("1");
    emitter.emit_op(0x10, "+", "unit power");
    return;
  }
  if (exponent < 0) {
    emit_integer_power(emitter, -exponent);
    emitter.emit_op(0x23, "F 1/x", "negative exponent");
    return;
  }
  if (exponent == 1)
    return;
  if (exponent % 2 != 0)
    emitter.emit_op(0x0e, "В↑", "keep factor for odd power");
  emit_integer_power(emitter, exponent / 2);
  emitter.emit_op(0x22, "F x^2", "square power");
  if (exponent % 2 != 0)
    emitter.emit_op(0x12, "*", "odd power");
}

} // namespace mkpro::core::emit
