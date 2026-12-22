#pragma once

#include "mkpro/core/emit/machine_emitter.hpp"

#include <functional>

namespace mkpro::core::emit {

// Unlike a digit or a recall, К СЧ overwrites X without pushing it to Y.
// Check the first emitted instruction so int(random()) and scaled draws
// also get the lift, without duplicating a preceding load or a seeded draw.
template <typename LowerRight>
bool lower_minmax_right(MachineEmitter& emitter, LowerRight lower_right) {
  const auto start = emitter.items.size();
  if (!lower_right())
    return false;
  if (start < emitter.items.size() && emitter.items[start].kind == MachineItemKind::Op &&
      emitter.items[start].opcode == 0x3b) {
    emitter.items.insert(emitter.items.begin() + static_cast<std::ptrdiff_t>(start),
                         MachineItem{.opcode = 0x0e,
                                     .mnemonic = "В↑",
                                     .comment = "preserve min/max operand before random",
                                     .roles = {"preserve-dependent-current-x"}});
  }
  return true;
}

// A literal zero needs just one comparison. No arithmetic on the kept value.
inline void emit_minmax_zero(MachineEmitter& emitter, bool minimum) {
  const std::string keep = emitter.fresh_label("minmax_keep");
  emitter.emit_jump(minimum ? 0x59 : 0x5c, minimum ? "F x>=0" : "F x<0", keep,
                    minimum ? "keep negative part" : "keep positive part");
  emitter.emit_op(0x0d, "Cx", "discard min/max operand");
  emitter.emit_label(keep, {.hidden = true});
}

// X holds the left operand. Compare once and select the original numbers.
// Reconstructing a as (a-b)+b loses a for e.g. max(1, -1000000000).
// The subtract leaves b in X1. A digit or stable register can be reloaded
// in one cell. Save other left operands once, including random draws.
template <typename LowerRight, typename SaveLeft>
bool emit_minmax_selection(MachineEmitter& emitter, bool minimum, std::size_t start,
                           bool stable_registers, bool isolate_right,
                           LowerRight lower_right, SaveLeft save_left) {
  std::function<void()> recall;
  if (emitter.items.size() == start + 1U) {
    const auto& item = emitter.items[start];
    if (item.kind == MachineItemKind::Op &&
        (item.opcode <= 9 || (stable_registers && item.opcode >= 0x60 && item.opcode <= 0x6e))) {
      recall = [&emitter, item] {
        emitter.emit_op(item.opcode, item.mnemonic, item.comment, item.source_line, item.raw);
        emitter.items.back().logical_register_name = item.logical_register_name;
      };
    }
  }
  if (!recall)
    recall = save_left();
  if (!recall || !(isolate_right ? lower_right() : lower_minmax_right(emitter, lower_right)))
    return false;
  if (isolate_right) {
    recall();
    emitter.emit_op(0x14, "<->", "restore min/max operand order");
  }
  const auto right = emitter.fresh_label("minmax_right");
  const auto done = emitter.fresh_label("minmax_done");
  emitter.emit_op(0x11, "-", "min/max difference");
  emitter.emit_jump(minimum ? 0x5c : 0x59, minimum ? "F x<0" : "F x>=0", right,
                    "select min/max operand");
  recall();
  emitter.emit_jump(0x51, "БП", done, "keep left operand");
  emitter.emit_label(right, {.hidden = true});
  emitter.emit_op(0x0f, "F Вx", "restore min/max right operand");
  emitter.emit_label(done, {.hidden = true});
  return true;
}

} // namespace mkpro::core::emit
