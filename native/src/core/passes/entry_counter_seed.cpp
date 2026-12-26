#include "mkpro/core/passes/entry_counter_seed.hpp"

#include "mkpro/core/emit/lowering_context.hpp"
#include "mkpro/core/passes/cfg.hpp"
#include "mkpro/core/stack_value_equivalence.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace mkpro::core::passes {
namespace {

// Removing a recall at entry loses a push, and adding a setup word can
// change every initial stack lane. Require complete convergence even on
// the first iteration, before any use of an unequal operand or X2.
bool independent_prefix(const std::vector<IrOp>& ops, const ControlFlowGraph& cfg,
                        std::size_t first) {
  struct Cursor {
    std::size_t pc;
    StackValueEqualityState state;
    bool digit_lifts;
  };
  StackValueEqualityState unknown;
  unknown.stack_equal.fill(false);
  unknown.x1_equal = unknown.x2_equal = false;
  std::vector<Cursor> pending{{first, unknown, false}};
  std::vector<std::array<std::uint64_t, 2>> seen(ops.size());
  while (!pending.empty()) {
    auto [pc, state, lifts] = pending.back();
    pending.pop_back();
    if (pc >= ops.size() || pc < first)
      return false;
    auto& visited = seen[pc][lifts ? 1 : 0];
    const auto bit = std::uint64_t{1} << stack_value_equality_key(state);
    if (visited & bit)
      continue;
    visited |= bit;
    const auto& op = ops[pc];
    if (op.kind == IrKind::CondJump || op.kind == IrKind::Jump) {
      if (op.kind == IrKind::CondJump && !state.stack_equal[0])
        return false;
      lifts = false;
    } else if (op.kind != IrKind::Label) {
      StackValueEqualityTransfer step;
      if (op.kind == IrKind::Plain && op.opcode >= 0 && op.opcode <= 9 && lifts) {
        step = transfer_decimal_digit_equality(state, false);
        lifts = false;
      } else {
        StackValueEqualityStepKind kind;
        if (op.kind == IrKind::Recall)
          kind = StackValueEqualityStepKind::Recall;
        else if (op.kind == IrKind::Plain &&
                 (op.opcode == 0x0e || op.opcode == 0x14 || op.opcode == 0x25 ||
                  op.opcode == 0x35))
          kind = StackValueEqualityStepKind::Plain;
        else
          return false;
        step = transfer_stack_value_equality(state, op.opcode, kind);
        lifts = op.kind == IrKind::Recall || op.opcode == 0x14;
      }
      if (step == StackValueEqualityTransfer::Rejected)
        return false;
      if (step == StackValueEqualityTransfer::Converged)
        continue;
    }
    if (cfg.edges[pc].empty())
      return false;
    for (const auto& edge : cfg.edges[pc])
      pending.push_back({static_cast<std::size_t>(edge.target), state, lifts});
  }
  return true;
}

// Source and counter agree at program entry and immediately after the
// producer. Between producer and copy the new counter must not be used.
// After FL the copy cannot be skipped until the source is written again.
bool carried_on_all_edges(const std::vector<IrOp>& ops, const ControlFlowGraph& cfg,
                          std::size_t copy, std::size_t producer) {
  enum Phase : unsigned { Seeded, Ready, Consumed };
  std::vector<std::pair<std::size_t, Phase>> pending{{0, Seeded}};
  std::vector<unsigned> seen(ops.size());
  bool carried = false;
  while (!pending.empty()) {
    auto [pc, phase] = pending.back();
    pending.pop_back();
    if (pc >= ops.size())
      return false;
    if (seen[pc] & (1U << phase))
      continue;
    seen[pc] |= 1U << phase;
    if (pc == copy) {
      if (phase == Consumed)
        return false;
      phase = Ready;
    } else if (pc == producer) {
      phase = Seeded;
    } else if (ops[pc].kind == IrKind::Loop &&
               loop_counter_register(ops[pc].counter) == ops[copy].register_name) {
      if (phase == Seeded)
        return false;
      phase = Consumed;
      carried = true;
    }
    for (const auto& edge : cfg.edges[pc])
      pending.emplace_back(static_cast<std::size_t>(edge.target), phase);
  }
  return carried && seen[producer] != 0;
}

} // namespace

std::optional<PreloadReport> seed_entry_counter(std::vector<MachineItem>& items,
                                                 const LoweringContext& context,
                                                 const CompileOptions& options) {
  const auto head = std::find_if(items.begin(), items.end(), [](const auto& item) {
    return item.kind != MachineItemKind::Label;
  });
  if (head == items.end() || head->opcode < 0x60 || head->opcode > 0x6e ||
      items.end() - head < 3 || head[1].opcode < 0x40 || head[1].opcode > 0x43 ||
      context.provisional_logical_register_allocation || context.apply_forced_logical_register_indices)
    return std::nullopt;
  const auto ops = raise_machine_to_ir(items, context.feature_profile);
  const auto first = static_cast<std::size_t>(head - items.begin());
  const auto copy = first + 1;
  if (ops.size() <= copy + 1 || ops[first].kind != IrKind::Recall ||
      ops[copy].kind != IrKind::Store || ops[copy + 1].kind != IrKind::Recall ||
      !ops[first].meta.roles.empty() || !ops[copy].meta.roles.empty())
    return std::nullopt;
  const auto& source = ops[first].register_name;
  const auto& counter = ops[copy].register_name;
  if (source == counter || options.preloaded_constant_registers.contains(counter))
    return std::nullopt;

  // Only a literal, independently owned state word may seed a scratch
  // counter. Do not copy a register-allocation preference, a keyboard input
  // or an expression whose evaluation could differ in setup.
  std::string initial;
  for (const auto& [name, field] : context.state_fields) {
    const auto home = context.registers.find(name);
    if (home == context.registers.end())
      continue;
    if (home->second == counter)
      return std::nullopt;
    if (home->second != source)
      continue;
    if (!initial.empty() || !field || !field->initial || field->initial_stack || field->bank)
      return std::nullopt;
    initial = *field->initial;
  }
  if (initial.empty() || initial.size() > 8 || initial.front() == '0' ||
      initial.find_first_not_of("0123456789") != std::string::npos)
    return std::nullopt;

  std::optional<std::size_t> producer;
  for (std::size_t i = 0; i < ops.size(); ++i) {
    const auto& op = ops[i];
    if ((op.meta.raw && !op.meta.compiler_scheduled) || op.meta.manual_interaction ||
        op.meta.logical_register_analysis || op.target_meta.formal_opcode ||
        op.meta.indirect_flow_targets || op.meta.indirect_flow_formal_targets ||
        op.register_name == "f" || op.procedure_boundary ||
        (op.register_name == counter && i != copy && op.kind != IrKind::Loop))
      return std::nullopt;
    switch (op.kind) {
    case IrKind::Store:
      if (op.register_name == source) {
        if (producer || op.meta.raw)
          return std::nullopt;
        producer = i;
      }
      break;
    case IrKind::CondJump:
    case IrKind::Jump:
    case IrKind::Loop:
      if (!std::holds_alternative<std::string>(op.target) ||
          (op.kind == IrKind::Loop && loop_counter_register(op.counter) == source))
        return std::nullopt;
      break;
    case IrKind::Recall:
    case IrKind::Label:
      break;
    case IrKind::Plain:
      if (op.opcode == 0x29 && op.meta.stop_disposition != StopDisposition::Terminal)
        return std::nullopt;
      break;
    case IrKind::Stop:
      if (op.meta.stop_disposition != StopDisposition::Terminal)
        return std::nullopt;
      break;
    default:
      return std::nullopt;
    }
  }
  if (!producer)
    return std::nullopt;
  const auto cfg = build_control_flow_graph(ops, {.terminal_stop_fallthrough = false});
  if (!cfg.targets_are_exact() || !carried_on_all_edges(ops, cfg, copy, *producer) ||
      !independent_prefix(ops, cfg, copy + 1))
    return std::nullopt;

  // Insert before any labels on the successor so that only execution of
  // the source store reaches the duplicate. Both stores leave X intact.
  auto out = ops;
  auto duplicate = ops[copy];
  duplicate.meta.comment = "seed next loop counter";
  duplicate.meta.source_line = ops[*producer].meta.source_line;
  out.insert(out.begin() + static_cast<std::ptrdiff_t>(*producer + 1), std::move(duplicate));
  out.erase(out.begin() + static_cast<std::ptrdiff_t>(first),
            out.begin() + static_cast<std::ptrdiff_t>(copy + 1));
  items = lower_ir_to_machine(out);
  PreloadReport seed;
  seed.register_name = counter;
  seed.value = initial;
  seed.lowered_data_value = initial;
  return seed;
}

} // namespace mkpro::core::passes
