#pragma once

#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/instruction_effects.hpp"
#include "random.hpp"

#include <functional>

namespace mkpro::core::emit {

// A literal zero needs just one comparison. No arithmetic on the kept value.
inline void emit_minmax_zero(MachineEmitter& emitter, bool minimum) {
  const std::string keep = emitter.fresh_label("minmax_keep");
  emitter.emit_jump(minimum ? 0x59 : 0x5c, minimum ? "F x>=0" : "F x<0", keep,
                    minimum ? "keep negative part" : "keep positive part");
  emitter.emit_op(0x0d, "Cx", "discard min/max operand");
  emitter.emit_label(keep, {.hidden = true});
}

// К {x} on a negative integer leaves a signed zero. Feeding it
// directly to К max can corrupt the order of the other argument.
// Normalize at the operand boundary, including the range-proven
// max0 shortcut. Raw calculator commands retain native behaviour.
inline void normalize_max_operand(MachineEmitter& emitter, bool maximum) {
  if (!maximum)
    return;
  // An assignment may leave the fraction in X through several stores.
  // A label or another instruction ends this local proof.
  for (auto it = emitter.items.rbegin(); it != emitter.items.rend(); ++it) {
    if (it->kind != MachineItemKind::Op)
      return;
    if (it->opcode >= 0x40 && it->opcode <= 0x4e)
      continue;
    if (!produces_signed_fraction(it->opcode))
      return;
    emitter.emit_op(0x00, "0", "normalize signed fraction");
    emitter.emit_op(0x10, "+", "normalize signed fraction");
    return;
  }
}

// Opposite signs branch with the left operand in X. Equal signs
// continue with the original stack order, ready for subtraction.
inline void emit_minmax_sign_check(MachineEmitter& emitter, const std::string& left_negative,
                                   const std::string& right_negative) {
  // Separate opposite signs without subtracting (9E99 - -9E99 would
  // overflow). At each sign decision after the swap, X holds the left
  // value, Y the right one. Select one of them without arithmetic.
  const auto negative = emitter.fresh_label("minmax_negative");
  const auto same = emitter.fresh_label("minmax_same_sign");
  emitter.emit_jump(0x59, "F x>=0", negative, "right operand negative");
  emitter.emit_op(0x14, "<->", "test left sign");
  emitter.emit_jump(0x59, "F x>=0", left_negative, "opposite signs");
  emitter.emit_jump(0x51, "БП", same, "nonnegative operands");
  emitter.emit_label(negative, {.hidden = true});
  emitter.emit_op(0x14, "<->", "test left sign");
  emitter.emit_jump(0x5c, "F x<0", right_negative, "opposite signs");
  emitter.emit_label(same, {.hidden = true});
  emitter.emit_op(0x14, "<->", "restore operand order");
}

// X holds the left operand. Compare once and select the original numbers.
// Reconstructing a as (a-b)+b loses a for e.g. max(1, -1000000000).
// The subtract leaves b in X1. A digit or stable register can be reloaded
// in one cell. Save other left operands once, including random draws.
template <typename LowerRight, typename SaveLeft>
bool emit_minmax_selection(MachineEmitter& emitter, bool minimum, std::size_t start,
                           bool stable_registers, bool isolate_right, bool integral, bool compact,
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
  if (!integral && compact) {
    // Decimal subtraction can round 9.9999995 - 10 to zero on the MK-61.
    // К max compares the original operands, but returns zero if either
    // operand is zero. In that case Y and X1 still hold the two inputs.
    if (isolate_right) {
      if (!recall)
        recall = save_left();
      if (!recall || !lower_right())
        return false;
      normalize_max_operand(emitter, !minimum);
      recall();
      if (minimum)
        emitter.emit_op(0x0b, "/-/", "negate min operand");
      emitter.emit_op(0x14, "<->", "restore min/max operand order");
    } else {
      normalize_max_operand(emitter, !minimum);
      if (minimum)
        emitter.emit_op(0x0b, "/-/", "negate min operand");
      if (!lower_preserving_x_before_random(emitter, lower_right))
        return false;
      normalize_max_operand(emitter, !minimum);
    }
    if (minimum)
      emitter.emit_op(0x0b, "/-/", "negate min operand");
    const auto done = emitter.fresh_label("minmax_done");
    emitter.emit_op(0x36, "К max", "compare original operands");
    emitter.emit_jump(0x5e, "F x=0", done, "keep nonzero maximum");
    emitter.emit_op(0x0f, "F Вx", "restore right operand");
    emitter.emit_op(0x10, "+", "drop zero");
    emitter.emit_op(0x10, "+", "recover remaining operand");
    emit_minmax_zero(emitter, false);
    emitter.emit_label(done, {.hidden = true});
    if (minimum)
      emitter.emit_op(0x0b, "/-/", "restore minimum sign");
    return true;
  }
  if (!integral)
    normalize_max_operand(emitter, true);
  if (!recall)
    recall = save_left();
  if (!recall || !(isolate_right ? lower_right()
                                 : lower_preserving_x_before_random(emitter, lower_right)))
    return false;
  if (!integral)
    normalize_max_operand(emitter, true);
  if (isolate_right) {
    recall();
    emitter.emit_op(0x14, "<->", "restore min/max operand order");
  }
  const auto right = emitter.fresh_label("minmax_right");
  const auto done = emitter.fresh_label("minmax_done");
  const auto swapped = emitter.fresh_label("minmax_swap");
  if (!integral) {
    emit_minmax_sign_check(emitter, minimum ? done : swapped, minimum ? swapped : done);
  }
  emitter.emit_op(0x11, "-", "min/max difference");
  if (!integral) {
    // К max aliases orders separated by 100. Use it only to break a
    // rounded tie (e.g. 9.9999995 - 10), where the orders are adjacent.
    const auto distinct = emitter.fresh_label("minmax_distinct");
    emitter.emit_jump(0x5e, "F x=0", distinct, "nonzero difference");
    emitter.emit_op(0x0f, "F Вx", "restore right operand at tie");
    if (minimum)
      emitter.emit_op(0x0b, "/-/", "negate min operand");
    recall();
    if (minimum)
      emitter.emit_op(0x0b, "/-/", "negate min operand");
    emitter.emit_op(0x36, "К max", "resolve rounded tie");
    if (minimum)
      emitter.emit_op(0x0b, "/-/", "restore minimum sign");
    emitter.emit_jump(0x51, "БП", done, "keep tie result");
    emitter.emit_label(swapped, {.hidden = true});
    emitter.emit_op(0x14, "<->", "select right operand");
    emitter.emit_jump(0x51, "БП", done, "keep opposite sign result");
    emitter.emit_label(distinct, {.hidden = true});
  }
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
