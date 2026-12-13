#include "mkpro/core/selector_vacancy_layout.hpp"

#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/emit/lowering/proc_raw_setup.hpp"
#include "mkpro/core/resolved_address.hpp"
#include "mkpro/core/stack_value_equivalence.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/detail/cell_provenance.hpp"
#include "mkpro/core/joint_proof_input.hpp"
#include "mkpro/core/opcodes.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <variant>

namespace mkpro::core {

namespace {

bool overwritten_before_read(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& projected, int reg) {
  if (!projected.proved || reg < 7 || reg > 14) return false;
  const auto entries = resolve_post_layout_external_entry_contexts(projected);
  if (!entries) return false;

  // This is a must-write property, not linear first use. Include every
  // admitted entry and every return context, including cycles bypassing a store.
  std::vector<std::size_t> todo;
  std::vector<bool> visited(projected.execution_states.size());
  for (std::size_t s = 0; s < visited.size(); ++s)
    if (entries->external[s]) todo.push_back(s);
  bool wrote = false;
  while (!todo.empty()) {
    const auto state = todo.back();
    todo.pop_back();
    if (visited[state]) continue;
    visited[state] = true;
    const auto& item = items[projected.execution_states[state].item_index];
    if (item.kind != MachineItemKind::Op || item.raw || item.opcode == 0x60 + reg)
      return false;
    if (item.opcode == 0x40 + reg) {
      wrote = true;
      continue;
    }
    for (const auto& edge : projected.execution_edges[state])
      todo.push_back(edge.target_state);
  }
  return wrote;
}

std::optional<std::string> stable_call_word(
    const std::string& reg, int target, AddressSpaceModel model) {
  if (target < 0 || target > official_program_last_address(model)) return {};
  // Decimal 110 would call 10. Let the setup emitter see the official
  // two-nibble spelling, not a decimal ordinal or a C-style hex literal.
  const auto word = target < 100 ? std::to_string(target) : format_official_address(target, model);
  auto current = word;
  for (int use = 0; use < 2; ++use) {
    const auto decoded = evaluate_indirect_address(reg, current, IndirectOperationKind::Flow, model);
    if (!decoded || !decoded->result_value || !decoded->formal_address ||
        decoded->formal_address->kind != FormalAddressKind::Official ||
        decoded->actual_flow_target != target ||
        !indirect_writeback_preserves_literal_value(*decoded, current))
      return {};
    current = *decoded->result_value;
  }
  return word;
}

bool separate_call_effects(const std::vector<MachineItem>& items,
                           const AuthoritativePostLayoutControlFlow& flow,
                           std::size_t call) {
  std::vector<std::size_t> destinations;
  for (std::size_t s = 0; s < flow.execution_states.size(); ++s) {
    const auto& state = flow.execution_states[s];
    if (state.item_index != call) continue;
    if (has_noncanonical_post_layout_counter(state, flow.address_space_model) ||
        flow.execution_edges[s].size() != 1U)
      return false;
    destinations.push_back(flow.execution_edges[s].front().target_state);
  }
  return !destinations.empty() && prove_post_layout_stack_state_equality(
      items, flow, destinations, {{true, true, true, true}, false, false});
}

} // namespace

// An installer may capture a user input. Do not silently skip its guards
// or assume an empty startup stack. Match one standalone constant load,
// checking every other emitted command and every branch destination.
bool selector_setup_extension_proved(
    const SetupProgramReport& original, const SetupProgramReport& changed,
    const PreloadReport& word, const CompileOptions& options) {
  const auto model = address_space_model_for_feature_profile(options.feature_profile);
  const auto& before = original.steps;
  const auto& after = changed.steps;
  if (word.register_name.size() != 1 ||
      std::string_view("789abcde").find(word.register_name.front()) == std::string_view::npos ||
      after.size() <= before.size() ||
      after.size() > static_cast<std::size_t>(official_program_step_limit(model)))
    return false;
  const int home = register_index(word.register_name);
  SetupProgramReport recipe;
  try {
    recipe = emit::lowering::compile_setup_program_with_preloads({}, {}, {word}, options);
  } catch (const std::invalid_argument&) {
    return false;
  }
  if (recipe.steps.empty() || recipe.steps.back().opcode != 0x50) return false;
  recipe.steps.pop_back();
  const std::size_t width = recipe.steps.size();
  if (width != after.size() - before.size() || recipe.steps.front().opcode < 0 ||
      recipe.steps.front().opcode > 9 || recipe.steps.back().opcode != 0x40 + home)
    return false;

  bool stored = false;
  for (const auto& step : recipe.steps) {
    if (step.address_target || step.opcode < 0) return false;
    if (step.opcode == 0x40 + home) stored = true;
    else if (step.opcode >= 0x40 && step.opcode != 0x54 &&
             !(stored && step.opcode == 0x60 + home)) return false;
  }
  std::size_t insert = 0;
  while (insert < before.size() &&
         (before[insert].address_target || before[insert].opcode == after[insert].opcode))
    ++insert;
  if (!insert || insert >= before.size() || before[insert - 1].address_target ||
      before[insert - 1].opcode < 0x40 || before[insert - 1].opcode > 0x4f)
    return false;
  for (std::size_t i = 0; i < width; ++i) {
    const auto& step = after[insert + i];
    if (step.address != static_cast<int>(insert + i) || step.address_target ||
        step.opcode != recipe.steps[i].opcode)
      return false;
  }

  // The cut follows a store, so the first digit starts a new number in
  // both executions. The generated Main separately kills all stack inputs.
  // Until the setup stop, reject even a single consumption of an old lane.
  StackValueEqualityState state{{false, false, false, false}, false, false};
  bool number = false;
  const auto stop = std::find_if(before.begin(), before.end(), [](const auto& step) {
    return !step.address_target && step.opcode == 0x50;
  });
  const auto done = static_cast<std::size_t>(stop - before.begin());
  if (done == before.size() || done < insert) return false;
  for (std::size_t i = 0; i < before.size(); ++i) {
    const auto& old = before[i];
    const std::size_t j = i < insert ? i : i + width;
    const auto& now = after[j];
    if (old.address != static_cast<int>(i) || now.address != static_cast<int>(j) ||
        old.address_target.has_value() != now.address_target.has_value()) return false;
    if (old.address_target) {
      const auto a = resolved_logical_target(old, model);
      const auto b = resolved_logical_target(now, model);
      if (!a || !b || *a < 0 || static_cast<std::size_t>(*a) >= before.size()) return false;
      const auto target = static_cast<std::size_t>(*a);
      // The input guard can branch within the unchanged prefix or into
      // a disjoint rejection tail. It cannot jump into/over the insertion.
      if ((target >= insert && target <= done) || (i > done && target <= done) ||
          (i >= insert && i <= done) || before[target].address_target ||
          *b != *a + (target < insert ? 0 : static_cast<int>(width))) return false;
      continue;
    }
    const int c = old.opcode;
    if (resolved_step_takes_address(old) !=
        (i + 1 < before.size() && before[i + 1].address_target.has_value())) return false;
    if (c != now.opcode || c < 0 || c >= 0x70 || c == 0x52 || c == 0x53 ||
        c == 0x40 + home || c == 0x60 + home || c == 0x4f || c == 0x6f)
      return false;
    if (i < insert || i > done) continue;
    if (i == done) continue;
    if (c <= 9) {
      if (transfer_decimal_digit_equality(state, number) == StackValueEqualityTransfer::Rejected)
        return false;
      number = true;
      continue;
    }
    if (c == 0x0a && number && state.stack_equal[0]) continue;
    const bool recall = c >= 0x60 && c <= 0x6e;
    const bool store = c >= 0x40 && c <= 0x4e;
    if (!recall && !store && (c < 0x10 || c > 0x13)) return false;
    const auto kind = recall ? StackValueEqualityStepKind::Recall
                             : store ? StackValueEqualityStepKind::Store
                                     : StackValueEqualityStepKind::Plain;
    if (transfer_stack_value_equality(state, c, kind) == StackValueEqualityTransfer::Rejected)
      return false;
    number = false;
  }
  return true;
}

bool temporary_selector_entry_is_dead(
    const std::vector<MachineItem>& items, const PostLayoutControlFlowOptions& control,
    const AuthoritativePostLayoutControlFlow& flow, int reg) {
  // The unrefined callback graph can contain infeasible reads through a
  // selector whose actual value at this entry is known (e.g. a null callback).
  if (overwritten_before_read(items, flow, reg)) return true;
  const auto rooted = shared_post_layout_control_flow(items, control);
  if (!rooted || !rooted->proved || *rooted != flow) return false;
  const auto selected = shared_selector_consistent_execution_graph(
      items, rooted, 20000, SelectorLiteralTransport::ProveStableBranches);
  if (!selected || !selected->proved) return false;
  const auto exact = shared_post_layout_projected_flow(rooted, selected);
  return exact && overwritten_before_read(items, *exact, reg);
}

std::optional<SelectorCallLayout> pack_vacant_selector_call(
    const SelectorVacancySeed& seed, const AuthoritativePostLayoutControlFlow& flow,
    const PostLayoutControlFlowOptions& control) {
  if (!seed.vacant || seed.vacant->size() != 1 ||
      std::string_view("789abcde").find(seed.vacant->front()) == std::string_view::npos ||
      !flow.proved || control.address_space_model != flow.address_space_model)
    return {};
  const auto& code = seed.items;
  const auto& name = *seed.vacant;
  const int reg = register_index(name);
  if (std::any_of(seed.preloads.begin(), seed.preloads.end(),
                  [&](const auto& p) { return p.register_name == name; }))
    return {};
  const auto original = shared_post_layout_control_flow(code, control);
  if (!original || *original != flow) return {};
  std::map<std::string, int> labels;
  std::vector<int> pc;
  int cells = 0;
  for (const auto& item : code) {
    pc.push_back(cells);
    if (item.kind == MachineItemKind::Label) {
      if (!labels.emplace(item.name, cells).second) return {};
      continue;
    }
    ++cells;
    if (item.raw) return {};
    if (item.kind == MachineItemKind::Address) {
      if (!item.formal_opcode && !std::holds_alternative<std::string>(item.target)) return {};
      continue;
    }
    const int op = item.opcode;
    if (((op & 0xf0) == 0xb0 || (op & 0xf0) == 0xd0) &&
        !flow.indirect_memory_targets.contains(pc.size() - 1))
      return {};
    if (op == 0x40 + reg || op == 0x60 + reg || (op >= 0x70 && (op & 15) == reg))
      return {};
  }
  for (const auto& [index, targets] : flow.indirect_memory_targets) {
    (void)index;
    if (targets.empty() || std::find(targets.begin(), targets.end(), reg) != targets.end())
      return {};
  }
  const auto entries = resolve_post_layout_external_entry_contexts(flow);
  if (!entries) return {};
  std::vector<std::size_t> main;
  for (std::size_t i = 0; i < entries->main.size(); ++i)
    if (entries->main[i]) main.push_back(i);
  if (main.empty() || !prove_post_layout_stack_state_equality(
          code, flow, main, {{false, false, false, false}, false, false},
          {.transport_closed_entry_through_control = true, .use_indirect_store_entry_facts = true}))
    return {};

  // Stay to the right of every frozen selector. Neither previously proved
  // charge bytes nor a side entry may acquire a different physical meaning.
  int frozen = -1;
  for (const auto& [index, targets] : flow.indirect_flow_targets) {
    (void)index;
    for (const auto& target : targets) frozen = std::max(frozen, target.address);
  }
  for (const auto& state : flow.execution_states) {
    if (has_noncanonical_post_layout_counter(state, control.address_space_model)) {
      frozen = std::max(frozen, pc[state.item_index]);
      if (state.operand_item_index)
        frozen = std::max(frozen, pc[*state.operand_item_index]);
    }
  }

  for (std::size_t i = 0; i + 1 < code.size(); ++i) {
    const auto& call = code[i];
    const auto& operand = code[i + 1];
    if (call.kind != MachineItemKind::Op || call.opcode != 0x53 || pc[i] <= frozen ||
        call.manual_interaction || call.formal_opcode || call.procedure_boundary ||
        call.borrowed_entry_phase_selector || call.indirect_flow_targets ||
        operand.kind != MachineItemKind::Address || operand.formal_opcode ||
        operand.manual_interaction || operand.procedure_boundary ||
        !std::all_of(operand.roles.begin(), operand.roles.end(), detail::is_cell_origin_provenance))
      continue;
    const auto& label = std::get<std::string>(operand.target);
    const auto found = labels.find(label);
    if (found == labels.end()) continue;
    const int target = found->second - (found->second > pc[i] ? 1 : 0);
    const auto word = stable_call_word(name, target, control.address_space_model);
    if (!word || !separate_call_effects(code, flow, i)) continue;

    SelectorCallLayout result{code, seed.preloads};
    auto& indirect = result.items[i];
    indirect.opcode = 0xa0 + reg;
    indirect.mnemonic = opcode_by_code(indirect.opcode).name;
    indirect.indirect_flow_targets = std::vector<IrTarget>{label};
    indirect.comment = "call via R" + name + "=" + *word;
    result.items.erase(result.items.begin() + static_cast<std::ptrdiff_t>(i + 1));
    result.preloads.push_back({.register_name = name, .value = *word});
    const auto after = shared_post_layout_control_flow(result.items, control);
    if (!after || !after->proved) continue;
    const auto actual = after->indirect_flow_targets.find(i);
    if (actual == after->indirect_flow_targets.end() || actual->second.size() != 1 ||
        actual->second.front().address != target) continue;
    std::vector<std::optional<std::size_t>> map(code.size());
    for (std::size_t j = 0; j < code.size(); ++j)
      if (j != i + 1) map[j] = j > i ? j - 1 : j;
    PostLayoutExecutionRelocationOptions relocation;
    relocation.direct_to_indirect_flow_items.push_back(i);
    if (!prove_post_layout_execution_relocation(
            code, result.items, flow, *after, map, relocation).proved)
      continue;
    const auto selection = shared_selector_consistent_execution_graph(
        result.items, after, 20000, SelectorLiteralTransport::ProveStableBranches);
    if (!selection || !selection->proved) continue;
    return result;
  }
  return {};
}
} // namespace mkpro::core
