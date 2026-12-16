#include "mkpro/core/passes/exact_decimal_remainder.hpp"
#include <array>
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
      (std::string_view("789abcde").find(word.register_name.front()) == std::string_view::npos &&
       !(model == AddressSpaceModel::Mk61SMiniExpanded && word.register_name == "f" &&
         word.value == "-1.0")) ||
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
  // The new recipe can start with the same digit as the following constant.
  // Match the full recipe, including any intermediate stores to its home.
  while (insert < before.size() &&
         !std::equal(recipe.steps.begin(), recipe.steps.end(),
                     after.begin() + static_cast<std::ptrdiff_t>(insert),
                     [](const auto& a, const auto& b) {
                       return !b.address_target && a.opcode == b.opcode;
                     }))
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

namespace {

// The new tail has one extra edge, but the same return in every frame:
//     k *  RETURN               (final multiply in the old expression)
//     k -> JMP R; ... ADD RETURN (last add in the distributed expression)
// All other states, including the original users of ADD, must survive.
bool same_return_contexts(const AuthoritativePostLayoutControlFlow& before,
                          const AuthoritativePostLayoutControlFlow& after, int last, int add,
                          int first) {
  using Edge = PostLayoutExecutionEdgeKind;
  const auto model = before.address_space_model;
  if (!after.proved || model != after.address_space_model ||
      before.external_entries.size() != after.external_entries.size() ||
      before.execution_states.size() > 4096 || after.execution_states.size() > 8192)
    return false;
  const auto relocate = [add](std::size_t item, int address) {
    return item + static_cast<std::size_t>(address >= add);
  };
  for (std::size_t i = 0; i < before.external_entries.size(); ++i) {
    auto entry = before.external_entries[i];
    if (entry.entry.address > first || !entry.return_stack.empty())
      return false;
    entry.entry.item_index = relocate(entry.entry.item_index, entry.entry.address);
    if (entry != after.external_entries[i])
      return false;
  }
  std::map<int, std::vector<std::size_t>> by_address;
  for (std::size_t s = 0; s < after.execution_states.size(); ++s)
    by_address[after.execution_states[s].address].push_back(s);
  std::vector<bool> accounted(after.execution_states.size());
  std::vector<std::size_t> mapping;
  bool witnessed = false;
  for (auto wanted : before.execution_states) {
    if (wanted.address >= first && has_noncanonical_post_layout_counter(wanted, model))
      return false;
    if (std::any_of(wanted.return_stack.begin(), wanted.return_stack.end(),
                    [first](int address) { return address > first; }))
      return false;
    if (wanted.address == last) {
      wanted.address = add + 1;
      if (wanted.formal_opcode)
        wanted.formal_opcode = official_address_to_opcode(add + 1, model);
    }
    const auto& group = by_address[wanted.address];
    const auto found = std::find_if(group.begin(), group.end(), [&](std::size_t s) {
      const auto& state = after.execution_states[s];
      return wanted.formal_opcode == state.formal_opcode &&
             wanted.return_stack == state.return_stack &&
             wanted.formal_return_stack == state.formal_return_stack;
    });
    if (found == group.end())
      return false;
    mapping.push_back(*found);
    accounted[*found] = true;
  }
  for (std::size_t s = 0; s < mapping.size(); ++s) {
    const auto& in = before.execution_edges[s];
    const auto& out = after.execution_edges[mapping[s]];
    const auto& old = before.execution_states[s];
    if (in.size() != out.size())
      return false;
    for (auto edge : in) {
      const int dest = before.execution_states[edge.target_state].address;
      if (dest > first && (edge.kind != Edge::Fallthrough || dest != old.address + 1))
        return false;
      edge.target_state = mapping[edge.target_state];
      if (old.address != last - 1) {
        if (std::find(out.begin(), out.end(), edge) == out.end())
          return false;
        continue;
      }
      if (dest != last || out.size() != 1 || out.front().kind != Edge::IndirectTarget)
        return false;
      const auto middle = out.front().target_state;
      const auto& step = after.execution_states[middle];
      const auto& edges = after.execution_edges[middle];
      if (step.address != add || has_noncanonical_post_layout_counter(step, model) ||
          step.return_stack != old.return_stack ||
          step.formal_return_stack != old.formal_return_stack || edges.size() != 1 ||
          edges.front() != edge)
        return false;
      accounted[middle] = true;
      witnessed = true;
    }
  }
  return witnessed && std::all_of(accounted.begin(), accounted.end(), [](bool v) { return v; });
}

// For a terminating divisor k, the common quotient can round, but the
// fractional remainder still lies on the certified decimal lattice.
// Distribute k * (r + 1) as k*r + k only when both orders are exact.
// The last operand is still k. The two push/pop pairs leave Y,Z,T alike.
std::optional<SelectorCallLayout>
share_remainder_return(const SelectorVacancySeed& seed,
                       const AuthoritativePostLayoutControlFlow& flow,
                       const PostLayoutControlFlowOptions& control, int frozen, int cells) {
  const auto& code = seed.items;
  if (cells < 14 || cells - 5 <= frozen || !control.opcode_address_words.empty() ||
      !control.proved_indirect_formal_targets.empty())
    return {};
  std::vector<std::size_t> op;
  std::set<std::string> labels;
  for (std::size_t i = 0; i < code.size(); ++i) {
    const auto& it = code[i];
    if (it.kind == MachineItemKind::Label) {
      labels.insert(it.name);
      continue;
    }
    if (it.indirect_flow_formal_targets || it.raw)
      return {};
    if (it.kind == MachineItemKind::Op &&
        (it.opcode == 0x0f || it.opcode == 0x0c || it.opcode == 0x3b ||
         (it.opcode == 0x0b && (op.empty() || code[op.back()].kind != MachineItemKind::Op ||
                                code[op.back()].opcode < 0x60 || code[op.back()].opcode > 0x6e)) ||
         (it.opcode > 9 && it.opcode != 0x0b &&
          opcode_by_code(it.opcode).x2_effect == X2Effect::Restores)))
      return {};
    op.push_back(i);
  }
  const int first = cells - 12;
  const auto at = [&](int pc) -> const MachineItem& {
    return code[op[static_cast<std::size_t>(pc)]];
  };
  const int k = at(first + 1).opcode;
  if (k < 1 || k > 9 || !passes::prove_exact_decimal_remainder_precision(k))
    return {};
  const std::array<int, 12> body{0x34, k, 0x13, 0x35, 1, 0x11, 0x35, 1, 0x10, k, 0x12, 0x52};
  const auto plain = [](const MachineItem& it, int c) {
    return it.kind == MachineItemKind::Op && it.opcode == c && !it.manual_interaction &&
           !it.formal_opcode && !it.procedure_boundary && !it.borrowed_entry_phase_selector &&
           !it.indirect_flow_targets && !it.indirect_memory_targets && !it.logical_register_name &&
           it.semantic_call_origins.empty() &&
           std::all_of(it.roles.begin(), it.roles.end(), detail::is_cell_origin_provenance);
  };
  for (std::size_t i = 0; i < body.size(); ++i)
    if (!plain(at(first + static_cast<int>(i)), body[i]))
      return {};
  // Keep the entire prefix and every referenced label at the same PC.
  // Empty compiler join labels in front of the retired RET may disappear.
  const auto last = op.back();
  const auto jump = op[op.size() - 2];
  std::set<std::string> retired;
  for (auto i = jump + 1; i < last; ++i) {
    if (code[i].kind != MachineItemKind::Label || !code[i].hidden || code[i].procedure_boundary ||
        code[i].manual_interaction || !code[i].roles.empty())
      return {};
    retired.insert(code[i].name);
  }
  const auto points_to_ret = [&](const IrTarget& t) {
    if (const auto* name = std::get_if<std::string>(&t))
      return retired.contains(*name);
    return std::get<int>(t) >= cells - 1;
  };
  for (const auto& it : code) {
    if (it.kind == MachineItemKind::Address && points_to_ret(it.target))
      return {};
    if (it.indirect_flow_targets && std::any_of(it.indirect_flow_targets->begin(),
                                                it.indirect_flow_targets->end(), points_to_ret))
      return {};
  }
  std::string alias = "__shared_sum_return";
  while (labels.contains(alias))
    alias += "_";
  const auto& name = *seed.vacant;
  for (int target = 0; target + 1 < first; ++target) {
    if (!plain(at(target), 0x10) || !plain(at(target + 1), 0x52))
      continue;
    const auto word = stable_call_word(name, target, control.address_space_model);
    if (!word)
      continue;
    SelectorCallLayout result{code, seed.preloads};
    auto& out = result.items;
    const auto replace = [&](std::size_t index, int c) {
      const auto line = out[index].source_line;
      out[index] = MachineItem::op(c, opcode_by_code(c).name);
      out[index].source_line = line;
    };
    replace(op[op.size() - 5], k);
    replace(op[op.size() - 4], 0x12);
    replace(jump, 0x80 + register_index(name));
    out[jump].comment =
        "preloaded R" + name + "=" + *word + " indirect-target=" + std::to_string(target);
    out[jump].indirect_flow_targets = std::vector<IrTarget>{alias};
    out.erase(out.begin() + static_cast<std::ptrdiff_t>(jump + 1),
              out.begin() + static_cast<std::ptrdiff_t>(last + 1));
    out.insert(out.begin() + static_cast<std::ptrdiff_t>(op[static_cast<std::size_t>(target)]),
               MachineItem::label(alias));
    result.preloads.push_back({.register_name = name, .value = *word});
    const auto after = shared_post_layout_control_flow(out, control);
    if (!after || !same_return_contexts(flow, *after, cells - 1, target, first))
      continue;
    const auto selection = shared_selector_consistent_execution_graph(
        out, after, 20000, SelectorLiteralTransport::ProveStableBranches);
    if (!selection || !selection->proved)
      continue;
    result.shared_return = true;
    return result;
  }
  return {};
}
} // namespace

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
  return share_remainder_return(seed, flow, control, frozen, cells);
}
} // namespace mkpro::core
