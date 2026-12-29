#include "mkpro/core/passes/preloaded_indirect_flow.hpp"

#include "mkpro/core/formal_address.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/indirect_read_observability.hpp"
#include "mkpro/core/opcodes.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace mkpro::core::passes {

// On MK-61 a direct test synchronizes X2 with X on fallthrough. The
// indirect test preserves the old X2. A following dot observes this even
// when the indirect selector and both destinations are otherwise exact.
bool clobbers_pending_dot(const std::vector<IrOp>& ops, std::size_t index) {
  if (ops[index].kind != IrKind::CondJump)
    return false;
  ++index;
  while (index < ops.size() && ops[index].kind == IrKind::Label)
    ++index;
  return index < ops.size() && ops[index].kind == IrKind::Plain && ops[index].opcode == 0x0a;
}

namespace {

constexpr std::array<std::string_view, 8> kStableRegisters = {
    "7", "8", "9", "a", "b", "c", "d", "e",
};

struct SelectorPlan {
  std::string register_name;
  std::string selector_value;
  bool super_dark = false;
  bool existing_constant = false;
};

struct EligibleTarget {
  int target = 0;
  std::string selector_value;
  bool super_dark = false;
  std::vector<int> indices;
};

struct RuntimeCallTarget {
  int target = 0;
  std::vector<int> indices;
  int insert_index = 0;
  int insert_address = 0;
};

struct RuntimeCallPlan {
  int target = 0;
  std::string register_name;
  std::set<int> indices;
  int insert_index = 0;
  bool reuses_phase_selector = false;
};

struct RuntimeSelectorLiveRange {
  int first = 0;
  int last = 0;
  bool isolated_leaf_phase = false;
};

IrMeta clone_meta(IrMeta meta, const std::string& comment) {
  if (meta.comment.has_value() && !meta.comment->empty()) {
    meta.comment = *meta.comment + "; " + comment;
  } else {
    meta.comment = comment;
  }
  return meta;
}

bool has_role(const std::vector<CellRole>& roles, std::string_view role) {
  return std::find(roles.begin(), roles.end(), role) != roles.end();
}

bool call_consumes_current_x(const IrOp& op) {
  return has_role(op.meta.roles, "x-argument-call") ||
         has_role(op.meta.roles, "statement-proc-call");
}

void restore_statement_proc_call_comment(IrMeta& meta) {
  constexpr std::string_view kCallFunctionPrefix = "call function";
  if (!has_role(meta.roles, "statement-proc-call") || !meta.comment.has_value() ||
      !meta.comment->starts_with(kCallFunctionPrefix)) {
    return;
  }
  meta.comment = "proc call" + meta.comment->substr(kCallFunctionPrefix.size());
}

std::set<std::string> used_registers(const std::vector<IrOp>& ops,
                                     bool include_indirect_data = true) {
  std::set<std::string> used;
  for (const IrOp& op : ops) {
    if (op.kind == IrKind::Store || op.kind == IrKind::Recall ||
        op.kind == IrKind::IndirectStore || op.kind == IrKind::IndirectRecall ||
        op.kind == IrKind::IndirectJump || op.kind == IrKind::IndirectCall ||
        op.kind == IrKind::IndirectCondJump) {
      used.insert(op.register_name);
    }
    // An indexed access also observes or overwrites its possible data cells.
    // Missing target information means that no stable register is globally spare.
    if (include_indirect_data &&
        (op.kind == IrKind::IndirectStore || op.kind == IrKind::IndirectRecall)) {
      const auto targets = known_indirect_memory_targets(op);
      if (targets.has_value())
        used.insert(targets->begin(), targets->end());
      else
        for (const std::string_view name : kStableRegisters)
          used.insert(std::string(name));
    }
  }
  return used;
}

std::set<std::string> reserved_preloaded_registers(
    const std::map<std::string, std::string>& preloaded) {
  std::set<std::string> reserved;
  for (const auto& [register_name, value] : preloaded) {
    (void)value;
    reserved.insert(register_name);
  }
  return reserved;
}

bool register_is_overwritten(const std::vector<IrOp>& ops, const std::string& register_name) {
  for (const IrOp& op : ops) {
    if (op.kind == IrKind::Store && op.register_name == register_name)
      return true;
    if (op.kind != IrKind::IndirectStore)
      continue;
    const std::optional<std::set<std::string>> targets = known_indirect_memory_targets(op);
    if (!targets.has_value() || targets->contains(register_name))
      return true;
  }
  return false;
}

AddressSpaceModel address_space_model_for_context(const PassContext& context) {
  return address_space_model_for_feature_profile(
      effective_optimizer_feature_profile(context.options));
}

std::map<int, SelectorPlan> existing_constant_selector_plans(
    const std::vector<IrOp>& ops, const std::map<std::string, std::string>& preloaded,
    AddressSpaceModel model) {
  std::map<int, SelectorPlan> plans;
  for (const std::string_view register_view : kStableRegisters) {
    const std::string register_name(register_view);
    const auto value = preloaded.find(register_name);
    if (value == preloaded.end() || register_is_overwritten(ops, register_name))
      continue;
    const std::optional<mkpro::core::IndirectAddressEvaluation> evaluated =
        mkpro::core::evaluate_indirect_address(register_name, value->second,
                                               mkpro::core::IndirectOperationKind::Flow, model);
    if (!evaluated.has_value() || !evaluated->actual_flow_target.has_value() ||
        !indirect_writeback_preserves_literal_value(*evaluated, value->second))
      continue;
    const int target = *evaluated->actual_flow_target;
    if (target < 0 || target > official_program_last_address(model) || plans.contains(target))
      continue;
    plans[target] = SelectorPlan{
        .register_name = register_name,
        .selector_value = value->second,
        .super_dark =
            evaluated->super_dark.has_value() && evaluated->super_dark->entry_address == target,
        .existing_constant = true,
    };
  }
  return plans;
}

std::optional<int> numeric_flow_target(const IrOp& op, int official_last) {
  if (op.kind != IrKind::Jump && op.kind != IrKind::Call && op.kind != IrKind::CondJump &&
      op.kind != IrKind::Loop) {
    return std::nullopt;
  }
  const auto* target = std::get_if<int>(&op.target);
  if (target == nullptr || *target < 0 || *target > official_last)
    return std::nullopt;
  return *target;
}

std::optional<int> branch_target(const IrOp& op, int official_last) {
  if (op.kind != IrKind::Jump && op.kind != IrKind::Call && op.kind != IrKind::CondJump)
    return std::nullopt;
  if (op.target_meta.formal_opcode.has_value())
    return std::nullopt;
  if (std::find(op.target_meta.roles.begin(), op.target_meta.roles.end(), "formal-address") !=
      op.target_meta.roles.end()) {
    return std::nullopt;
  }
  return numeric_flow_target(op, official_last);
}

int max_numeric_flow_target(const std::vector<IrOp>& ops, int official_last) {
  int max_target = -1;
  for (const IrOp& op : ops) {
    const std::optional<int> target = numeric_flow_target(op, official_last);
    if (target.has_value() && *target > max_target)
      max_target = *target;
  }
  return max_target;
}

std::vector<int> address_by_index(const std::vector<IrOp>& ops) {
  std::vector<int> addresses;
  addresses.reserve(ops.size());
  int address = 0;
  for (const IrOp& op : ops) {
    addresses.push_back(address);
    address += cells_per_op(op);
  }
  return addresses;
}

const IrOp* op_at_address(const std::vector<IrOp>& ops, const std::vector<int>& addresses,
                          int address) {
  for (std::size_t index = 0; index < ops.size(); ++index) {
    const IrOp& op = ops.at(index);
    if (cells_per_op(op) == 0)
      continue;
    if (addresses.at(index) == address)
      return &op;
  }
  return nullptr;
}

bool has_single_cell_fallthrough(const IrOp* op) {
  if (op == nullptr || cells_per_op(*op) != 1)
    return false;
  return op->kind == IrKind::Plain || op->kind == IrKind::Store ||
         op->kind == IrKind::Recall || op->kind == IrKind::IndirectStore ||
         op->kind == IrKind::IndirectRecall || op->kind == IrKind::Stop;
}

bool is_super_dark_compatible_target(const std::vector<IrOp>& ops,
                                     const std::vector<int>& addresses,
                                     const std::map<std::string, int>& labels, int target) {
  if (target < 48 || target > 53)
    return false;
  const IrOp* entry = op_at_address(ops, addresses, target);
  if (!has_single_cell_fallthrough(entry))
    return false;

  const int continuation_address = target - 47;
  const IrOp* after_entry = op_at_address(ops, addresses, target + 1);
  if (after_entry == nullptr || after_entry->kind != IrKind::Jump)
    return false;
  const std::optional<int> resolved = target_address(after_entry->target, labels);
  return resolved.has_value() && *resolved == continuation_address;
}

std::string uppercase_hex_digit(int value) {
  if (value < 10)
    return std::to_string(value);
  return std::string(1, static_cast<char>('A' + (value - 10)));
}

std::string formal_label_from_ordinal(int ordinal) {
  return uppercase_hex_digit(ordinal / 10) + uppercase_hex_digit(ordinal % 10);
}

std::string formal_label_from_opcode(int opcode) {
  return uppercase_hex_digit(opcode / 16) + uppercase_hex_digit(opcode % 16);
}

SelectorPlan selector_for_target(const std::vector<IrOp>& ops, const std::vector<int>& addresses,
                                 const std::map<std::string, int>& labels, int target,
                                 AddressSpaceModel model) {
  if (is_super_dark_compatible_target(ops, addresses, labels, target)) {
    return SelectorPlan{
        .selector_value = formal_label_from_opcode(0xfa + (target - 48)),
        .super_dark = true,
    };
  }
  // Dark formal aliases (formal_label_from_ordinal) for targets 0..47 decode to
  // the same address as the plain decimal, but they are delivered as a register
  // preload that the runtime/test harness loads RAW (as a number). Only the
  // B/C/D-prefixed aliases (targets 0..27) survive that raw load: an E-prefixed
  // alias ("E0".."E9") parses as exponent notation and throws, and an
  // F-prefixed alias ("F0".."F9") has leading BCD nibble 15 that normalizes away
  // (e.g. "F6" -> 6), so the delivered selector would jump to the wrong address.
  // For targets 28..47 fall back to the raw-stable plain decimal address.
  if (target <= 27) {
    return SelectorPlan{
        .selector_value = formal_label_from_ordinal(target + 112),
        .super_dark = false,
    };
  }
  return SelectorPlan{
      .selector_value = format_official_address(target, model),
      .super_dark = false,
  };
}

int indirect_cond_base(const std::string& condition) {
  if (condition == "!=0")
    return 0x70;
  if (condition == ">=0")
    return 0x90;
  if (condition == "<0")
    return 0xc0;
  return 0xe0;
}

std::string indirect_cond_name(const std::string& condition) {
  if (condition == "==0")
    return "x=0";
  if (condition == "!=0")
    return "x!=0";
  return "x" + condition;
}

IrOp indirect_flow_op(const IrOp& op, const std::string& register_name,
                      const std::string& selector_value, int target, bool super_dark,
                      AddressSpaceModel model) {
  const int offset = register_index(register_name);
  const std::string suffix = "preloaded R" + register_name + "=" + selector_value +
                             " indirect-target=" + std::to_string(target) +
                             (super_dark ? " super-dark" : "") + " indirect flow";
  IrOp result = op;
  // Preserve the deleted direct operand as an opaque command identity whenever
  // it was symbolic. Numeric operands are rebound to the proved final address
  // supplied by the fixed-point layout calculation.
  result.meta.indirect_flow_targets = std::vector<IrTarget>{
      std::holds_alternative<std::string>(op.target) ? op.target : IrTarget{target}};
  result.meta.indirect_flow_formal_targets = noncanonical_indirect_flow_entries(
      evaluate_indirect_address(register_name, selector_value, IndirectOperationKind::Flow, model));
  result.register_name = register_name;
  result.target = 0;
  result.target_meta = {};
  if (op.kind == IrKind::Jump) {
    result.kind = IrKind::IndirectJump;
    result.opcode = 0x80 + offset;
    result.meta.mnemonic = "К БП " + register_name;
  } else if (op.kind == IrKind::Call) {
    result.kind = IrKind::IndirectCall;
    result.opcode = 0xa0 + offset;
    result.meta.mnemonic = "К ПП " + register_name;
  } else {
    result.kind = IrKind::IndirectCondJump;
    result.opcode = indirect_cond_base(op.condition) + offset;
    result.meta.mnemonic = "К " + indirect_cond_name(op.condition) + " " + register_name;
  }
  if (result.kind == IrKind::IndirectCall)
    restore_statement_proc_call_comment(result.meta);
  result.meta = clone_meta(result.meta, suffix);
  return result;
}

std::vector<IrOp> runtime_selector_literal_ops(int target, const std::string& register_name) {
  std::vector<IrOp> result;
  const std::string text = std::to_string(target);
  result.reserve(text.size() + 1U);
  for (const char digit : text) {
    IrOp op;
    op.kind = IrKind::Plain;
    op.opcode = digit - '0';
    op.meta.mnemonic = std::string(1, digit);
    op.meta.comment = "runtime indirect call selector " + text;
    result.push_back(std::move(op));
  }
  IrOp store;
  store.kind = IrKind::Store;
  store.register_name = register_name;
  store.opcode = 0x40 + register_index(register_name);
  store.meta.mnemonic = "X->П " + register_name;
  store.meta.comment = "runtime indirect call selector " + text;
  result.push_back(std::move(store));
  return result;
}

bool op_references_register(const IrOp& op, const std::string& register_name) {
  if (op.kind == IrKind::Store || op.kind == IrKind::Recall ||
      op.kind == IrKind::IndirectStore || op.kind == IrKind::IndirectRecall ||
      op.kind == IrKind::IndirectJump || op.kind == IrKind::IndirectCall ||
      op.kind == IrKind::IndirectCondJump) {
    return op.register_name == register_name;
  }
  return false;
}

std::optional<int> first_op_index_at_address(const std::vector<IrOp>& ops,
                                             const std::vector<int>& addresses, int address) {
  for (std::size_t index = 0; index < ops.size(); ++index) {
    if (cells_per_op(ops.at(index)) == 0)
      continue;
    if (addresses.at(index) == address)
      return static_cast<int>(index);
  }
  return std::nullopt;
}

bool can_borrow_register_for_runtime_selector(const std::vector<IrOp>& ops,
                                              const std::string& register_name, int target_index,
                                              int insert_index, const std::set<int>& selected) {
  for (int index = target_index; index < static_cast<int>(ops.size()); ++index) {
    const IrOp& op = ops.at(static_cast<std::size_t>(index));
    if (has_rewrite_barrier(op))
      return false;
    if (selected.contains(index))
      continue;
    if (index >= insert_index && op_references_register(op, register_name))
      return false;
    if (index < insert_index && op_references_register(op, register_name))
      return false;
  }
  return true;
}

std::optional<int> procedure_end_index(const std::vector<IrOp>& ops, int target_index) {
  for (int index = target_index; index < static_cast<int>(ops.size()); ++index) {
    const IrOp& op = ops.at(static_cast<std::size_t>(index));
    if (op.procedure_boundary == "end")
      return index;
    if (index > target_index && op.procedure_boundary == "start")
      return std::nullopt;
  }
  return std::nullopt;
}

bool runtime_call_target_is_leaf(const std::vector<IrOp>& ops, int target_index) {
  const std::optional<int> boundary_end = procedure_end_index(ops, target_index);
  for (int index = target_index; index < static_cast<int>(ops.size()); ++index) {
    const IrOp& op = ops.at(static_cast<std::size_t>(index));
    if (op.kind == IrKind::Call || op.kind == IrKind::IndirectCall)
      return false;
    if (boundary_end.has_value()) {
      if (index >= *boundary_end)
        return true;
      continue;
    }
    if (op.kind == IrKind::Return)
      return true;
    if (index > target_index && op.procedure_boundary == "start")
      return false;
  }
  return false;
}

bool runtime_call_phase_isolated(
    const std::vector<IrOp>& ops, const std::vector<int>& addresses,
    const std::map<std::string, int>& labels, const RuntimeCallTarget& candidate,
    int target_index) {
  if (candidate.indices.empty() || !runtime_call_target_is_leaf(ops, target_index))
    return false;
  const std::set<int> selected(candidate.indices.begin(), candidate.indices.end());
  const int last_index = candidate.indices.back();
  for (int index = candidate.insert_index; index <= last_index; ++index) {
    const IrOp& op = ops.at(static_cast<std::size_t>(index));
    if (selected.contains(index))
      continue;
    if (op.kind == IrKind::IndirectCall)
      return false;
    if (op.kind != IrKind::Call)
      continue;
    const std::optional<int> target = target_address(op.target, labels);
    if (!target.has_value())
      return false;
    const std::optional<int> called_index = first_op_index_at_address(ops, addresses, *target);
    if (!called_index.has_value() || !runtime_call_target_is_leaf(ops, *called_index))
      return false;
  }
  return true;
}

bool runtime_selector_ranges_overlap(const RuntimeSelectorLiveRange& left,
                                     const RuntimeSelectorLiveRange& right) {
  return left.first <= right.last && right.first <= left.last;
}

std::vector<RuntimeCallPlan> runtime_indirect_call_plans(
    const std::vector<IrOp>& ops, bool break_even, const std::set<std::string>& reserved,
    int official_last) {
  const std::vector<int> addresses = address_by_index(ops);
  const std::map<std::string, int> labels = calculate_label_addresses(ops);
  std::map<int, RuntimeCallTarget> targets;
  for (std::size_t index = 0; index < ops.size(); ++index) {
    const IrOp& op = ops.at(index);
    if (has_rewrite_barrier(op) || op.kind != IrKind::Call || call_consumes_current_x(op))
      continue;
    if (op.target_meta.formal_opcode.has_value() ||
        std::find(op.target_meta.roles.begin(), op.target_meta.roles.end(), "formal-address") !=
            op.target_meta.roles.end()) {
      continue;
    }
    const std::optional<int> target = target_address(op.target, labels);
    const int site_address = addresses.at(index);
    if (!target.has_value() || *target < 0 || *target > official_last ||
        *target >= site_address) {
      continue;
    }
    RuntimeCallTarget& entry = targets[*target];
    if (entry.indices.empty()) {
      entry.target = *target;
      entry.insert_index = static_cast<int>(index);
      entry.insert_address = site_address;
    }
    entry.indices.push_back(static_cast<int>(index));
  }

  std::vector<RuntimeCallTarget> sorted;
  sorted.reserve(targets.size());
  for (const auto& [target, entry] : targets) {
    (void)target;
    sorted.push_back(entry);
  }
  std::sort(sorted.begin(), sorted.end(), [](const RuntimeCallTarget& left,
                                             const RuntimeCallTarget& right) {
    if (left.indices.size() != right.indices.size())
      return left.indices.size() > right.indices.size();
    return left.insert_address < right.insert_address;
  });

  std::vector<RuntimeCallPlan> plans;
  std::map<std::string, std::vector<RuntimeSelectorLiveRange>> assigned_ranges;
  for (const RuntimeCallTarget& candidate : sorted) {
    const int preload_cost = static_cast<int>(std::to_string(candidate.target).size()) + 1;
    const int margin = break_even ? 0 : 2;
    if (static_cast<int>(candidate.indices.size()) <= preload_cost + margin)
      continue;
    const std::set<int> selected(candidate.indices.begin(), candidate.indices.end());
    const std::optional<int> target_index =
        first_op_index_at_address(ops, addresses, candidate.target);
    if (!target_index.has_value())
      continue;
    const RuntimeSelectorLiveRange live_range{
        .first = candidate.insert_index,
        .last = candidate.indices.back(),
        .isolated_leaf_phase = runtime_call_phase_isolated(
            ops, addresses, labels, candidate, *target_index),
    };
    const auto register_available = [&](std::string_view item, bool allow_phase_reuse) {
      const std::string candidate_register(item);
      if (reserved.contains(candidate_register) ||
          !can_borrow_register_for_runtime_selector(
              ops, candidate_register, *target_index, candidate.insert_index, selected)) {
        return false;
      }
      const auto assigned = assigned_ranges.find(candidate_register);
      if (assigned == assigned_ranges.end() || assigned->second.empty())
        return true;
      if (!allow_phase_reuse || !live_range.isolated_leaf_phase)
        return false;
      return std::all_of(
          assigned->second.begin(), assigned->second.end(),
          [&](const RuntimeSelectorLiveRange& existing) {
            return existing.isolated_leaf_phase &&
                   !runtime_selector_ranges_overlap(existing, live_range);
          });
    };
    auto register_it = std::find_if(
        kStableRegisters.begin(), kStableRegisters.end(),
        [&](std::string_view item) { return register_available(item, false); });
    if (register_it == kStableRegisters.end()) {
      register_it = std::find_if(
          kStableRegisters.begin(), kStableRegisters.end(),
          [&](std::string_view item) { return register_available(item, true); });
    }
    if (register_it == kStableRegisters.end())
      continue;
    const std::string register_name(*register_it);
    const bool reuses_phase_selector = !assigned_ranges[register_name].empty();
    assigned_ranges[register_name].push_back(live_range);
    plans.push_back(RuntimeCallPlan{
        .target = candidate.target,
        .register_name = register_name,
        .indices = selected,
        .insert_index = candidate.insert_index,
        .reuses_phase_selector = reuses_phase_selector,
    });
  }
  return plans;
}

bool contains_formal_alias(const std::string& value) {
  return std::any_of(value.begin(), value.end(), [](char ch) {
    const char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return upper >= 'B' && upper <= 'F';
  });
}

} // namespace

StableFlowSelectorRegisters available_stable_flow_selectors(
    const std::vector<IrOp>& ops, const std::set<std::string>& reserved,
    AddressSpaceModel model) {
  const auto used = used_registers(ops);
  const auto direct = used_registers(ops, false);
  StableFlowSelectorRegisters result;
  std::vector<std::string> blocked;
  for (const std::string_view view : kStableRegisters) {
    const std::string reg(view);
    if (reserved.contains(reg) || direct.contains(reg))
      continue;
    if (used.contains(reg))
      blocked.push_back(reg);
    else
      result.registers.push_back(reg);
  }
  if (blocked.empty() ||
      std::any_of(ops.begin(), ops.end(), [](const IrOp& op) {
        return op.meta.logical_register_analysis;
      }) ||
      std::none_of(ops.begin(), ops.end(), [](const IrOp& op) {
        return op.kind == IrKind::IndirectRecall &&
               op.meta.discarded_indirect_recall_value;
      })) {
    return result;
  }

  // Build the exact graph once per allocation, not once per candidate register.
  // The annotation licenses a proof attempt; it is not a liveness proof itself.
  const auto items = lower_ir_to_machine(ops);
  const auto flow = build_post_layout_control_flow(
      items, {.address_space_model = model, .empty_return_target = 1});
  if (!flow.proved)
    return result;
  for (const std::string& reg : blocked) {
    if (!prove_discarded_indirect_selector_reads_unobserved(
            items, flow, register_index(reg))) {
      continue;
    }
    result.registers.push_back(reg);
    result.decimal_only.insert(reg);
  }
  return result;
}

PassResult runtime_indirect_call_flow(const std::vector<IrOp>& ops, const PassContext& context) {
  // Post-parity optimization (candidate #6): previously the runtime indirect-call
  // selector rewrite was suppressed for non-hoisted, non-explicit test-only lowering
  // variants (disable_candidate_search) so the variant fingerprints matched the
  // TypeScript oracle's direct-call form. The rewrite already runs in the default
  // candidate-search pipeline and is accepted through local proof obligations;
  // lifting the parity gate simply lets the primary/non-hoisted variants surface
  // their natural shorter form.
  const std::vector<RuntimeCallPlan> plans = runtime_indirect_call_plans(
      ops, context.options.aggressive_indirect_call_threshold,
      reserved_preloaded_registers(context.options.preloaded_constant_registers),
      official_program_last_address(address_space_model_for_context(context)));
  if (plans.empty())
    return PassResult{.ops = ops, .applied = 0, .optimizations = {}};

  std::map<int, std::vector<RuntimeCallPlan>> by_insert;
  std::map<int, RuntimeCallPlan> by_index;
  for (const RuntimeCallPlan& plan : plans) {
    by_insert[plan.insert_index].push_back(plan);
    for (const int index : plan.indices)
      by_index[index] = plan;
  }

  std::vector<IrOp> result;
  int rewritten = 0;
  const int phase_reuses = static_cast<int>(
      std::count_if(plans.begin(), plans.end(), [](const RuntimeCallPlan& plan) {
        return plan.reuses_phase_selector;
      }));
  for (std::size_t index = 0; index < ops.size(); ++index) {
    const int signed_index = static_cast<int>(index);
    for (const RuntimeCallPlan& plan : by_insert[signed_index]) {
      std::vector<IrOp> selector_ops = runtime_selector_literal_ops(plan.target, plan.register_name);
      result.insert(result.end(), selector_ops.begin(), selector_ops.end());
    }
    const auto plan = by_index.find(signed_index);
    const IrOp& op = ops.at(index);
    if (plan != by_index.end() && op.kind == IrKind::Call) {
      IrOp rewritten_op = indirect_flow_op(op, plan->second.register_name,
                                           std::to_string(plan->second.target),
                                           plan->second.target, false,
                                           address_space_model_for_context(context));
      rewritten_op.meta.comment =
          "runtime indirect call; " + rewritten_op.meta.comment.value_or(std::string{});
      result.push_back(std::move(rewritten_op));
      ++rewritten;
      continue;
    }
    result.push_back(op);
  }

  std::vector<AppliedOptimization> optimizations = {
      AppliedOptimization{
          .name = "runtime-indirect-call-flow",
          .detail = "Borrowed dead stable register(s) for " +
                    std::to_string(rewritten) + " repeated direct helper call(s).",
      },
  };
  if (phase_reuses > 0) {
    optimizations.push_back(AppliedOptimization{
        .name = "runtime-indirect-call-phase-selector-reuse",
        .detail = "Recharged a dead stable selector across " +
                  std::to_string(phase_reuses) +
                  " additional non-overlapping leaf-call phase(s).",
    });
  }
  return PassResult{
      .ops = std::move(result),
      .applied = rewritten,
      .optimizations = std::move(optimizations),
  };
}

IrPass runtime_indirect_call_flow_pass() {
  return IrPass{
      .name = "runtime-indirect-call-flow",
      .run = runtime_indirect_call_flow,
      .layout_safe = false,
  };
}

PassResult run_preloaded_indirect_flow(const std::vector<IrOp>& ops,
                                       const PassContext& context,
                                       const IndirectFlowOptions& flow_options) {
  const std::set<std::string> reserved =
      reserved_preloaded_registers(context.options.preloaded_constant_registers);
  const AddressSpaceModel address_model = address_space_model_for_context(context);
  const auto available = available_stable_flow_selectors(ops, reserved, address_model);
  const auto& registers = available.registers;
  const int official_last = official_program_last_address(address_model);
  const std::map<int, SelectorPlan> existing_selectors =
      context.options.dual_use_constant_indirect_flow
          ? existing_constant_selector_plans(ops, context.options.preloaded_constant_registers,
                                             address_model)
          : std::map<int, SelectorPlan>{};
  if (registers.empty() && existing_selectors.empty())
    return PassResult{.ops = ops, .applied = 0, .optimizations = {}};

  const std::vector<int> addresses = address_by_index(ops);
  const std::map<std::string, int> labels = calculate_label_addresses(ops);
  const int max_target = max_numeric_flow_target(ops, official_last);
  std::map<int, EligibleTarget> eligible_targets;

  for (std::size_t index = 0; index < ops.size(); ++index) {
    const IrOp& op = ops.at(index);
    if (has_rewrite_barrier(op) || clobbers_pending_dot(ops, index) ||
        (op.kind != IrKind::Jump && op.kind != IrKind::Call && op.kind != IrKind::CondJump)) {
      continue;
    }
    const std::optional<int> target = branch_target(op, official_last);
    const int site_address = addresses.at(index);
    if (!target.has_value() ||
        (!flow_options.allow_forward_targets && *target > site_address) ||
        (!flow_options.relax_max_target_guard && max_target > site_address)) {
      continue;
    }

    const SelectorPlan selected_target =
        selector_for_target(ops, addresses, labels, *target, address_model);
    EligibleTarget& entry = eligible_targets[*target];
    if (entry.indices.empty()) {
      entry.target = *target;
      entry.selector_value = selected_target.selector_value;
      entry.super_dark = selected_target.super_dark;
    }
    entry.indices.push_back(static_cast<int>(index));
  }

  std::vector<EligibleTarget> sorted_targets;
  sorted_targets.reserve(eligible_targets.size());
  for (const auto& [target, entry] : eligible_targets) {
    (void)target;
    sorted_targets.push_back(entry);
  }
  std::sort(sorted_targets.begin(), sorted_targets.end(), [](const EligibleTarget& left,
                                                             const EligibleTarget& right) {
    if (left.indices.size() != right.indices.size())
      return left.indices.size() > right.indices.size();
    return left.indices.front() < right.indices.front();
  });

  std::map<int, SelectorPlan> targets;
  std::vector<PreloadReport> preloads;
  int reused_existing_constants = 0;
  std::set<std::string> used_existing_registers;
  std::set<std::string> assigned_registers;

  for (const EligibleTarget& target : sorted_targets) {
    const auto existing_selector = existing_selectors.find(target.target);
    if (existing_selector != existing_selectors.end() &&
        !used_existing_registers.contains(existing_selector->second.register_name)) {
      targets[target.target] = existing_selector->second;
      used_existing_registers.insert(existing_selector->second.register_name);
      ++reused_existing_constants;
      continue;
    }
    std::optional<SelectorPlan> selected;
    for (const std::string& reg : registers) {
      if (assigned_registers.contains(reg))
        continue;
      const bool decimal_only = available.decimal_only.contains(reg);
      if (decimal_only && (target.target < 0 || target.target > 99))
        continue;
      SelectorPlan candidate{
          .register_name = reg,
          .selector_value = decimal_only
                                ? format_official_address(target.target, address_model)
                                : target.selector_value,
          .super_dark = !decimal_only && target.super_dark,
      };
      const auto evaluated = evaluate_indirect_address(
          reg, candidate.selector_value, IndirectOperationKind::Flow, address_model);
      if (!evaluated.has_value() || evaluated->actual_flow_target != target.target ||
          (evaluated->super_dark.has_value() &&
           evaluated->super_dark->entry_address == target.target) != candidate.super_dark) {
        continue;
      }
      selected = std::move(candidate);
      break;
    }
    if (!selected.has_value())
      continue;  // A decimal-only register can still serve a later target below 100.
    assigned_registers.insert(selected->register_name);
    targets[target.target] = *selected;
    preloads.push_back(PreloadReport{
        .register_name = selected->register_name,
        .value = selected->selector_value,
        .counts_against_program = false,
    });
  }

  std::vector<IrOp> result;
  result.reserve(ops.size());
  int applied = 0;
  int super_dark_applied = 0;
  for (std::size_t index = 0; index < ops.size(); ++index) {
    const IrOp& op = ops.at(index);
    if (has_rewrite_barrier(op) || clobbers_pending_dot(ops, index) ||
        (op.kind != IrKind::Jump && op.kind != IrKind::Call && op.kind != IrKind::CondJump)) {
      result.push_back(op);
      continue;
    }
    const std::optional<int> target = branch_target(op, official_last);
    const int site_address = addresses.at(index);
    if (!target.has_value() ||
        (!flow_options.allow_forward_targets && *target > site_address) ||
        (!flow_options.relax_max_target_guard && max_target > site_address)) {
      result.push_back(op);
      continue;
    }

    const auto selected = targets.find(*target);
    if (selected == targets.end()) {
      result.push_back(op);
      continue;
    }

    result.push_back(indirect_flow_op(op, selected->second.register_name,
                                      selected->second.selector_value, *target,
                                      selected->second.super_dark, address_model));
    ++applied;
    if (selected->second.super_dark)
      ++super_dark_applied;
  }

  if (applied == 0)
    return PassResult{.ops = ops, .applied = 0, .optimizations = {}};

  const int formal = static_cast<int>(std::count_if(preloads.begin(), preloads.end(),
                                                    [](const PreloadReport& preload) {
                                                      return contains_formal_alias(preload.value);
                                                    }));
  const std::string reused =
      reused_existing_constants == 0
          ? ""
          : " and reused " + std::to_string(reused_existing_constants) +
                " existing constant selector" + (reused_existing_constants == 1 ? "" : "s");

  std::vector<AppliedOptimization> optimizations = {
      AppliedOptimization{
          .name = "preloaded-indirect-flow",
          .detail = "Replaced " + std::to_string(applied) +
                    " numeric direct branch/call(s) with compiler-owned preloaded indirect flow (" +
                    std::to_string(formal) + " formal alias selector" +
                    (formal == 1 ? "" : "s") + ")" + reused + ".",
      },
  };
  if (super_dark_applied > 0) {
    optimizations.push_back(AppliedOptimization{
        .name = "preloaded-super-dark-flow",
        .detail = "Selected " + std::to_string(super_dark_applied) +
                  " FA..FF one-command indirect dispatch(es) after proving the entry cell falls "
                  "through to the matching 01..06 continuation jump.",
    });
  }
  if (reused_existing_constants > 0) {
    optimizations.push_back(AppliedOptimization{
        .name = "constants-dual-use",
        .detail = "Reused " + std::to_string(reused_existing_constants) +
                  " setup constant preload" + (reused_existing_constants == 1 ? "" : "s") +
                  " as stable indirect-flow selector" +
                  (reused_existing_constants == 1 ? "" : "s") + ".",
    });
  }

  return PassResult{
      .ops = std::move(result),
      .applied = applied,
      .optimizations = std::move(optimizations),
      .preloads = std::move(preloads),
  };
}

PassResult preloaded_indirect_flow(const std::vector<IrOp>& ops, const PassContext& context) {
  return run_preloaded_indirect_flow(ops, context, {});
}

IrPass preloaded_indirect_flow_pass() {
  return IrPass{
      .name = "preloaded-indirect-flow",
      .run = preloaded_indirect_flow,
      .layout_safe = false,
  };
}

} // namespace mkpro::core::passes
