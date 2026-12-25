#include "mkpro/core/passes/store_recall_peephole.hpp"

#include "mkpro/core/passes/recall_removal.hpp"
#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/passes/cfg.hpp"
#include "mkpro/core/passes/liveness_analysis.hpp"
#include "mkpro/core/passes/outline.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core::passes {
namespace {

bool private_operand(const IrOp& op) {
  return !has_rewrite_barrier(op) && !is_display_focus_sensitive(op) &&
         !op.procedure_boundary && !op.meta.manual_interaction &&
         op.meta.roles.empty() && op.target_meta.roles.empty() &&
         op.meta.semantic_call_origins.empty() && op.semantic.empty() &&
         !op.meta.logical_register_analysis;
}

bool direct_load(const IrOp& op) {
  return op.kind == IrKind::Recall && op.opcode >= 0x60 && op.opcode <= 0x6e;
}

bool direct_store(const IrOp& op) {
  return op.kind == IrKind::Store && op.opcode >= 0x40 && op.opcode <= 0x4e;
}

bool same_home(const IrOp& a, const IrOp& b) {
  return (a.opcode & 15) == (b.opcode & 15) && a.register_name == b.register_name &&
         a.meta.logical_register_name == b.meta.logical_register_name;
}

// A lift duplicates X. One subsequent recall transports that pair to Y/Z;
// unary operations after the recall leave the pair alone. Do not look
// through a label or use an assumption about the incoming stack.
bool equal_yz_on_entry(const std::vector<IrOp>& ops, std::size_t entry) {
  while (entry > 0) {
    const auto& op = ops[--entry];
    if (direct_load(op)) {
      if (entry == 0 || !private_operand(op))
        return false;
      const auto& previous = ops[entry - 1];
      // The lift itself may be the last instruction of a protected
      // display. It stays in place and we need not inspect its input.
      return previous.kind == IrKind::Plain && previous.opcode == 0x0e;
    }
    if (op.kind != IrKind::Plain || !private_operand(op) ||
        analyze_x2_stack_effect(op).stack_effect != StackEffect::Preserves)
      return false;
  }
  return false;
}

// Store r; f(X); recall r; combine; store r
//   -> Enter; f(X); combine; store r
// The saved X must survive below the entire expression. Count actual
// lifts, not instructions: adjacent digits build one operand. The first
// recall closes entry and synchronizes X2 after both Store and Enter.
bool carry_saved_x(std::vector<IrOp>& ops, std::size_t start) {
  const auto& save = ops[start];
  if (!direct_store(save) || !private_operand(save) || !direct_load(ops[start + 1]))
    return false;

  int depth = 0;
  int peak = 0;
  bool digits = false;
  for (std::size_t i = start + 1; i + 2 < ops.size(); ++i) {
    const auto& op = ops[i];
    if (!private_operand(op))
      return false;
    if (direct_load(op) && (op.opcode & 15) == (save.opcode & 15)) {
      if (depth != 0 || i == start + 1 || !same_home(save, op))
        return false;
      // A swap after the recall already asks for the carried order.
      // Otherwise only commutative, Y-dropping arithmetic is eligible.
      const bool swap = ops[i + 1].kind == IrKind::Plain && ops[i + 1].opcode == 0x14;
      const std::size_t join = i + (swap ? 2U : 1U);
      if (join + 1 >= ops.size() || (swap && !private_operand(ops[i + 1])))
        return false;
      const auto& combine = ops[join];
      const auto& kill = ops[join + 1];
      if (!private_operand(combine) || combine.kind != IrKind::Plain ||
          combine.opcode < 0x10 || combine.opcode > 0x13 ||
          (!swap && combine.opcode != 0x10 && combine.opcode != 0x12) ||
          !direct_store(kill) || !private_operand(kill) || !same_home(save, kill))
        return false;

      // One extra lift replicates Y instead of Z at the bottom of the
      // stack. Two can also change Y. The result is identical, but the
      // last operand (X1) and the missing recall's X2 need separate proof.
      const bool deep_equal = peak == 1 && equal_yz_on_entry(ops, start);
      StackValueEqualityState after;
      after.stack_equal = {true, peak == 1, deep_equal, deep_equal};
      after.x1_equal = swap;
      after.x2_equal = false;
      if (!prove_ir_stack_entry_equality(ops, join + 1, after))
        return false;

      IrOp lift;
      lift.opcode = 0x0e;
      lift.meta.mnemonic = opcode_by_code(lift.opcode).name;
      lift.meta.source_line = save.meta.source_line;
      lift.meta.comment = "carry saved operand";
      lift.procedure_name = save.procedure_name;
      lift.hidden = save.hidden;
      ops[start] = std::move(lift);
      ops.erase(ops.begin() + static_cast<std::ptrdiff_t>(i),
                ops.begin() + static_cast<std::ptrdiff_t>(join));
      return true;
    }

    if (direct_load(op)) {
      ++depth;
    } else if (op.kind != IrKind::Plain) {
      return false;
    } else if (op.opcode >= 0 && op.opcode <= 9) {
      if (!digits)
        ++depth;
    } else if (op.opcode >= 0x10 && op.opcode <= 0x13) {
      if (depth == 0)
        return false;
      --depth;
    } else if (op.opcode != 0x31 && op.opcode != 0x32 && op.opcode != 0x34 &&
               op.opcode != 0x35 && op.opcode != 0x22) {
      // No entry edits, random draws, X1/X2 restores, rotations or
      // operators which retain Y. Only single-input math is left.
      return false;
    }
    digits = op.kind == IrKind::Plain && op.opcode >= 0 && op.opcode <= 9;
    peak = std::max(peak, depth);
    if (peak > 2)
      return false; // the saved operand would fall out of T
  }
  return false;
}

int carry_saved_operands(std::vector<IrOp>& ops) {
  // Labels cannot occur inside a window. Require all control transfers
  // to be symbolic so there is no other way into its interior.
  if (has_numeric_outline_flow_target(ops) ||
      std::any_of(ops.begin(), ops.end(), [](const IrOp& op) {
        return op.target_meta.formal_opcode || op.kind == IrKind::OrphanAddress ||
               op.kind == IrKind::IndirectJump || op.kind == IrKind::IndirectCall ||
               op.kind == IrKind::IndirectCondJump || op.meta.manual_interaction ||
               (op.opcode == 0x29 && op.meta.stop_disposition != StopDisposition::Terminal);
      }))
    return 0;
  int count = 0;
  for (std::size_t i = 0; i + 4 < ops.size(); ++i)
    if (carry_saved_x(ops, i))
      ++count;
  return count;
}

// Trace a demanded stack lane back to the stores of the same word. A
// guard may itself be an expression: for instance, a subtraction exposes
// its old Z as Y. No need for the arms to be adjacent or equally long.
using Predecessors = std::vector<std::vector<std::size_t>>;

std::vector<std::size_t> saved_in_y(const std::vector<IrOp>& ops, const Predecessors& pred,
                                    std::size_t load) {
  std::vector<std::pair<std::size_t, unsigned>> pending{{load, 1}};
  std::vector<unsigned> seen(ops.size(), 0);
  std::vector<std::size_t> saves;
  while (!pending.empty()) {
    const auto [i, lane] = pending.back();
    pending.pop_back();
    if (i == 0 || pred[i].empty())
      return {};
    if (seen[i] & (1U << lane))
      continue;
    seen[i] |= 1U << lane;
    for (const auto p : pred[i]) {
      const auto& op = ops[p];
      if (p >= i || !private_operand(op) || (op.kind == IrKind::Label && !op.hidden))
        return {};
      unsigned before = lane;
      if (direct_store(op) && (op.opcode & 15) == (ops[load].opcode & 15)) {
        // The unconditional recall after the store closes entry and
        // synchronizes X2 with the same X even if the store is removed.
        if (lane != 0 || !same_home(op, ops[load]) || !direct_load(ops[p + 1]) ||
            !private_operand(ops[p + 1]))
          return {};
        saves.push_back(p);
        continue;
      }
      if (direct_load(op) || (op.kind == IrKind::Plain && op.opcode >= 0 && op.opcode <= 9)) {
        // Do not guess whether a digit lifts X at a join or after Enter.
        const bool digit = op.kind == IrKind::Plain;
        const bool extends = digit && p && ops[p - 1].kind == IrKind::Plain &&
                             ops[p - 1].opcode >= 0 && ops[p - 1].opcode <= 9;
        if (!extends) {
          if (lane == 0 || (digit && (!p || !direct_load(ops[p - 1]))))
            return {};
          before = lane - 1;
        }
      } else if (op.kind == IrKind::Plain && op.opcode >= 0x10 && op.opcode <= 0x13) {
        if (lane == 0)
          return {};
        before = std::min(lane + 1, 3U);
      } else if (op.kind == IrKind::Plain && op.opcode == 0x14) {
        if (lane < 2)
          before = 1 - lane;
      } else if (op.kind == IrKind::Plain && op.opcode == 0x25) {
        before = (lane + 1) % 4;
      } else if (op.kind != IrKind::Label && op.kind != IrKind::CondJump &&
                 op.kind != IrKind::Jump && !direct_store(op)) {
        if (lane == 0 || op.kind != IrKind::Plain ||
            analyze_x2_stack_effect(op).stack_effect != StackEffect::Preserves)
          return {};
      }
      pending.emplace_back(p, before);
    }
  }
  return saves;
}

bool typed_terminal(const IrOp& op) {
  return !op.meta.raw && op.meta.stop_disposition == StopDisposition::Terminal &&
         ((op.kind == IrKind::Stop && op.opcode == 0x50) ||
          (op.kind == IrKind::Plain && op.opcode == 0x29)) &&
         std::find(op.meta.roles.begin(), op.meta.roles.end(), kTypedDisplayObservationRole) !=
             op.meta.roles.end();
}

// Exchange instead of pushing a copy of Y preserves both X and Y. Prove
// that the other four values converge before any observation. A fixed
// schedule is read-only: interpret its operations, never move or edit them.
bool exchange_converges(const std::vector<IrOp>& ops, const ControlFlowGraph& graph,
                        std::size_t load) {
  StackValueEqualityState initial;
  initial.stack_equal = {true, true, false, false};
  initial.x1_equal = false;
  initial.x2_equal = false;
  std::vector<std::pair<std::size_t, StackValueEqualityState>> pending{{load + 1, initial}};
  std::vector<std::uint64_t> seen(ops.size(), 0);
  while (!pending.empty()) {
    auto [i, state] = pending.back();
    pending.pop_back();
    if (i >= ops.size() || i == load)
      return false;
    const auto bit = std::uint64_t{1} << stack_value_equality_key(state);
    if (seen[i] & bit)
      continue;
    seen[i] |= bit;
    const auto& op = ops[i];
    if (typed_terminal(op)) {
      // The compiler-owned terminal contract observes X and Y. There
      // is no resume; never project an untyped stop or a resumable trap.
      if (!state.stack_equal[0] || !state.stack_equal[1] || !state.x1_equal || !state.x2_equal)
        return false;
      continue;
    }
    if (op.kind == IrKind::CondJump) {
      if (!state.stack_equal[0])
        return false;
    } else if (op.kind != IrKind::Label && op.kind != IrKind::Jump) {
      StackValueEqualityStepKind kind;
      if (direct_load(op))
        kind = StackValueEqualityStepKind::Recall;
      else if (direct_store(op))
        kind = StackValueEqualityStepKind::Store;
      else if (op.kind == IrKind::Plain &&
               ((op.opcode >= 0x10 && op.opcode <= 0x26) || op.opcode == 0x31 ||
                op.opcode == 0x32 || op.opcode == 0x34 || op.opcode == 0x35))
        kind = StackValueEqualityStepKind::Plain;
      else
        return false;
      const auto transfer = transfer_stack_value_equality(state, op.opcode, kind);
      if (transfer == StackValueEqualityTransfer::Rejected)
        return false;
      if (transfer == StackValueEqualityTransfer::Converged)
        continue;
    }
    if (graph.edges[i].empty())
      return false;
    for (const auto& edge : graph.edges[i])
      pending.emplace_back(static_cast<std::size_t>(edge.target), state);
  }
  return true;
}

int forward_guarded_operands(std::vector<IrOp>& ops) {
  if (ops.empty() || has_numeric_outline_flow_target(ops))
    return 0;
  unsigned stores = 0;
  unsigned candidates = 0;
  for (const auto& op : ops) {
    if (op.meta.manual_interaction || op.meta.logical_register_analysis ||
        op.target_meta.formal_opcode || op.kind == IrKind::OrphanAddress ||
        op.kind == IrKind::Call || op.kind == IrKind::Return ||
        op.kind == IrKind::IndirectCall || op.kind == IrKind::IndirectCondJump ||
        op.kind == IrKind::IndirectJump ||
        (op.meta.raw && !op.meta.compiler_scheduled) ||
        ((op.opcode == 0x29 || op.kind == IrKind::Stop) && !typed_terminal(op)))
      return 0;
    if (direct_store(op))
      stores |= 1U << (op.opcode & 15);
    if (direct_load(op))
      candidates |= stores & (1U << (op.opcode & 15));
  }
  if (!candidates)
    return 0;
  const auto graph = build_control_flow_graph(ops);
  if (!graph.targets_are_exact())
    return 0;
  Predecessors pred(ops.size());
  for (std::size_t i = 0; i < ops.size(); ++i) {
    if (graph.edges[i].empty() && !typed_terminal(ops[i]))
      return 0; // external exit can expose the register bank
    for (const auto& e : graph.edges[i])
      pred[static_cast<std::size_t>(e.target)].push_back(i);
  }
  for (std::size_t i = 0; i + 1 < ops.size(); ++i) {
    const auto& load = ops[i];
    if (!direct_load(load) || load.register_name.empty() ||
        !(candidates & (1U << (load.opcode & 15))) ||
        !private_operand(load))
      continue;
    auto saves = saved_in_y(ops, pred, i);
    if (saves.empty() || !exchange_converges(ops, graph, i))
      continue;
    auto candidate = ops;
    IrOp exchange;
    exchange.opcode = 0x14;
    exchange.meta.mnemonic = opcode_by_code(exchange.opcode).name;
    exchange.meta.comment = "select stack operand";
    exchange.meta.source_line = load.meta.source_line;
    exchange.procedure_name = load.procedure_name;
    exchange.hidden = load.hidden;
    candidate[i] = std::move(exchange);
    // Recompute liveness with only the use changed. A second read on
    // any successor, including an indirect alias, keeps its store alive.
    const auto live = compute_liveness(candidate);
    if (!live.control_flow_targets_are_exact ||
        std::any_of(saves.begin(), saves.end(), [&](std::size_t p) {
          return live.live_out[p].contains(load.register_name);
        }))
      continue;
    std::sort(saves.rbegin(), saves.rend());
    for (auto p : saves)
      candidate.erase(candidate.begin() + static_cast<std::ptrdiff_t>(p));
    ops = std::move(candidate);
    return static_cast<int>(saves.size());
  }
  return 0;
}

PassResult guarded_stack_operand_forwarding(const std::vector<IrOp>& ops, const PassContext&) {
  PassResult result{.ops = ops};
  const int forwarded = forward_guarded_operands(result.ops);
  if (forwarded > 0) {
    result.applied += forwarded;
    result.optimizations.push_back(AppliedOptimization{
        .name = "guarded-stack-operand-forwarding",
        .detail = "Removed " + std::to_string(forwarded) +
                  " dead store(s) by carrying a selected operand in Y along every incoming path.",
    });
  }
  return result;
}

int schedule_stable_selector_before_operand(std::vector<IrOp>& ops) {
  if (has_numeric_outline_flow_target(ops))
    return 0;
  int applied = 0;
  for (std::size_t index = 0; index + 6U < ops.size(); ++index) {
    const auto& operand = ops[index];
    const auto& selector_value = ops[index + 1U];
    const auto& selector_store = ops[index + 2U];
    const auto& discard_selector = ops[index + 3U];
    const auto& indexed = ops[index + 4U];
    const auto& binary = ops[index + 5U];
    const auto direct_recall = [](const IrOp& op) {
      return op.kind == IrKind::Recall && op.opcode >= 0x60 && op.opcode <= 0x6e;
    };
    if (!direct_recall(operand) || !direct_recall(selector_value) ||
        selector_store.kind != IrKind::Store || selector_store.opcode < 0x47 ||
        selector_store.opcode > 0x4e ||
        operand.register_name == selector_store.register_name ||
        discard_selector.kind != IrKind::Plain || discard_selector.opcode != 0x25 ||
        indexed.kind != IrKind::IndirectRecall || indexed.opcode < 0xd7 ||
        indexed.opcode > 0xde || indexed.register_name != selector_store.register_name ||
        !known_indirect_memory_targets(indexed).has_value() ||
        binary.kind != IrKind::Plain || binary.opcode < 0x37 || binary.opcode > 0x39)
      continue;
    const auto begin = ops.begin() + static_cast<std::ptrdiff_t>(index);
    if (std::any_of(begin, begin + 6, [](const IrOp& op) {
          return has_rewrite_barrier(op) || is_display_focus_sensitive(op) ||
                 !op.meta.roles.empty() || !op.target_meta.roles.empty() ||
                 !op.semantic.empty();
        }))
      continue;

    // Recall operand; recall index; store selector; rotate; indirect recall;
    // bitwise op. Prepare the selector first and swap the two bitwise inputs.
    // Stable R7..RE does not mutate on recall, and cannot alias the operand's
    // source. The bitwise result and memory agree, but the retained stack and
    // last-X values do not: prove they converge before any observation.
    StackValueEqualityState after;
    after.stack_equal = {true, false, false, false};
    after.x1_equal = false;
    after.x2_equal = false;
    if (!prove_ir_stack_entry_equality(ops, index + 6U, after))
      continue;
    const std::array<IrOp, 5> reordered{
        selector_value, selector_store, indexed, operand, binary};
    std::copy(reordered.begin(), reordered.end(), begin);
    ops.erase(begin + 5);
    ++applied;
    index += 4U;
  }
  return applied;
}

} // namespace

PassResult store_recall_peephole(const std::vector<IrOp>& ops, const PassContext& context) {
  (void)context;

  PassResult result = run_recall_removal_pass(
      ops,
      RecallRemovalReport{
          .name = "store-recall-peephole",
          .detail = [](int count) {
            return "Dropped " + std::to_string(count) +
                   " redundant П->X immediately after X->П to the same register.";
          },
      },
      [&](RecallRemovalEngine& engine) {
        for (std::size_t index = 0; index < ops.size(); ++index) {
          const IrOp& current = ops.at(index);
          const std::optional<std::string> stored_register =
              stored_current_x_value_register(current);
          if (!stored_register.has_value() || index + 1U >= ops.size())
            continue;

          const std::optional<std::string> recalled_register =
              removable_recall_value_register(ops.at(index + 1U));
          if (!recalled_register.has_value())
            continue;

          RecallRemovalPlanOverrides overrides;
          overrides.require_value_proof = *stored_register != *recalled_register;
          const std::optional<RecallRemovalStackSchedulerPlan> removal_plan =
              engine.plan(static_cast<int>(index + 1U), overrides);
          const bool value_proves_in_x =
              removal_plan.has_value() && removal_plan->analysis.value_proof.has_value() &&
              removal_plan->analysis.value_proof->in_x;
          if ((*stored_register == *recalled_register || value_proves_in_x) &&
              removal_plan.has_value() && removal_plan->removable) {
            engine.remove(static_cast<int>(index + 1U), *removal_plan);
          }
        }
      });
  const int carried = carry_saved_operands(result.ops);
  if (carried > 0) {
    result.applied += carried;
    result.optimizations.push_back(AppliedOptimization{
        .name = "stack-carried-saved-operand",
        .detail = "Kept " + std::to_string(carried) +
                  " single-use operand(s) under balanced arithmetic instead of storing and reloading.",
    });
  }
  const int scheduled = schedule_stable_selector_before_operand(result.ops);
  if (scheduled > 0) {
    result.applied += scheduled;
    result.optimizations.push_back(AppliedOptimization{
        .name = "stable-indirect-selector-operand-scheduling",
        .detail = "Prepared " + std::to_string(scheduled) +
                  " stable indirect selector(s) before a commutative bitwise operand, "
                  "saving one rotation each; proved memory/result equality and "
                  "Y/Z/T/X1/X2 convergence before observation.",
    });
  }
  return result;
}

IrPass guarded_stack_operand_forwarding_pass() {
  return IrPass{
      .name = "guarded-stack-operand-forwarding",
      .run = guarded_stack_operand_forwarding,
      .layout_safe = false,
  };
}

IrPass store_recall_peephole_pass() {
  return IrPass{
      .name = "store-recall-peephole",
      .run = store_recall_peephole,
      .layout_safe = false,
  };
}

} // namespace mkpro::core::passes
