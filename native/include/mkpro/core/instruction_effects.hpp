#pragma once

#include "mkpro/core/ir.hpp"
#include "mkpro/core/stack_value_equivalence.hpp"

#include <algorithm>

namespace mkpro::core {

// An observation and the edge after it are different facts. A user can
// change X during a pause, even when the display is identical on both paths.
struct Interaction {
  bool stop = false;
  bool trap = false;
  bool opaque = false;
  bool terminal = false;
  bool display_xy = false;

  bool resumes() const {
    return (stop || trap) && !terminal;
  }
  bool terminal_stop() const {
    return stop && terminal;
  }
  bool terminal_display() const {
    return terminal && display_xy;
  }

  bool observes_equal_values(const StackValueEqualityState& state) const {
    // At a resumable prompt unobserved values may be consumed on the
    // continuation. Only a separate continuation proof can relax equality.
    if (!terminal_display())
      return stack_values_fully_equal(state);
    return state.stack_equal[0] && state.stack_equal[1] && state.x1_equal && state.x2_equal;
  }
};

inline Interaction interaction(const IrOp& op) {
  const bool stop = op.kind == IrKind::Stop && op.opcode == 0x50;
  const bool trap = op.kind == IrKind::Plain && op.opcode == 0x29;
  const bool opaque = op.meta.raw || op.meta.manual_interaction.has_value();
  const bool typed = (stop || trap) && !opaque;
  return {stop, trap, opaque, typed && op.meta.stop_disposition == StopDisposition::Terminal,
          typed && std::ranges::find(op.meta.roles, kTypedDisplayObservationRole) !=
                       op.meta.roles.end()};
}

inline bool cuts_fallthrough(const IrOp& op) {
  return op.kind == IrKind::Return || op.kind == IrKind::Jump || op.kind == IrKind::IndirectJump ||
         interaction(op).terminal_stop();
}

struct InstructionEffects {
  Interaction observation;
  StackEffect stack = StackEffect::Unknown;
  X2Effect x2 = X2Effect::Unknown;
  bool saves_last_x = false;
  bool draw = false;
  bool replaces_x_without_operand = false;
};

// К {x} on a negative integer is a signed zero. Although it compares
// equal to zero, feeding it to К max can corrupt the result's exponent.
inline bool produces_signed_fraction(int opcode) {
  return opcode == 0x35;
}

inline InstructionEffects instruction_effects(const IrOp& op) {
  const auto observe = interaction(op);
  if (observe.opaque && (!op.meta.compiler_scheduled || op.meta.manual_interaction))
    return {observe};
  if (op.kind == IrKind::Label)
    return {observe, StackEffect::Preserves, X2Effect::Preserves};
  if (op.opcode < 0 || op.opcode > 255)
    return {observe};
  const auto& info = opcode_by_code(op.opcode);
  const bool draw = op.kind == IrKind::Plain && op.opcode == 0x3b;
  return {observe,        info.stack_effect,
          info.x2_effect, opcode_saves_physical_x1(op.opcode),
          draw,           draw || (op.kind == IrKind::Plain && op.opcode == 0x0d)};
}

// Validate the instruction and its provenance before applying the common
// six-lane transfer. Raw code, decimal entry, random and control transfers
// require their own proofs. A draw can depend on Y even when X is equal.
inline StackValueEqualityTransfer transfer_ir_stack(StackValueEqualityState& state,
                                                    const IrOp& op) {
  const auto effect = instruction_effects(op);
  // A fixed compiler schedule may be interpreted in place. It remains a
  // rewrite barrier. Its raw bit prevents moving its individual operations.
  if ((effect.observation.opaque && (!op.meta.compiler_scheduled || op.meta.manual_interaction)) ||
      effect.draw || effect.observation.trap)
    return StackValueEqualityTransfer::Rejected;
  if (effect.observation.stop)
    return effect.observation.observes_equal_values(state) ? StackValueEqualityTransfer::Converged
                                                           : StackValueEqualityTransfer::Rejected;
  if (op.kind == IrKind::Recall)
    return transfer_stack_value_equality(state, op.opcode, StackValueEqualityStepKind::Recall);
  if (op.kind == IrKind::Store)
    return transfer_stack_value_equality(state, op.opcode, StackValueEqualityStepKind::Store);
  if (op.kind != IrKind::Plain)
    return StackValueEqualityTransfer::Rejected;
  return transfer_stack_value_equality(state, op.opcode, StackValueEqualityStepKind::Plain);
}

} // namespace mkpro::core
