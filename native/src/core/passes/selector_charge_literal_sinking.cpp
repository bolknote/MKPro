#include "mkpro/core/stable_register_value_flow.hpp"
#include "mkpro/core/passes/selector_charge_literal_sinking.hpp"

#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/detail/stack_entry_restriction.hpp"
#include "mkpro/core/formal_address.hpp"
#include "mkpro/core/late_bound_decimal_selector.hpp"
#include "mkpro/core/register_allocator.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mkpro::core::passes {
namespace {

std::optional<std::string> role_suffix(const std::vector<CellRole>& roles,
                                      std::string_view prefix) {
  std::optional<std::string> result;
  for (const auto& role : roles) {
    if (!role.starts_with(prefix))
      continue;
    if (result.has_value() || role.size() == prefix.size())
      return std::nullopt;
    result = role.substr(prefix.size());
  }
  return result;
}

std::optional<std::string> role_suffix(const IrOp& op, std::string_view prefix) {
  return role_suffix(op.meta.roles, prefix);
}

std::optional<std::string> role_suffix(const MachineItem& item, std::string_view prefix) {
  return role_suffix(item.roles, prefix);
}

bool plain_digit(const IrOp& op) {
  return op.kind == IrKind::Plain && op.opcode >= 0 && op.opcode <= 9 &&
         !has_rewrite_barrier(op) && op.meta.roles.empty() &&
         op.target_meta.roles.empty() && op.meta.semantic_call_origins.empty() &&
         !op.meta.manual_interaction.has_value() && !op.meta.tactic.has_value() &&
         !op.procedure_boundary.has_value() && !op.meta.logical_register_name.has_value();
}

bool symbolic_geometry(const std::vector<IrOp>& ops) {
  for (const auto& op : ops) {
    if (op.meta.raw || op.kind == IrKind::OrphanAddress ||
        op.target_meta.formal_opcode.has_value() ||
        op.meta.indirect_flow_formal_targets.has_value())
      return false;
    if ((op.kind == IrKind::Jump || op.kind == IrKind::CondJump ||
         op.kind == IrKind::Call || op.kind == IrKind::Loop) &&
        !std::holds_alternative<std::string>(op.target))
      return false;
    if (op.meta.indirect_flow_targets.has_value()) {
      for (const auto& target : *op.meta.indirect_flow_targets)
        if (!std::holds_alternative<std::string>(target))
          return false;
    }
  }
  return true;
}

std::size_t next_op(const std::vector<IrOp>& ops, std::size_t index) {
  while (index < ops.size() && ops[index].kind == IrKind::Label)
    ++index;
  return index;
}

struct Charge {
  std::size_t high = 0;
  std::size_t low = 0;
  std::size_t call = 0;
  std::string leaf;
};

std::optional<std::size_t> previous_op(const std::vector<IrOp>& ops,
                                       std::size_t index) {
  while (index > 0) {
    --index;
    if (ops[index].kind != IrKind::Label)
      return index;
  }
  return std::nullopt;
}

std::optional<Charge> charge_before_call(const std::vector<IrOp>& ops,
                                          std::size_t call, std::string_view reg) {
  // A label has no runtime effect. Independent entries are rejected by the
  // exact predecessor proof, not by the spelling or presence of a label.
  const auto low_index = previous_op(ops, call);
  const auto high_index = low_index ? previous_op(ops, *low_index) : std::nullopt;
  if (!low_index || !high_index ||
      (ops[call].kind != IrKind::Call && ops[call].kind != IrKind::Jump &&
       ops[call].kind != IrKind::Store))
    return std::nullopt;
  const auto high = role_suffix(ops[*high_index], "late-decimal-selector-high:");
  const auto low = role_suffix(ops[*low_index], "late-decimal-selector-low:");
  const auto high_reg = role_suffix(ops[*high_index], "late-decimal-selector-register:");
  const auto low_reg = role_suffix(ops[*low_index], "late-decimal-selector-register:");
  if (!high || !low || *high != *low || !high_reg || !low_reg ||
      *high_reg != reg || *low_reg != reg ||
      ops[*high_index].kind != IrKind::Plain || ops[*low_index].kind != IrKind::Plain ||
      ops[*high_index].opcode < 0 || ops[*high_index].opcode > 9 ||
      ops[*low_index].opcode < 0 || ops[*low_index].opcode > 9 ||
      ops[*high_index].meta.manual_interaction.has_value() ||
      ops[*low_index].meta.manual_interaction.has_value())
    return std::nullopt;
  return Charge{*high_index, *low_index, call, *high};
}

bool incoming_only_from(const AuthoritativePostLayoutControlFlow& flow,
                         std::size_t item, const std::set<std::size_t>& allowed) {
  for (const auto& external : flow.external_entries)
    if (external.entry.item_index == item)
      return false;
  bool reached = false;
  for (std::size_t source = 0; source < flow.execution_successors.size(); ++source) {
    for (const auto target : flow.execution_successors[source]) {
      if (flow.execution_states[target].item_index != item)
        continue;
      reached = true;
      if (!allowed.contains(flow.execution_states[source].item_index))
        return false;
    }
  }
  return reached;
}

bool literal_entry_is_closed(const std::vector<MachineItem>& items,
                             const AuthoritativePostLayoutControlFlow& flow,
                             std::size_t entry) {
  for (const auto& external : flow.external_entries)
    if (external.entry.item_index == entry)
      return false;
  bool reached = false;
  bool immediate=true;
  for (std::size_t source = 0; source < flow.execution_successors.size(); ++source) {
    for (const auto target : flow.execution_successors[source]) {
      if (flow.execution_states[target].item_index != entry)
        continue;
      const auto& before = items[flow.execution_states[source].item_index];
      if (before.raw || before.manual_interaction.has_value()) return false;
      if (!selector_charge_entry_closer_opcode(before.opcode)) immediate=false;
      reached = true;
    }
  }
  if (immediate) return reached;
  if (std::find(items[entry].roles.begin(), items[entry].roles.end(),
                kTransportedConstantPrefixRole) == items[entry].roles.end())
    return false;
  const auto lift=analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(items,flow,100000);
  if(!lift)return false;
  for(std::size_t state=0;state<flow.execution_states.size();++state)
    if(flow.execution_states[state].item_index==entry && !(*lift)[state]) return false;
  return reached;
}

// The entry contract is a compiler-owned high/low charge followed by the
// shared store. Refine ONLY its stable selector's indirect edges. Mark every
// possible subsequent write/unsupported selector use as a barrier: the old
// selector identity must never be assumed past its first redefinition.
// The shared equality engine still proves all call contexts and all remaining
// branches; no display/return boundary is exempted from stack/X1/X2 equality.
bool entry_converges(const std::vector<MachineItem>& original,
                      const AuthoritativePostLayoutControlFlow& flow,
                      int entry, int reg, int leaf, bool x_equal,
                      std::optional<std::size_t> charge_start = std::nullopt,
                      bool only_taken_entry = false) {
  detail::StackEntryRestriction restriction{
      std::vector<bool>(original.size()), 0x80 + reg, 0xa0 + reg, leaf};
  const bool trace = std::getenv("MKPRO_NATIVE_TRACE_SUNK_DISPATCH") != nullptr;
  for (std::size_t index = 0; index < original.size(); ++index) {
    const auto& item = original[index];
    if (item.kind != MachineItemKind::Op)
      continue;
    const int opcode = item.opcode;
    bool barrier = opcode == 0x40 + reg;
    const bool memory = (opcode >= 0xb0 && opcode <= 0xbe) ||
                        (opcode >= 0xd0 && opcode <= 0xde);
    if (memory) {
      const auto targets = flow.indirect_memory_targets.find(index);
      barrier = barrier || (opcode & 15) == reg ||
                targets == flow.indirect_memory_targets.end() ||
                (opcode >= 0xb0 && opcode <= 0xbe &&
                 std::find(targets->second.begin(), targets->second.end(), reg) !=
                     targets->second.end());
    }
    const auto indirect = flow.indirect_flow_targets.find(index);
    if (indirect != flow.indirect_flow_targets.end() && (opcode & 15) == reg) {
      if (opcode != 0xa0 + reg && opcode != 0x80 + reg)
        barrier = true;
      else {
        const auto& targets = indirect->second;
        if (std::none_of(targets.begin(), targets.end(),
                [leaf](const auto& target) { return target.address == leaf; }))
          barrier = true;
      }
    }
    if ((barrier || item.raw) && trace) {
      std::cerr<<"[sunk-dispatch] item="<<index<<" opcode="<<opcode
               <<" leaf="<<leaf<<" raw="<<item.raw<<" barrier="<<barrier<<" targets:";
      const auto known=flow.indirect_flow_targets.find(index);
      if(known!=flow.indirect_flow_targets.end())for(const auto& target:known->second)
        std::cerr<<' '<<target.address;
      std::cerr<<'\n';
    }
    restriction.barriers[index] = barrier;
  }
  // Before the first recall, entry modes differ: the original rotation
  // closes decimal entry whereas the sunk literal leaves it open. A direct
  // recall has an unconditional stack lift and closes entry in both runs.
  // Transfer that boundary explicitly before entering the equal-mode proof.
  StackValueEqualityState equality{{x_equal, false, false, false}, false, false};
  transfer_stack_value_equality(equality, 0x60, StackValueEqualityStepKind::Recall);
  if (!charge_start) {
    // For this legacy all-caller entry, selector refinement must read the
    // restricted image and target declarations. Keep its established path.
    auto image = original;
    auto restricted = flow;
    for (std::size_t index = 0; index < image.size(); ++index) {
      if (restriction.barriers[index]) image[index].raw = true;
      const int opcode = image[index].opcode;
      if (image[index].kind == MachineItemKind::Op &&
          (opcode == restriction.jump_opcode || opcode == restriction.call_opcode))
        if (auto targets = restricted.indirect_flow_targets.find(index);
            targets != restricted.indirect_flow_targets.end())
          std::erase_if(targets->second, [leaf](const auto& target) { return target.address != leaf; });
    }
    for (std::size_t s = 0; s < restricted.execution_states.size(); ++s) {
      const auto& item = image[restricted.execution_states[s].item_index];
      if (item.raw || (item.opcode != restriction.jump_opcode && item.opcode != restriction.call_opcode)) continue;
      restricted.execution_successors[s].erase_if([&](std::size_t target) {
        return restricted.execution_states[target].address != leaf;
      });
      restricted.execution_edges[s].erase_if([&](const auto& edge) {
        return restricted.execution_states[edge.target_state].address != leaf;
      });
    }
    return prove_post_layout_stack_entry_equality(image, restricted, entry + 1, equality);
  }
  // A shared entry can have different return continuations for different
  // literal producers. Prove this literal's actual matched contexts, not a
  // Cartesian product with unrelated callers. Every path from the complete
  // charge contexts is retained until the first shared-body recall.
  std::vector<std::size_t> pending, roots;
  for (std::size_t s = 0; s < flow.execution_states.size(); ++s) {
    if (flow.execution_states[s].item_index != *charge_start) continue;
    if (!only_taken_entry) { pending.push_back(s); continue; }
    for (const auto& edge : flow.execution_edges[s])
      if (edge.kind == PostLayoutExecutionEdgeKind::IndirectTarget &&
          flow.execution_states[edge.target_state].address == entry)
        pending.push_back(edge.target_state);
  }
  if(pending.empty())return false;
  std::vector<bool> visited(flow.execution_states.size());
  std::size_t visited_count = 0;
  while (!pending.empty()) {
    const auto s = pending.back(); pending.pop_back();
    if (s >= flow.execution_states.size() || visited_count >= 100000U) return false;
    if (visited[s]) continue;
    visited[s] = true;
    ++visited_count;
    const auto& state = flow.execution_states[s];
    if (state.item_index >= original.size()) return false;
    const auto& command = original[state.item_index];
    if (command.kind != MachineItemKind::Op || command.raw || command.manual_interaction)
      return false;
    const auto& next = flow.execution_successors[s];
    if (state.address == entry) {
      if (command.opcode < 0x60 || command.opcode > 0x6e || next.size() != 1U)
        return false;
      const auto& after = flow.execution_states[next.front()];
      if (after.address != entry + 1 || after.return_stack != state.return_stack ||
          after.formal_return_stack != state.formal_return_stack) return false;
      roots.push_back(next.front());
      continue;
    }
    const int opcode = command.opcode;
    if (!((opcode >= 0 && opcode <= 9) || opcode == 0x0e || opcode == 0x25 ||
          opcode == 0x40 + reg || opcode == 0x51 || opcode == 0x53 ||
          (opcode >= 0xa7 && opcode <= 0xae) ||
          (opcode >= 0x87 && opcode <= 0x8e)) || next.empty()) return false;
    pending.insert(pending.end(), next.begin(), next.end());
  }
  if (roots.empty()) return false;
  std::sort(roots.begin(), roots.end());
  roots.erase(std::unique(roots.begin(), roots.end()), roots.end());
  // The first direct recall has unconditionally closed numeric entry in
  // both executions. No mode assumption is transported across a raw barrier.
  const PostLayoutStackEntryProofOptions proof_options{
      .refine_runtime_selectors = false, .numeric_entry_closed = true,
      .transport_closed_entry_through_control = true,
      .use_indirect_store_entry_facts = true};
  if (detail::prove_restricted_post_layout_stack_equality(
          original, {flow}, restriction, -1, &roots, equality, proof_options)) return true;
  // Reassigning the selector ends the uniform-leaf assumption above, not the
  // underlying memory equality. Independently track the actual selector word
  // through every definition and caller context. A store must still have
  // equal X; all subsequent branches, returns and observations remain checked.
  const auto selected = shared_selector_consistent_execution_graph(original, flow);
  if (!selected->proved) return false;
  const PostLayoutExecutionView exact{flow, selected.get()};
  std::vector<std::size_t> selected_roots;
  for (std::size_t s = 0; s < exact.size(); ++s) {
    const auto original_state = exact.original_index(s);
    if (std::binary_search(roots.begin(), roots.end(), original_state))
      selected_roots.push_back(s);
  }
  // Only contexts excluded by a separately proved selector certificate can
  // disappear here. Do not publish a partial/unproved refinement or empty root.
  if (selected_roots.empty()) return false;
  return prove_post_layout_stack_state_equality_on_view(
      original, exact, selected_roots, equality, proof_options);
}

PassResult sink_literal(const std::vector<IrOp>& ops,
                        const PostLayoutControlFlowOptions& options) {
  const auto unchanged = [&] { return PassResult{.ops = ops}; };
  const bool trace = std::getenv("MKPRO_NATIVE_TRACE_SELECTOR_LITERAL_SINK") != nullptr;
  if (!symbolic_geometry(ops))
    return unchanged();
  std::vector<std::size_t> lifts;
  for (std::size_t i = 1; i + 3 < ops.size(); ++i)
    if (ops[i].kind == IrKind::Plain && ops[i].opcode == 0x0e &&
        plain_digit(ops[i - 1]) &&
        role_suffix(ops[i + 1], "late-decimal-selector-high:"))
      lifts.push_back(i);
  if (lifts.empty())
    return unchanged();

  const auto items = lower_ir_to_machine(ops);
  const auto flow = build_post_layout_control_flow(items, options);
  if (!flow.proved) {
    if (trace)
      for (const auto& reason : flow.reasons)
        std::cerr << "[selector-charge-literal-sinking] CFG: " << reason << '\n';
    return unchanged();
  }

  std::vector<std::size_t> machine(ops.size());
  std::vector<int> addresses(ops.size());
  std::map<std::string, std::size_t> labels;
  std::size_t item = 0;
  int address = 0;
  for (std::size_t i = 0; i < ops.size(); ++i) {
    machine[i] = item;
    addresses[i] = address;
    if (ops[i].kind == IrKind::Label) {
      if (!labels.emplace(ops[i].name, next_op(ops, i + 1)).second)
        return unchanged();
      ++item;
    } else {
      item += static_cast<std::size_t>(cells_per_op(ops[i]));
      address += cells_per_op(ops[i]);
    }
  }
  for (const auto lift : lifts) {
    const std::size_t low = next_op(ops, lift + 2);
    const std::size_t call = next_op(ops, low + 1);
    if (call >= ops.size())
      continue;
    std::size_t store = call;
    std::string identity;
    if (ops[call].kind == IrKind::Call || ops[call].kind == IrKind::Jump) {
      const auto* name = std::get_if<std::string>(&ops[call].target);
      const auto target = name == nullptr ? labels.end() : labels.find(*name);
      if (target == labels.end() || target->second >= ops.size())
        continue;
      store = target->second;
      identity = *name;
    } else if (ops[call].kind == IrKind::Store) {
      const auto alias = std::find_if(labels.begin(), labels.end(),
          [store](const auto& entry) { return entry.second == store; });
      if (alias == labels.end())
        continue;
      identity = alias->first;
    } else {
      continue;
    }
    const std::size_t rotate = next_op(ops, store + 1);
    const std::size_t body = next_op(ops, rotate + 1);
    if (body >= ops.size() || ops[body].kind != IrKind::Recall ||
        ops[body].opcode < 0x60 || ops[body].opcode > 0x6e ||
        ops[body].meta.manual_interaction.has_value() ||
        ops[store].kind != IrKind::Store ||
        ops[store].opcode < 0x47 || ops[store].opcode > 0x4e ||
        ops[rotate].kind != IrKind::Plain || ops[rotate].opcode != 0x25 ||
        ops[store].meta.manual_interaction || ops[rotate].meta.manual_interaction ||
        ops[rotate].procedure_boundary.has_value())
      continue;
    const int reg = ops[store].opcode & 15;
    std::vector<Charge> charges;
    bool valid = true;
    std::set<std::size_t> incoming;
    for (std::size_t i = 0; i < ops.size(); ++i) {
      if (ops[i].kind != IrKind::Call && ops[i].kind != IrKind::Jump)
        continue;
      const auto name = std::get_if<std::string>(&ops[i].target);
      const auto entry = name == nullptr ? labels.end() : labels.find(*name);
      if (entry == labels.end() || entry->second != store)
        continue;
      const auto charge = charge_before_call(ops, i, ops[store].register_name);
      if (!charge) { valid = false; break; }
      charges.push_back(*charge);
      incoming.insert(machine[i]);
      valid = valid &&
          incoming_only_from(flow, machine[charge->low], {machine[charge->high]}) &&
          incoming_only_from(flow, machine[i], {machine[charge->low]});
    }
    // A tail entry may fall directly from its selector digits into the
    // shared store. Account for that edge alongside the explicit transfers.
    if (const auto fallthrough = charge_before_call(ops, store, ops[store].register_name)) {
      charges.push_back(*fallthrough);
      incoming.insert(machine[fallthrough->low]);
      valid = valid && incoming_only_from(flow, machine[fallthrough->low],
                                          {machine[fallthrough->high]});
    }
    if (!valid || charges.empty() ||
        !incoming_only_from(flow, machine[store], incoming) ||
        !incoming_only_from(flow, machine[rotate], {machine[store]}))
      continue;
    std::size_t begin = lift;
    while (begin > 0 && plain_digit(ops[begin - 1]))
      --begin;
    if (begin == lift || lift - begin > 8 ||
        !literal_entry_is_closed(items, flow, machine[begin]) ||
        (begin > 0 && ops[begin - 1].kind == IrKind::Plain &&
         ops[begin - 1].opcode >= 0 && ops[begin - 1].opcode <= 0x0c))
      continue;
    for (std::size_t i = begin + 1; i <= lift + 1; ++i)
      valid = valid && incoming_only_from(flow, machine[i], {machine[i - 1]});
    if (!valid)
      continue;

    for (const auto& charge : charges) {
      const auto leaf = labels.find(charge.leaf);
      valid = leaf != labels.end() && leaf->second < ops.size() &&
          entry_converges(items, flow, addresses[body], reg, addresses[leaf->second],
                          charge.call == call);
      if (trace)
        std::cerr << "[selector-charge-literal-sinking] caller=" << charge.call
                  << " constant-caller=" << call << " equality=" << valid << '\n';
      if (!valid)
        break;
    }
    if (!valid)
      continue;
    std::string literal;
    for (std::size_t digit = begin; digit < lift; ++digit)
      literal += static_cast<char>('0' + ops[digit].opcode);
    std::vector<IrOp> result;
    result.reserve(ops.size() - 2);
    for (std::size_t i = 0; i < ops.size(); ++i) {
      // The same fresh-entry proof also permits the first selector digit
      // to supply the lift. Its final stack is identical to B-up + digits.
      if ((i >= begin && i <= lift) || i == rotate)
        continue;
      result.push_back(ops[i]);
      if (i == lift + 1)
        result.back().meta.roles.push_back("selector-sunk-literal-source:" + identity);
      if (i == store) {
        auto& entry = result.back();
        entry.meta.roles.push_back("selector-sunk-literal-id:" + identity);
        entry.meta.roles.push_back("selector-sunk-literal-value:" + literal);
        if (entry.meta.comment.has_value()) {
          const auto position = entry.meta.comment->find("entry-repair=preserve-xyz");
          if (position != std::string::npos)
            entry.meta.comment->replace(position, std::string("entry-repair=preserve-xyz").size(),
                                        "entry-repair=sunk-literal");
        }
        for (std::size_t digit = begin; digit < lift; ++digit) {
          auto moved = ops[digit];
          moved.procedure_name = ops[store].procedure_name;
          moved.hidden = ops[store].hidden;
          result.push_back(std::move(moved));
        }
      }
    }
    if (!build_post_layout_control_flow(lower_ir_to_machine(result), options).proved)
      continue;
    return PassResult{
        .ops = std::move(result), .applied = 1,
        .optimizations = {{
            .name = "selector-charge-literal-sinking",
            .detail = "Moved an ordinary literal behind a shared selector charge; "
                      "proved every caller's selector identity and stack/X1/X2 "
                      "convergence before observation or selector redefinition. "
                      "Removed the entry rotation and explicit lift before layout.",
        }},
    };
  }
  return unchanged();
}

} // namespace

PassResult selector_charge_literal_sinking(const std::vector<IrOp>& ops,
                                           const PassContext& context) {
  PostLayoutControlFlowOptions options;
  options.address_space_model = address_space_model_for_feature_profile(
      effective_optimizer_feature_profile(context.options));
  return sink_literal(ops, options);
}

bool prove_selector_charge_sunk_literal_entry(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    std::size_t store, std::size_t charge_start, int leaf,
    bool deferred_command_targets) {
  const auto reject = [&](std::string_view why) {
    if (std::getenv("MKPRO_NATIVE_TRACE_COPY_TRANSPORT"))
      std::cerr << "[sunk-final] store=" << store << " charge=" << charge_start
                << " leaf=" << leaf << " " << why << '\n';
    return false;
  };
  if (!flow.proved || store >= items.size() || charge_start >= items.size())
    return reject("guard-1");
  const auto id = role_suffix(items[store], "selector-sunk-literal-id:");
  const auto literal = role_suffix(items[store], "selector-sunk-literal-value:");
  if (!id || !literal || literal->size() > 8 ||
      !std::all_of(literal->begin(), literal->end(),
                   [](char c) { return c >= '0' && c <= '9'; }) ||
      items[store].kind != MachineItemKind::Op || items[store].opcode < 0x47 ||
      items[store].opcode > 0x4e || items[store].raw ||
      items[store].manual_interaction.has_value())
    return reject("guard-2");
  const int reg = items[store].opcode & 15;
  std::optional<std::size_t> origin;
  for (std::size_t index = 0; index < items.size(); ++index) {
    if (index != store &&
        role_suffix(items[index], "selector-sunk-literal-id:") == id)
      return reject("guard-3");
    if (role_suffix(items[index], "selector-sunk-literal-source:") == id) {
      if (origin.has_value()) return reject("guard-4");
      origin = index;
    }
  }
  if (!origin || !literal_entry_is_closed(items, flow, *origin))
    return reject("guard-5");

  const auto next = [&](std::size_t index) {
    while (++index < items.size() && items[index].kind == MachineItemKind::Label) {}
    return index;
  };
  std::size_t previous = store;
  const bool coalesced = std::find(items[store].roles.begin(), items[store].roles.end(),
      "selector-sunk-literal-coalesced") != items[store].roles.end();
  if(deferred_command_targets && coalesced)return reject("deferred proof cannot discharge a final data/address equality");
  if (coalesced) {
    // This is a final-artifact obligation, not a trusted historical marker.
    // The unique data-producing charge must actually name this numeric value
    // and the same command at that address after every later layout change.
    const std::size_t source_low = next(*origin);
    const auto source_target = role_suffix(items[*origin], "late-decimal-selector-high:");
    if (!source_target || source_low >= items.size() || literal->size() > 2 ||
        items[*origin].kind != MachineItemKind::Op ||
        items[source_low].kind != MachineItemKind::Op ||
        items[*origin].opcode < 0 || items[*origin].opcode > 9 ||
        items[source_low].opcode < 0 || items[source_low].opcode > 9 ||
        role_suffix(items[source_low], "late-decimal-selector-low:") != source_target ||
        items[*origin].opcode * 10 + items[source_low].opcode != std::stoi(*literal))
      return reject("guard-6");
    int address = 0;
    std::optional<int> target_address;
    for (const auto& item : items) {
      if (item.kind == MachineItemKind::Label) {
        if (item.name == *source_target) {
          if (target_address) return reject("guard-7");
          target_address = address;
        }
      } else {
        ++address;
      }
    }
    if (target_address != std::optional<int>(std::stoi(*literal))) return reject("guard-8");
    // Relocation changes the private selector's numeric value. It must not
    // acquire an ordinary data use, including an indirect memory alias.
    for (std::size_t index = 0; index < items.size(); ++index) {
      const auto& item = items[index];
      if (item.kind != MachineItemKind::Op) continue;
      if (item.opcode == 0x60 + reg) return reject("guard-9");
      const bool memory = (item.opcode >= 0xb0 && item.opcode <= 0xbe) ||
                          (item.opcode >= 0xd0 && item.opcode <= 0xde);
      if (!memory) continue;
      const auto targets = flow.indirect_memory_targets.find(index);
      if ((item.opcode & 15) == reg || targets == flow.indirect_memory_targets.end() ||
          std::find(targets->second.begin(), targets->second.end(), reg) !=
              targets->second.end()) return reject("guard-10");
    }
  } else {
    for (const char digit : *literal) {
      const std::size_t current = next(previous);
      if (current >= items.size() || items[current].kind != MachineItemKind::Op ||
          items[current].opcode != digit - '0' || items[current].raw ||
          items[current].manual_interaction.has_value() ||
          !incoming_only_from(flow, current, {previous}))
        return reject("guard-11");
      previous = current;
    }
  }
  const std::size_t body = next(previous);
  std::set<std::size_t> body_predecessors{previous};
  if (coalesced && !incoming_only_from(flow, body, body_predecessors))
    for (const auto& [branch, targets] : flow.indirect_flow_targets)
      if (targets.size() == 1 && targets.front().item_index == body &&
          proved_early_null_charge(items, flow, store, branch))
        body_predecessors.insert(branch);
  if (body >= items.size() || items[body].kind != MachineItemKind::Op ||
      items[body].opcode < 0x60 || items[body].opcode > 0x6e ||
      items[body].raw || items[body].manual_interaction.has_value() ||
      !incoming_only_from(flow, body, body_predecessors))
    return reject("guard-12");

  const std::size_t low = next(charge_start);
  if (low >= items.size() || items[charge_start].raw || items[low].raw ||
      items[charge_start].manual_interaction.has_value() ||
      items[low].manual_interaction.has_value() ||
      items[charge_start].kind != MachineItemKind::Op ||
      items[low].kind != MachineItemKind::Op ||
      items[charge_start].opcode < 0 || items[charge_start].opcode > 9 ||
      items[low].opcode < 0 || items[low].opcode > 9 ||
      items[charge_start].opcode * 10 + items[low].opcode != leaf ||
      !incoming_only_from(flow, low, {charge_start}))
    return reject("guard-13");
  const auto high_target = role_suffix(items[charge_start], "late-decimal-selector-high:");
  if (!high_target || role_suffix(items[low], "late-decimal-selector-low:") != high_target ||
      role_suffix(items[charge_start], "late-decimal-selector-register:") !=
          std::optional<std::string>(register_name_for_index(reg)) ||
      role_suffix(items[low], "late-decimal-selector-register:") !=
          std::optional<std::string>(register_name_for_index(reg)))
    return reject("guard-14");

  int body_address = 0;
  for (std::size_t index = 0; index < body; ++index)
    if (items[index].kind != MachineItemKind::Label) ++body_address;
  int execution_leaf=leaf;
  if(deferred_command_targets) {
    std::optional<int> command;
    int physical=0;
    for(const auto& item:items) {
      if(item.kind==MachineItemKind::Label) {
        if(item.name==*high_target) {
          if(command)return reject("ambiguous deferred command identity");
          command=physical;
        }
      }else ++physical;
    }
    if(!command)return reject("missing deferred command identity");
    execution_leaf=*command;
  }
  // The matched query is usually both cheaper and more precise. Preserve
  // the old conservative fallback and its full work budget: this is the
  // same disjunction, not a weaker theorem or a reduced search frontier.
  const bool converges = entry_converges(items, flow, body_address, reg, execution_leaf,
                                         charge_start == *origin, charge_start) ||
      entry_converges(items, flow, body_address, reg, execution_leaf,
                      charge_start == *origin);
  if (!converges) return reject("stack convergence");
  return true;
}


SelectorChargeLiteralLayoutResult optimize_post_layout_selector_charge_literal_sinking(
    const std::vector<MachineItem>& items, const PostLayoutControlFlowOptions& options) {
  const auto reject = [&](const std::string& reason) {
    return SelectorChargeLiteralLayoutResult{.items = items, .reasons = {reason}};
  };
  const bool has_lift = std::any_of(items.begin(), items.end(), [](const auto& item) {
    return item.kind == MachineItemKind::Op && item.opcode == 0x0e &&
           std::find(item.roles.begin(), item.roles.end(), "callee-hole-entry-lift") !=
               item.roles.end();
  });
  if (!has_lift)
    return reject("no compiler-owned selector entry lift");
  if (options.main_formal_opcode || !options.proved_indirect_formal_targets.empty() ||
      !options.opcode_address_words.empty() || has_executable_address_words(items) ||
      std::any_of(items.begin(), items.end(), [](const auto& item) {
        return item.raw || item.formal_opcode || item.indirect_flow_formal_targets;
      }))
    return reject("raw, overlaid or noncanonical entry requires a separate transport proof");
  const auto before = build_post_layout_control_flow(items, options);
  if (!before.proved)
    return reject("input control flow is not authoritative");

  std::map<int, std::size_t> command_at;
  std::map<std::size_t, int> addresses;
  std::map<int, std::string> aliases;
  std::set<std::string> names;
  int address = 0;
  for (std::size_t index = 0; index < items.size(); ++index) {
    const auto& item = items[index];
    if (item.kind == MachineItemKind::Label) {
      aliases.try_emplace(address, item.name);
      names.insert(item.name);
    } else {
      addresses.emplace(index, address);
      if (item.kind == MachineItemKind::Op)
        command_at.emplace(address, index);
      ++address;
    }
  }
  const int input_cells = address;
  std::map<std::size_t, std::string> identities;
  std::map<std::size_t, std::string> generated;
  std::size_t serial = 0;
  const auto identity = [&](std::size_t index) -> std::string {
    if (const auto found = identities.find(index); found != identities.end())
      return found->second;
    const auto location = addresses.find(index);
    if (location == addresses.end() || items[index].kind != MachineItemKind::Op)
      return {};
    std::string name;
    if (const auto alias = aliases.find(location->second); alias != aliases.end()) {
      name = alias->second;
    } else {
      do {
        name = "__selector_literal_identity_" + std::to_string(serial++);
      } while (names.contains(name));
      names.insert(name);
      generated.emplace(index, name);
    }
    identities.emplace(index, name);
    return name;
  };
  auto symbolic = items;
  const auto symbolize = [&](IrTarget& target) {
    const auto* numeric = std::get_if<int>(&target);
    if (numeric == nullptr)
      return true;
    const auto found = command_at.find(*numeric);
    if (found == command_at.end())
      return false;
    target = identity(found->second);
    return true;
  };
  for (auto& item : symbolic) {
    if (item.kind == MachineItemKind::Address && !symbolize(item.target))
      return reject("direct operand does not name an executable command");
    if (item.indirect_flow_targets)
      for (auto& target : *item.indirect_flow_targets)
        if (!symbolize(target))
          return reject("indirect operand does not name an executable command");
  }
  for (const auto& [source, targets] : before.indirect_flow_targets) {
    identity(source);
    for (const auto& target : targets)
      identity(target.item_index);
  }
  for (const auto& [source, unused] : before.indirect_memory_targets) {
    (void)unused;
    identity(source);
  }
  for (const auto& entry : before.external_entries) {
    identity(entry.entry.item_index);
    for (const auto& frame : entry.return_stack)
      identity(frame.item_index);
  }
  if (before.empty_return_target)
    identity(before.empty_return_target->item_index);

  std::vector<MachineItem> named;
  named.reserve(symbolic.size() + generated.size());
  for (std::size_t index = 0; index < symbolic.size(); ++index) {
    if (const auto label = generated.find(index); label != generated.end())
      named.push_back(MachineItem::label(label->second));
    named.push_back(std::move(symbolic[index]));
  }
  const auto sunk = sink_literal(raise_machine_to_ir(named), options);
  if (sunk.applied == 0)
    return reject("no closed entry passed the literal and stack-equality proof");
  const auto bound = rebind_late_bound_decimal_selectors(
      lower_ir_to_machine(sunk.ops), {.minimum_target_address = 0});
  if (!bound.diagnostics.empty())
    return reject("final decimal selector charges could not be rebound");
  const auto after = build_post_layout_control_flow(bound.items, options);
  if (!after.proved)
    return reject("final control flow is not authoritative");

  std::map<std::string, std::size_t> final_labels;
  std::vector<std::string> pending;
  int output_cells = 0;
  for (std::size_t index = 0; index < bound.items.size(); ++index) {
    if (bound.items[index].kind == MachineItemKind::Label) {
      pending.push_back(bound.items[index].name);
    } else {
      for (const auto& label : pending)
        final_labels.emplace(label, index);
      pending.clear();
      ++output_cells;
    }
  }
  const auto mapped = [&](std::size_t index) -> std::optional<std::size_t> {
    const auto name = identities.find(index);
    if (name == identities.end())
      return std::nullopt;
    const auto target = final_labels.find(name->second);
    if (target == final_labels.end())
      return std::nullopt;
    return target->second;
  };
  // No preload is an input to this transaction: require every runtime
  // indirect destination to retain both command identity and exact address.
  for (const auto& [source, targets] : before.indirect_flow_targets) {
    const auto next_source = mapped(source);
    if (!next_source || bound.items[*next_source].opcode != items[source].opcode)
      return reject("an indirect consumer lost its command identity");
    const auto found = after.indirect_flow_targets.find(*next_source);
    if (found == after.indirect_flow_targets.end() || found->second.size() != targets.size())
      return reject("the complete indirect target set changed");
    for (const auto& target : targets) {
      const auto next_target = mapped(target.item_index);
      if (!next_target || std::none_of(found->second.begin(), found->second.end(),
          [&](const auto& candidate) {
            return candidate.item_index == *next_target && candidate.address == target.address;
          }))
        return reject("an indirect target would require a separate selector/layout transaction");
    }
  }
  for (const auto& [source, targets] : before.indirect_memory_targets) {
    const auto next_source = mapped(source);
    if (!next_source || bound.items[*next_source].opcode != items[source].opcode)
      return reject("an indirect memory consumer changed");
    const auto found = after.indirect_memory_targets.find(*next_source);
    if (found == after.indirect_memory_targets.end() || found->second != targets)
      return reject("an indirect memory target set changed");
  }
  if (before.external_entries.size() != after.external_entries.size())
    return reject("the set of external entries changed");
  for (const auto& entry : before.external_entries) {
    const auto next_entry = mapped(entry.entry.item_index);
    if (!next_entry || std::none_of(after.external_entries.begin(), after.external_entries.end(),
        [&](const auto& candidate) {
          if (candidate.entry.item_index != *next_entry || candidate.kind != entry.kind ||
              candidate.manual_interaction != entry.manual_interaction ||
              candidate.return_stack.size() != entry.return_stack.size())
            return false;
          for (std::size_t frame = 0; frame < entry.return_stack.size(); ++frame)
            if (mapped(entry.return_stack[frame].item_index) !=
                std::optional<std::size_t>(candidate.return_stack[frame].item_index))
              return false;
          return true;
        }))
      return reject("an external entry or its return frames changed identity");
  }
  if (before.empty_return_target.has_value() != after.empty_return_target.has_value() ||
      (before.empty_return_target &&
       (mapped(before.empty_return_target->item_index) !=
            std::optional<std::size_t>(after.empty_return_target->item_index) ||
        before.empty_return_target->address != after.empty_return_target->address)))
    return reject("the physical empty-return continuation moved");

  int proved_entries = 0;
  for (std::size_t store = 0; store < bound.items.size(); ++store) {
    if (!role_suffix(bound.items[store], "selector-sunk-literal-id:"))
      continue;
    const std::string reg = register_name_for_index(bound.items[store].opcode & 15);
    int entries = 0;
    for (std::size_t high = 0; high < bound.items.size(); ++high) {
      if (!role_suffix(bound.items[high], "late-decimal-selector-high:") ||
          role_suffix(bound.items[high], "late-decimal-selector-register:") != reg)
        continue;
      std::size_t low = high + 1;
      while (low < bound.items.size() && bound.items[low].kind == MachineItemKind::Label)
        ++low;
      if (low == bound.items.size() ||
          !prove_selector_charge_sunk_literal_entry(
              bound.items, after, store, high,
              bound.items[high].opcode * 10 + bound.items[low].opcode))
        return reject("a final selector entry did not re-prove stack/X1/X2 convergence");
      ++entries;
    }
    if (entries == 0)
      return reject("a final literal has no proved producer entry");
    proved_entries += entries;
  }
  if (proved_entries == 0 || output_cells >= input_cells)
    return reject("the final proved artifact is not smaller");
  auto optimizations = sunk.optimizations;
  optimizations.push_back({
      .name = "post-layout-selector-charge-literal-sinking",
      .detail = "Revisited an explicit or fallthrough selector entry after layout; removed " +
                std::to_string(input_cells - output_cells) +
                " cells while preserving every indirect address, external entry and return "
                "frame, and re-proving the delivered literal and stack/X1/X2 contract.",
  });
  return {
      .items = bound.items, .final_control_flow = after,
      .optimizations = std::move(optimizations), .applied = sunk.applied,
      .removed_cells = input_cells - output_cells,
  };
}


namespace {
// The taken edge skips the shared store. The preceding two straight-line
// stores must deliver the identical X to the private selector and low counter.
// On every other path reject any observation of the speculative write.
std::optional<std::size_t> early_charge_shape(const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow, std::size_t store, std::size_t branch) {
  if (!flow.proved || store >= items.size() || branch < 2 || branch >= items.size() ||
      items[branch].kind != MachineItemKind::Op || items[branch].opcode < 0x70 ||
      items[branch].opcode > 0x73 || items[store].kind != MachineItemKind::Op ||
      items[store].opcode < 0x47 || items[store].opcode > 0x4e ||
      !role_suffix(items[store], "selector-sunk-literal-id:") ||
      std::find(items[store].roles.begin(), items[store].roles.end(),"selector-sunk-literal-coalesced")==items[store].roles.end()) return {};
  const auto physical=[&](std::size_t i,int c){
    return items[i].kind==MachineItemKind::Op && !items[i].raw && !items[i].manual_interaction &&
           !items[i].procedure_boundary && items[i].opcode==c;
  };
  const int reg=items[store].opcode&15;
  if(!physical(branch-2,0x40+reg)||!physical(branch-1,0x40+(items[branch].opcode&15))||
     !incoming_only_from(flow,branch-1,{branch-2})||!incoming_only_from(flow,branch,{branch-1})) return {};
  std::size_t body=store+1;while(body<items.size()&&items[body].kind==MachineItemKind::Label)++body;
  const auto found=flow.indirect_flow_targets.find(branch);
  if(body>=items.size()||found==flow.indirect_flow_targets.end()||found->second.size()!=1 ||
     found->second.front().address!=99) return {};
  // The null arm may bypass one direct, effect-free argument recall.
  // Its actual first instruction must itself be a recall. The all-unequal
  // stack proof at that landing then covers the skipped lift and X2 as well
  // as the ordinary charge difference. No nonzero invocation is retargeted.
  if(found->second.front().item_index!=body) {
    const auto& skipped=items[body];
    if(skipped.opcode<0x60 || skipped.opcode>0x6e || !physical(body,skipped.opcode) ||
       skipped.hidden || skipped.formal_opcode || skipped.indirect_flow_targets ||
       skipped.indirect_memory_targets || !skipped.semantic_call_origins.empty())return {};
    do { ++body; } while(body<items.size() && items[body].kind==MachineItemKind::Label);
    if(body>=items.size() || found->second.front().item_index!=body ||
       items[body].opcode<0x60 || items[body].opcode>0x6e ||
       !physical(body,items[body].opcode) || items[body].hidden || items[body].formal_opcode)return {};
  }
  std::set<std::size_t> pending,seen;
  for(std::size_t s=0;s<flow.execution_states.size();++s) {
    const auto& st=flow.execution_states[s];
    if(st.operand_item_index && *st.operand_item_index>=branch-2 && *st.operand_item_index<=branch)return {};
    if(st.item_index!=branch)continue;
    for(auto e:flow.execution_edges[s]) {
      if(e.kind==PostLayoutExecutionEdgeKind::Fallthrough)pending.insert(e.target_state);
      else if(e.kind!=PostLayoutExecutionEdgeKind::IndirectTarget||flow.execution_states[e.target_state].item_index!=body)return {};
    }
  }
  if(pending.empty())return {};
  while(!pending.empty()){
    const auto s=*pending.begin();pending.erase(pending.begin());if(!seen.insert(s).second)continue;
    const auto i=flow.execution_states[s].item_index;const auto& it=items[i];const int c=it.opcode;
    if(it.kind!=MachineItemKind::Op||it.raw||it.manual_interaction||c==0x50)return {};
    if(c==0x40+reg)continue;
    if(c==0x60+reg||(c>=0x70&&(c&15)==reg)||flow.execution_edges[s].empty())return {};
    if((c&0xf0)==0xb0||(c&0xf0)==0xd0){
      const auto t=flow.indirect_memory_targets.find(i);
      if(t==flow.indirect_memory_targets.end()||std::find(t->second.begin(),t->second.end(),reg)!=t->second.end())return {};
    }
    for(auto e:flow.execution_edges[s])pending.insert(e.target_state);
  }
  return branch-2;
}
} // namespace

bool prove_selector_zero_flow_sunk_literal_entry(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    std::size_t store, std::size_t branch, bool require_final_binding) {
  if (!flow.proved || store >= items.size() || branch >= items.size() ||
      items[store].kind != MachineItemKind::Op || items[store].opcode < 0x47 ||
      items[store].opcode > 0x4e || items[branch].kind != MachineItemKind::Op ||
      items[branch].opcode < 0x70 || items[branch].opcode > 0x73 ||
      items[branch].raw || items[branch].manual_interaction ||
      items[branch].procedure_boundary || items[store].raw || items[store].manual_interaction ||
      flow.execution_states.size() != flow.execution_edges.size()) return false;
  const auto target = flow.indirect_flow_targets.find(branch);
  if (target == flow.indirect_flow_targets.end() || target->second.size() != 1U ||
      (target->second.front().item_index != store && !early_charge_shape(items,flow,store,branch)) ||
      (require_final_binding && target->second.front().address != 99)) return false;
  // A normalized subtraction owns the sign/zero word fact. A typed zero or
  // an arbitrary recall is not a canonical positive zero certificate.
  enum class Fact { Unknown, Normalized, Zero };
  std::vector<std::optional<Fact>> values(flow.execution_states.size());
  std::vector<std::size_t> pending;
  const auto merge = [&](std::size_t at, Fact value) {
    if (at >= values.size()) return;
    if (values[at]) {
      if (*values[at] == value) return;
      value = *values[at] == Fact::Unknown || value == Fact::Unknown
          ? Fact::Unknown : Fact::Normalized;
      if (*values[at] == value) return;
    }
    values[at] = value; pending.push_back(at);
  };
  const auto entries = resolve_post_layout_external_entry_contexts(flow);
  if (!entries) return false;
  for (std::size_t s = 0; s < values.size(); ++s)
    if (s == 0U || entries->external[s]) merge(s, Fact::Unknown);
  std::vector<std::vector<std::size_t>> predecessors(values.size());
  for (std::size_t s = 0; s < values.size(); ++s)
    for (const auto& edge : flow.execution_edges[s]) {
      if (edge.target_state >= values.size()) return false;
      predecessors[edge.target_state].push_back(s);
    }
  std::size_t work = 0;
  while (!pending.empty()) {
    if (++work > 100000U) return false;
    const auto s = pending.back(); pending.pop_back();
    const auto& state = flow.execution_states[s];
    if (state.item_index >= items.size()) return false;
    const auto& op = items[state.item_index]; const int code = op.opcode;
    Fact out = *values[s];
    if (op.kind != MachineItemKind::Op || op.raw || op.manual_interaction ||
        op.procedure_boundary || state.operand_item_index) out = Fact::Unknown;
    else if (code == 0x11) out = Fact::Normalized;
    else if (!((code >= 0x40 && code <= 0x4e) || code == 0x51 || code == 0x52 ||
        code == 0x53 || code == 0x54 || code == 0x57 || code == 0x5e ||
        (code >= 0x70 && code <= 0x73))) out = Fact::Unknown;
    for (const auto& edge : flow.execution_edges[s]) {
      Fact value = out;
      if (out != Fact::Unknown &&
          ((code == 0x57 && edge.kind == PostLayoutExecutionEdgeKind::DirectTarget) ||
           (code == 0x5e && edge.kind == PostLayoutExecutionEdgeKind::Fallthrough) ||
           (code >= 0x70 && code <= 0x73 && edge.kind == PostLayoutExecutionEdgeKind::IndirectTarget)))
        value = Fact::Zero;
      merge(edge.target_state, value);
    }
  }
  bool reached = false;
  for (std::size_t s = 0; s < values.size(); ++s) {
    if (flow.execution_states[s].item_index != branch) continue;
    if (!values[s] || *values[s] == Fact::Unknown || entries->external[s] ||
        flow.execution_states[s].operand_item_index) return false;
    if (predecessors[s].empty()) return false;
    for (const auto before : predecessors[s]) {
      const auto& prior_state = flow.execution_states[before];
      const auto& prior = items[prior_state.item_index];
      if (prior.kind != MachineItemKind::Op || prior.opcode != 0x40 + (items[branch].opcode & 15) ||
          prior.raw || prior.manual_interaction || prior_state.operand_item_index ||
          prior_state.return_stack != flow.execution_states[s].return_stack ||
          prior_state.formal_return_stack != flow.execution_states[s].formal_return_stack ||
          flow.execution_edges[before].size() != 1U ||
          flow.execution_edges[before].front().kind != PostLayoutExecutionEdgeKind::Fallthrough) return false;
    }
    for (const auto& edge : flow.execution_edges[s])
      if (edge.kind == PostLayoutExecutionEdgeKind::IndirectTarget) {
        if (flow.execution_states[edge.target_state].item_index != target->second.front().item_index) return false;
        reached = true;
      }
  }
  if (!reached) return false;
  std::size_t body = store + 1U;
  while (body < items.size() && items[body].kind == MachineItemKind::Label) ++body;
  const bool coalesced = std::find(items[store].roles.begin(), items[store].roles.end(),
      "selector-sunk-literal-coalesced") != items[store].roles.end();
  if (!coalesced) {
    const auto literal = role_suffix(items[store], "selector-sunk-literal-value:");
    if (!literal) return false;
    for (char digit : *literal) {
      if (body >= items.size() || items[body].kind != MachineItemKind::Op ||
          items[body].opcode != digit - '0') return false;
      do { ++body; } while (body < items.size() && items[body].kind == MachineItemKind::Label);
    }
  }
  const bool early=target->second.front().item_index!=store;
  if(early)body=target->second.front().item_index;
  int entry_address = 0;
  for (std::size_t i = 0; i < body; ++i) if (items[i].kind != MachineItemKind::Label) ++entry_address;
  if (body >= items.size() || items[body].opcode < 0x60 || items[body].opcode > 0x6e)
    return false;
  return entry_converges(items, flow, entry_address,
      items[store].opcode & 15, 0, false, early?branch:store, early);
}

bool prove_selector_zero_flow_null_callback_entry(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    std::size_t store, std::size_t branch) {
  // Callers walking the final CFG see the body, not the skipped store.
  // Recover the logical owner from adjacency and the complete split proof.
  if(store<items.size() && items[store].kind==MachineItemKind::Op &&
     items[store].opcode>=0x60 && items[store].opcode<=0x6e){
    auto owner=store;
    do {if(owner==0)return false;--owner;} while(items[owner].kind==MachineItemKind::Label);
    if(items[owner].kind==MachineItemKind::Op && items[owner].opcode>=0x60 &&
       items[owner].opcode<=0x6e) {
      do {if(owner==0)return false;--owner;} while(items[owner].kind==MachineItemKind::Label);
    }
    if(!early_charge_shape(items,flow,owner,branch))return false;
    store=owner;
  }
  if (!prove_selector_zero_flow_sunk_literal_entry(items, flow, store, branch, true))
    return false;
  const auto first = std::find_if(items.begin(), items.end(), [](const auto& item) {
    return item.kind != MachineItemKind::Label;
  });
  if (first == items.end() || first->kind != MachineItemKind::Op ||
      first->opcode != 0x52 || first->raw || first->manual_interaction)
    return false;
  const auto null_item = static_cast<std::size_t>(first - items.begin());
  const int selector = items[store].opcode & 15;
  bool reached = false;
  for (const auto& [source, targets] : flow.indirect_flow_targets) {
    if (source >= items.size())
      return false;
    const auto& call = items[source];
    const int family = call.opcode & 0xf0;
    if ((call.opcode & 15) != selector || (family != 0x80 && family != 0xa0))
      continue;
    for (const auto& target : targets) {
      if (target.address != 0)
        continue;
      if (target.item_index != null_item || call.raw || call.manual_interaction ||
          call.indirect_flow_formal_targets)
        return false;
      reached = true;
    }
  }
  return reached;
}

std::optional<std::size_t> proved_early_null_charge(const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,std::size_t store,std::size_t branch) {
  auto early=early_charge_shape(items,flow,store,branch);
  if(!early||!prove_selector_zero_flow_null_callback_entry(items,flow,store,branch))return {};
  return early;
}
} // namespace mkpro::core::passes
