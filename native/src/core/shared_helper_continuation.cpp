#include "mkpro/core/detail/basic_opcode_ir_kind.hpp"
#include "mkpro/core/shared_helper_continuation.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"

#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/stack_value_equivalence.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace mkpro::core {

namespace {

struct ArtifactIndex {
  std::vector<int> item_addresses;
  std::map<std::string, int> label_addresses;
  std::map<std::string, std::size_t> label_items;
  std::set<std::string> duplicate_labels;
  std::map<int, std::size_t> cell_items;
  int cells = 0;
};

ArtifactIndex index_artifact(const std::vector<MachineItem>& items) {
  ArtifactIndex index;
  index.item_addresses.resize(items.size(), 0);
  int address = 0;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    index.item_addresses.at(item_index) = address;
    if (item.kind == MachineItemKind::Label) {
      if (index.label_addresses.contains(item.name))
        index.duplicate_labels.insert(item.name);
      index.label_addresses[item.name] = address;
      index.label_items[item.name] = item_index;
      continue;
    }
    index.cell_items[address] = item_index;
    ++address;
  }
  index.cells = address;
  return index;
}

std::optional<std::size_t> previous_cell_item(const std::vector<MachineItem>& items,
                                              std::size_t before) {
  while (before > 0) {
    --before;
    if (items.at(before).kind != MachineItemKind::Label)
      return before;
  }
  return std::nullopt;
}

std::optional<std::size_t> next_cell_item(const std::vector<MachineItem>& items,
                                          std::size_t after) {
  for (++after; after < items.size(); ++after) {
    if (items.at(after).kind != MachineItemKind::Label)
      return after;
  }
  return std::nullopt;
}

IrKind basic_kind_for_opcode(int opcode) {
  return detail::basic_opcode_ir_kind(opcode);
}

bool is_indirect_flow_kind(IrKind kind) {
  return kind == IrKind::IndirectJump || kind == IrKind::IndirectCall ||
         kind == IrKind::IndirectCondJump;
}

bool is_straight_helper_opcode(int opcode) {
  if (opcode_by_code(opcode).takes_address)
    return false;
  switch (basic_kind_for_opcode(opcode)) {
  case IrKind::Store:
  case IrKind::Recall:
  case IrKind::IndirectStore:
  case IrKind::IndirectRecall:
  case IrKind::Plain:
    return true;
  case IrKind::Label:
  case IrKind::Jump:
  case IrKind::CondJump:
  case IrKind::Call:
  case IrKind::Loop:
  case IrKind::IndirectJump:
  case IrKind::IndirectCall:
  case IrKind::IndirectCondJump:
  case IrKind::Return:
  case IrKind::Stop:
  case IrKind::OrphanAddress:
    return false;
  }
  return false;
}

bool supported_commutative_join(int opcode) {
  switch (opcode) {
  case 0x10: // +
  case 0x12: // multiplication
  case 0x36: // K max
  case 0x37: // K and
  case 0x38: // K or
  case 0x39: // K xor
    return true;
  default:
    return false;
  }
}

bool direct_store_opcode(int opcode) {
  return opcode >= 0x40 && opcode <= 0x4e;
}

std::optional<int> address_target(const MachineItem& item, const ArtifactIndex& index,
                                  AddressSpaceModel model) {
  if (item.kind != MachineItemKind::Address)
    return std::nullopt;
  if (item.formal_opcode.has_value()) {
    try {
      return formal_address_info(*item.formal_opcode, model).actual;
    } catch (const std::exception&) {
      return std::nullopt;
    }
  }
  if (const auto* fixed = std::get_if<int>(&item.target))
    return *fixed;
  const auto* label = std::get_if<std::string>(&item.target);
  if (label == nullptr)
    return std::nullopt;
  const auto found = index.label_addresses.find(*label);
  return found == index.label_addresses.end() ? std::nullopt : std::optional<int>(found->second);
}


bool entry_reaches_body(const std::vector<MachineItem>& items,
                        const ArtifactIndex& index, int entry, int body,
                        const SharedHelperContinuationOptions& options) {
  if (entry == body) return true;
  if (entry < 0 || entry > body || body - entry > 48) return false;
  const auto closed_leaf = [&](int address) {
    for (int n = 0; n < 48; ++n, ++address) {
      const auto found = index.cell_items.find(address);
      if (found == index.cell_items.end()) return false;
      const auto& item = items[found->second];
      if (item.kind != MachineItemKind::Op || item.raw || item.manual_interaction ||
          item.indirect_flow_formal_targets || item.opcode == 0x1f)
        return false;
      const auto kind = basic_kind_for_opcode(item.opcode);
      if (kind == IrKind::Return) return n > 0;
      // Follow a certified stable tail transfer, never an indirect call or
      // an address inferred from the instruction comment. Keep the same
      // finite replay bound across all transfers, including cycles.
      if (item.opcode >= 0x87 && item.opcode <= 0x8e) {
        const auto bound = options.proved_indirect_flow_targets.find(found->second);
        if (bound == options.proved_indirect_flow_targets.end() ||
            bound->second.size() != 1 || bound->second.front() < 0)
          return false;
        address = bound->second.front() - 1;
        continue;
      }
      // No nested calls or memory effects in a replayable prologue callee.
      if (kind != IrKind::Plain || opcode_by_code(item.opcode).takes_address) return false;
    }
    return false;
  };
  for (int address = entry; address < body;) {
    const auto found = index.cell_items.find(address);
    if (found == index.cell_items.end()) return false;
    const auto& item = items[found->second];
    if (item.kind != MachineItemKind::Op || item.raw || item.manual_interaction ||
        item.indirect_flow_formal_targets || item.opcode == 0x1f)
      return false;
    const auto kind = basic_kind_for_opcode(item.opcode);
    // Raising an isolated address-taking opcode has no operand and cannot
    // classify a direct call. Its adjacent operand is checked explicitly.
    if (item.opcode == 0x53) {
      const auto operand = index.cell_items.find(address + 1);
      if (operand == index.cell_items.end() || items[operand->second].formal_opcode)
        return false;
      const auto destination = address_target(items[operand->second], index,
                                               options.address_space_model);
      if (!destination || !closed_leaf(*destination)) return false;
      address += 2;
    } else if (kind == IrKind::IndirectCall) {
      const auto destinations = options.proved_indirect_flow_targets.find(found->second);
      if (item.opcode < 0xa7 || item.opcode > 0xae ||
          destinations == options.proved_indirect_flow_targets.end() ||
          destinations->second.size() != 1U ||
          !closed_leaf(destinations->second.front())) return false;
      ++address;
    } else if (kind == IrKind::Plain || kind == IrKind::Store || kind == IrKind::Recall) {
      ++address;
    } else {
      return false;
    }
    if (address > body) return false;
  }
  return true;
}

bool direct_address_artifact_is_relocatable(const std::vector<MachineItem>& items,
                                            const ArtifactIndex& index,
                                            AddressSpaceModel model,
                                            std::vector<std::string>& reasons) {
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind == MachineItemKind::Op && opcode_by_code(item.opcode).takes_address) {
      const std::optional<std::size_t> operand = next_cell_item(items, item_index);
      if (!operand.has_value() || items.at(*operand).kind != MachineItemKind::Address) {
        reasons.push_back("address-taking opcode has no adjacent address operand");
        return false;
      }
      continue;
    }
    if (item.kind != MachineItemKind::Address)
      continue;
    const std::optional<std::size_t> flow = previous_cell_item(items, item_index);
    if (!flow.has_value() || items.at(*flow).kind != MachineItemKind::Op ||
        !opcode_by_code(items.at(*flow).opcode).takes_address) {
      reasons.push_back("artifact contains an orphan address operand");
      return false;
    }
    const std::optional<int> target = address_target(item, index, model);
    if (!target.has_value() || !index.cell_items.contains(*target)) {
      reasons.push_back("address operand does not resolve to an executable command identity");
      return false;
    }
  }
  return true;
}

struct ContinuationShape {
  std::size_t join_item = 0;
  std::size_t store_item = 0;
  int join_opcode = -1;
  int store_opcode = -1;
  bool supported = false;
};

ContinuationShape continuation_shape(const std::vector<MachineItem>& items,
                                     std::size_t flow_end_item) {
  ContinuationShape shape;
  const std::optional<std::size_t> join = next_cell_item(items, flow_end_item);
  if (!join.has_value())
    return shape;
  const std::optional<std::size_t> store = next_cell_item(items, *join);
  if (!store.has_value())
    return shape;
  shape.join_item = *join;
  shape.store_item = *store;
  if (items.at(*join).kind != MachineItemKind::Op || items.at(*store).kind != MachineItemKind::Op) {
    return shape;
  }
  shape.join_opcode = items.at(*join).opcode;
  shape.store_opcode = items.at(*store).opcode;
  shape.supported =
      supported_commutative_join(shape.join_opcode) && direct_store_opcode(shape.store_opcode);
  return shape;
}

bool label_is_executable_entry(const std::vector<MachineItem>& items,
                               const ArtifactIndex& index,
                               std::size_t label_item,
                               const SharedHelperContinuationOptions& options) {
  const MachineItem& label = items.at(label_item);
  if (label.kind != MachineItemKind::Label)
    return false;
  if (label.procedure_boundary == "start")
    return true;
  for (const MachineItem& item : items) {
    if (item.kind != MachineItemKind::Address)
      continue;
    const auto* target = std::get_if<std::string>(&item.target);
    if (target != nullptr && *target == label.name)
      return true;
  }
  const int address = index.item_addresses.at(label_item);
  for (const auto& [flow_item, targets] : options.proved_indirect_flow_targets) {
    (void)flow_item;
    if (std::find(targets.begin(), targets.end(), address) != targets.end())
      return true;
  }
  return false;
}

bool range_has_executable_entry(
    const std::vector<MachineItem>& items, const ArtifactIndex& artifact,
    std::size_t after, std::size_t through,
    const SharedHelperContinuationOptions& options) {
  for (std::size_t item_index = after + 1U;
       item_index <= through && item_index < items.size(); ++item_index) {
    if (items.at(item_index).kind == MachineItemKind::Label &&
        label_is_executable_entry(items, artifact, item_index, options))
      return true;
  }
  return false;
}

int equality_state_key(const StackValueEqualityState& state) {
  return stack_value_equality_key(state);
}

bool apply_x2_edge(StackValueEqualityState& state, X2Effect effect) {
  switch (effect) {
  case X2Effect::Affects:
    state.x2_equal = state.stack_equal.at(0);
    return true;
  case X2Effect::Preserves:
    return true;
  case X2Effect::Restores:
  case X2Effect::Unknown:
    return false;
  }
  return false;
}

std::optional<std::size_t> cell_item_for_address(const ArtifactIndex& index, int address) {
  const auto found = index.cell_items.find(address);
  return found == index.cell_items.end() ? std::nullopt : std::optional<std::size_t>(found->second);
}

struct X2ConvergenceState {
  std::size_t item_index = 0;
  StackValueEqualityState equality;
  bool number_entry_active = false;
};

bool enqueue_successor(std::deque<X2ConvergenceState>& work,
                       const ArtifactIndex& index, int target,
                       const StackValueEqualityState& state,
                       bool number_entry_active,
                       std::vector<std::string>& reasons) {
  const std::optional<std::size_t> item = cell_item_for_address(index, target);
  if (!item.has_value()) {
    reasons.push_back("X2 convergence path leaves the materialized artifact");
    return false;
  }
  work.push_back(X2ConvergenceState{
      .item_index = *item,
      .equality = state,
      .number_entry_active = number_entry_active,
  });
  return true;
}

bool x2_difference_converges(const std::vector<MachineItem>& items, const ArtifactIndex& index,
                             std::size_t start_item, const SharedHelperContinuationOptions& options,
                             std::vector<std::string>& reasons) {
  StackValueEqualityState initial;
  initial.stack_equal = {true, true, true, true};
  initial.x2_equal = false;
  std::deque<X2ConvergenceState> work;
  work.push_back(X2ConvergenceState{
      .item_index = start_item,
      .equality = initial,
  });
  std::set<std::tuple<std::size_t, int, bool>> visited;
  int explored = 0;

  while (!work.empty()) {
    X2ConvergenceState current = work.front();
    work.pop_front();
    const std::size_t item_index = current.item_index;
    StackValueEqualityState state = current.equality;
    if (stack_values_fully_equal(state))
      continue;
    if (++explored > options.maximum_convergence_states) {
      reasons.push_back("X2 convergence proof exceeded its bounded state budget");
      return false;
    }
    if (!visited
             .insert({item_index, equality_state_key(state),
                      current.number_entry_active})
             .second) {
      reasons.push_back("X2 difference can circulate through a non-converged cycle");
      return false;
    }
    if (item_index >= items.size()) {
      reasons.push_back("X2 convergence path reaches outside the artifact");
      return false;
    }
    const MachineItem& item = items.at(item_index);
    if (item.raw || item.manual_interaction.has_value()) {
      reasons.push_back("X2 convergence reaches an opaque or operator-controlled instruction");
      return false;
    }
    if (item.kind == MachineItemKind::Label) {
      const std::optional<std::size_t> next = next_cell_item(items, item_index);
      if (!next.has_value()) {
        reasons.push_back("X2 difference reaches the end of the artifact");
        return false;
      }
      work.push_back(X2ConvergenceState{
          .item_index = *next,
          .equality = state,
          .number_entry_active = current.number_entry_active,
      });
      continue;
    }
    if (item.kind == MachineItemKind::Address) {
      const std::optional<std::size_t> next = next_cell_item(items, item_index);
      if (!next.has_value()) {
        reasons.push_back("X2 difference reaches a terminal address operand");
        return false;
      }
      work.push_back(X2ConvergenceState{
          .item_index = *next,
          .equality = state,
          .number_entry_active = current.number_entry_active,
      });
      continue;
    }

    const IrKind kind = basic_kind_for_opcode(item.opcode);
    const bool direct_jump = item.opcode == 0x51;
    const bool direct_call = item.opcode == 0x53;
    const bool direct_conditional = item.opcode >= 0x57 && item.opcode <= 0x5e;
    if (kind == IrKind::Return || kind == IrKind::Stop) {
      if (!state.stack_equal.at(0)) {
        reasons.push_back("return/stop observes unequal visible X before X2 converges");
        return false;
      }
      state.x2_equal = true;
      continue;
    }
    if (direct_call || kind == IrKind::Call) {
      const std::optional<std::size_t> operand = next_cell_item(items, item_index);
      if (!operand.has_value() || items.at(*operand).kind != MachineItemKind::Address ||
          items.at(*operand).formal_opcode.has_value()) {
        reasons.push_back("nested X2 proof requires an ordinary resolved call entry");
        return false;
      }
      const auto target = address_target(items.at(*operand), index,
                                         options.address_space_model);
      if (!target.has_value() ||
          !enqueue_successor(work, index, *target, state, false, reasons)) {
        reasons.push_back("nested call in X2 proof has no resolved command identity");
        return false;
      }
      // Calls preserve X2 and close numeric entry. Follow their actual body,
      // never an optimistic caller continuation. A return synchronizes X2
      // from the equal visible X and ends this proof, so no unmatched return
      // edge or guessed callee summary is needed. Recursion before convergence
      // is rejected by the same finite-state cycle/budget checks as a jump.
      continue;
    }
    if (kind == IrKind::IndirectCall) {
      const auto targets = options.proved_indirect_flow_targets.find(item_index);
      if (targets == options.proved_indirect_flow_targets.end() || targets->second.empty()) {
        reasons.push_back("nested indirect call in X2 proof lacks a complete target set");
        return false;
      }
      for (int target : targets->second) {
        if (!enqueue_successor(work, index, target, state, false, reasons))
          return false;
      }
      continue;
    }

    if (direct_jump || direct_conditional) {
      const std::optional<std::size_t> operand = next_cell_item(items, item_index);
      if (!operand.has_value() || items.at(*operand).kind != MachineItemKind::Address) {
        reasons.push_back("direct flow in X2 proof has no address operand");
        return false;
      }
      const std::optional<int> target =
          address_target(items.at(*operand), index, options.address_space_model);
      if (!target.has_value()) {
        reasons.push_back("direct flow target in X2 proof cannot be resolved");
        return false;
      }
      if (direct_jump) {
        if (!enqueue_successor(work, index, *target, state, false, reasons))
          return false;
        continue;
      }

      const OpcodeInfo& info = opcode_by_code(item.opcode);
      if (!info.conditional_x2_effect.has_value()) {
        reasons.push_back("conditional flow lacks a path-specific X2 model");
        return false;
      }
      StackValueEqualityState jump_state = state;
      if (!apply_x2_edge(jump_state, info.conditional_x2_effect->jump)) {
        reasons.push_back("conditional jump can restore or obscure unequal X2");
        return false;
      }
      if (!stack_values_fully_equal(jump_state) &&
          !enqueue_successor(work, index, *target, jump_state, false, reasons)) {
        return false;
      }
      StackValueEqualityState fallthrough_state = state;
      if (!apply_x2_edge(fallthrough_state, info.conditional_x2_effect->fallthrough)) {
        reasons.push_back("conditional fallthrough can restore or obscure unequal X2");
        return false;
      }
      if (!stack_values_fully_equal(fallthrough_state)) {
        const std::optional<std::size_t> fallthrough = next_cell_item(items, *operand);
        if (!fallthrough.has_value()) {
          reasons.push_back("non-converged conditional fallthrough leaves the artifact");
          return false;
        }
        work.push_back(X2ConvergenceState{
            .item_index = *fallthrough,
            .equality = fallthrough_state,
        });
      }
      continue;
    }

    if (is_indirect_flow_kind(kind)) {
      const auto targets = options.proved_indirect_flow_targets.find(item_index);
      if (targets == options.proved_indirect_flow_targets.end()) {
        reasons.push_back("indirect flow in X2 proof lacks a complete target map");
        return false;
      }
      if (kind == IrKind::IndirectJump) {
        for (const int target : targets->second) {
          if (!enqueue_successor(work, index, target, state, false, reasons))
            return false;
        }
        continue;
      }
      const OpcodeInfo& info = opcode_by_code(item.opcode);
      if (!info.conditional_x2_effect.has_value()) {
        reasons.push_back("indirect conditional lacks a path-specific X2 model");
        return false;
      }
      StackValueEqualityState jump_state = state;
      if (!apply_x2_edge(jump_state, info.conditional_x2_effect->jump)) {
        reasons.push_back("indirect conditional jump can observe unequal X2");
        return false;
      }
      if (!stack_values_fully_equal(jump_state)) {
        for (const int target : targets->second) {
          if (!enqueue_successor(work, index, target, jump_state, false, reasons))
            return false;
        }
      }
      StackValueEqualityState fallthrough_state = state;
      if (!apply_x2_edge(fallthrough_state, info.conditional_x2_effect->fallthrough)) {
        reasons.push_back("indirect conditional fallthrough can observe unequal X2");
        return false;
      }
      if (!stack_values_fully_equal(fallthrough_state)) {
        const std::optional<std::size_t> fallthrough = next_cell_item(items, item_index);
        if (!fallthrough.has_value()) {
          reasons.push_back("non-converged indirect fallthrough leaves the artifact");
          return false;
        }
        work.push_back(X2ConvergenceState{
            .item_index = *fallthrough,
            .equality = fallthrough_state,
        });
      }
      continue;
    }

    if (item.opcode >= 0x00 && item.opcode <= 0x09) {
      const StackValueEqualityTransfer transfer =
          transfer_decimal_digit_equality(state, current.number_entry_active);
      if (transfer == StackValueEqualityTransfer::Rejected) {
        reasons.push_back("continued decimal entry observes unequal X before X2 convergence");
        return false;
      }
      if (transfer == StackValueEqualityTransfer::Converged)
        continue;
      const std::optional<std::size_t> next = next_cell_item(items, item_index);
      if (!next.has_value()) {
        reasons.push_back("decimal entry reaches the end of the artifact");
        return false;
      }
      work.push_back(X2ConvergenceState{
          .item_index = *next,
          .equality = state,
          .number_entry_active = true,
      });
      continue;
    }

    StackValueEqualityStepKind step_kind = StackValueEqualityStepKind::Plain;
    if (kind == IrKind::Recall || kind == IrKind::IndirectRecall)
      step_kind = StackValueEqualityStepKind::Recall;
    else if (kind == IrKind::Store || kind == IrKind::IndirectStore)
      step_kind = StackValueEqualityStepKind::Store;
    const StackValueEqualityTransfer transfer =
        transfer_stack_value_equality(state, item.opcode, step_kind);
    if (transfer == StackValueEqualityTransfer::Rejected) {
      reasons.push_back("continuation can observe unequal X2 before convergence at physical " +
                        std::to_string(index.item_addresses.at(item_index)) + " (" +
                        opcode_by_code(item.opcode).name + ")");
      return false;
    }
    if (transfer == StackValueEqualityTransfer::Converged)
      continue;
    const std::optional<std::size_t> next = next_cell_item(items, item_index);
    if (!next.has_value()) {
      reasons.push_back("X2 difference reaches the end of the artifact");
      return false;
    }
    work.push_back(X2ConvergenceState{
        .item_index = *next,
        .equality = state,
        .number_entry_active = item.opcode >= 0x0a && item.opcode <= 0x0c,
    });
  }
  return true;
}

bool no_external_entry_to_continuations(const std::vector<MachineItem>& items,
                                        const ArtifactIndex& index,
                                        const std::vector<SharedHelperContinuationCall>& calls,
                                        const SharedHelperContinuationOptions& options,
                                        std::vector<std::string>& reasons) {
  std::set<int> continuation_addresses;
  for (const SharedHelperContinuationCall& call : calls) {
    if (!call.ordinary)
      continue;
    continuation_addresses.insert(index.item_addresses.at(call.join_item_index));
    continuation_addresses.insert(index.item_addresses.at(call.store_item_index));
  }
  for (const auto& [flow_item, targets] : options.proved_indirect_flow_targets) {
    if (flow_item >= items.size()) {
      reasons.push_back("indirect target map contains an out-of-range item index");
      return false;
    }
    for (const int target : targets) {
      if (continuation_addresses.contains(target)) {
        reasons.push_back("proved indirect flow can enter a removable continuation cell");
        return false;
      }
    }
  }
  return true;
}

} // namespace

namespace {
struct SharedHelperRelocationCheck {
  bool checked = false;
  bool supported = false;
  std::vector<std::string> reasons;
};
SharedHelperContinuationProof
verify_shared_helper_continuation_indexed(const std::vector<MachineItem>& items,
                                  const std::string& helper_label,
                                  const SharedHelperContinuationOptions& options,
                                  const ArtifactIndex& index,
                                  SharedHelperRelocationCheck& relocation) {
  SharedHelperContinuationProof proof;
  proof.helper_label = helper_label;
  proof.input_cells = index.cells;

  if (index.duplicate_labels.contains(helper_label)) {
    proof.reasons.push_back("helper label is duplicated");
    return proof;
  }
  const auto root_item = index.label_items.find(helper_label);
  const auto root_address = index.label_addresses.find(helper_label);
  if (root_item == index.label_items.end() || root_address == index.label_addresses.end()) {
    proof.reasons.push_back("helper label is absent from the artifact");
    return proof;
  }
  proof.helper_label_item_index = root_item->second;
  proof.helper_body_start_address = root_address->second;
  if (!relocation.checked) {
    relocation.supported = direct_address_artifact_is_relocatable(
        items, index, options.address_space_model, relocation.reasons);
    relocation.checked = true;
  }
  if (!relocation.supported) {
    proof.reasons = relocation.reasons;
    return proof;
  }

  bool found_return = false;
  for (std::size_t item_index = root_item->second + 1U; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    const int address = index.item_addresses.at(item_index);
    if (item.kind == MachineItemKind::Label) {
      if (!found_return) {
        if (address != proof.helper_body_start_address &&
            label_is_executable_entry(items, index, item_index, options)) {
          proof.reasons.push_back("helper has a secondary executable entry label");
          break;
        }
        // Final relayouts retain opaque command-identity labels. A label with
        // no direct or proved indirect predecessor is metadata, not another
        // executable helper entry.
        continue;
      }
      if (item.procedure_boundary == "end") {
        proof.helper_block_end_item_index = item_index + 1U;
        continue;
      }
      break;
    }
    if (found_return)
      break;
    if (item.kind != MachineItemKind::Op) {
      proof.reasons.push_back("helper body contains address data");
      break;
    }
    const IrKind kind = basic_kind_for_opcode(item.opcode);
    if (kind == IrKind::Return) {
      found_return = true;
      proof.helper_return_item_index = item_index;
      proof.helper_return_address = address;
      proof.helper_block_end_item_index = item_index + 1U;
      continue;
    }
    if (!is_straight_helper_opcode(item.opcode)) {
      proof.reasons.push_back("helper body contains control flow");
      break;
    }
    proof.helper_body_end_address = address;
    ++proof.helper_body_cells;
  }
  if (!found_return)
    proof.reasons.push_back("helper has no explicit return");
  if (proof.helper_body_cells <= 0)
    proof.reasons.push_back("helper has no straight-line body");

  std::vector<SharedHelperContinuationCall> calls;
  const auto accepts_entry = [&](int entry) {
    return entry == proof.helper_body_start_address ||
        (options.allow_entry_prologues &&
         entry_reaches_body(items, index, entry, proof.helper_body_start_address, options));
  };
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const auto& item = items[item_index];
    if (item.kind == MachineItemKind::Op) {
      const auto kind = basic_kind_for_opcode(item.opcode);
      if (is_indirect_flow_kind(kind)) {
        const auto targets = options.proved_indirect_flow_targets.find(item_index);
        if (targets == options.proved_indirect_flow_targets.end()) {
          proof.reasons.push_back("indirect flow lacks a complete target map");
          continue;
        }
        for (int entry : targets->second) {
          if (!accepts_entry(entry)) continue;
          if (kind != IrKind::IndirectCall || targets->second.size() != 1U) {
            proof.reasons.push_back("helper/prologue has a non-call or ambiguous entry");
            continue;
          }
          const auto shape = continuation_shape(items, item_index);
          calls.push_back({.call_item_index = item_index, .operand_item_index = item_index,
              .join_item_index = shape.join_item, .store_item_index = shape.store_item,
              .call_address = index.item_addresses[item_index],
              .entry_address = entry, .entry_item_index = index.cell_items.at(entry),
              .indirect = true});
        }
      }
    }
    if (item.kind != MachineItemKind::Address) continue;
    const auto entry = address_target(item, index, options.address_space_model);
    if (!entry || !accepts_entry(*entry)) continue;
    const auto call = previous_cell_item(items, item_index);
    if (!call || items[*call].kind != MachineItemKind::Op || items[*call].opcode != 0x53 ||
        (options.allow_entry_prologues && item.formal_opcode)) {
      proof.reasons.push_back("helper/prologue has a non-direct-call reference");
      continue;
    }
    const auto shape = continuation_shape(items, item_index);
    calls.push_back({.call_item_index = *call, .operand_item_index = item_index,
        .join_item_index = shape.join_item, .store_item_index = shape.store_item,
        .call_address = index.item_addresses[*call], .entry_address = *entry,
        .entry_item_index = index.cell_items.at(*entry), .indirect = false});
  }
  int first_entry = proof.helper_body_start_address;
  for (const auto& call : calls) first_entry = std::min(first_entry, call.entry_address);
  if (first_entry < proof.helper_body_start_address) {
    int before_address=first_entry-1;
    bool padding_proved=true;
    while(before_address>=0){
      const auto preceding=index.cell_items.find(before_address);
      if(preceding==index.cell_items.end())break;
      const auto& item=items[preceding->second];
      if(item.kind!=MachineItemKind::Op || item.opcode!=0x54)break;
      const auto* complete=options.exact_control;
      if(!complete || !complete->proved || item.raw || item.manual_interaction ||
          std::any_of(complete->execution_states.begin(),complete->execution_states.end(),[&](const auto& state){return state.item_index==preceding->second;}) ||
          std::any_of(complete->external_entries.begin(),complete->external_entries.end(),[&](const auto& entry){return entry.entry.item_index==preceding->second;})){
        padding_proved=false;break;
      }
      --before_address;
    }
    const auto before = index.cell_items.find(before_address);
    bool closed = false;
    if (before != index.cell_items.end()) {
      const auto& item = items[before->second];
      const auto kind = item.kind == MachineItemKind::Op
          ? basic_kind_for_opcode(item.opcode) : IrKind::OrphanAddress;
      closed = kind == IrKind::Return || kind == IrKind::IndirectJump ||
          (kind == IrKind::Stop && item.stop_disposition == StopDisposition::Terminal);
      if (item.kind == MachineItemKind::Address) {
        const auto flow = previous_cell_item(items, before->second);
        closed = flow && items[*flow].kind == MachineItemKind::Op &&
            items[*flow].opcode == 0x51;
      }
    }
    if (!closed || !padding_proved) proof.reasons.push_back("helper prologue has an unproved fallthrough entry");
  }
  if (calls.size() != 3U)
    proof.reasons.push_back(
        "helper does not have a complete set of exactly three proved calls");

  std::map<std::pair<int, int>, std::vector<std::size_t>> shape_calls;
  for (std::size_t call_index = 0; call_index < calls.size(); ++call_index) {
    const ContinuationShape shape =
        continuation_shape(items, calls.at(call_index).operand_item_index);
    if (shape.supported)
      shape_calls[{shape.join_opcode, shape.store_opcode}].push_back(call_index);
  }
  std::optional<std::pair<int, int>> selected_shape;
  for (const auto& [shape, members] : shape_calls) {
    if (members.size() != 2U)
      continue;
    if (selected_shape.has_value()) {
      proof.reasons.push_back("more than one continuation pair is structurally ambiguous");
      break;
    }
    selected_shape = shape;
  }
  if (!selected_shape.has_value()) {
    proof.reasons.push_back(
        "no unique pair uses the same commutative join and direct store continuation");
  } else {
    proof.join_opcode = selected_shape->first;
    proof.store_opcode = selected_shape->second;
    proof.continuation_cells = 2;
    for (SharedHelperContinuationCall& call : calls) {
      const ContinuationShape shape = continuation_shape(items, call.operand_item_index);
      call.ordinary = shape.supported && shape.join_opcode == proof.join_opcode &&
                      shape.store_opcode == proof.store_opcode;
      if (call.ordinary) {
        if (range_has_executable_entry(items, index, call.operand_item_index,
                                       call.store_item_index, options)) {
          proof.reasons.push_back(
              "removable continuation contains an executable entry label");
        }
        proof.ordinary_call_item_indices.push_back(call.call_item_index);
        const std::optional<std::size_t> after_store = next_cell_item(items, call.store_item_index);
        if (!after_store.has_value()) {
          proof.reasons.push_back("ordinary continuation has no following convergence path");
        } else {
          std::vector<std::string> convergence_reasons;
          if (!x2_difference_converges(items, index, *after_store, options,
                                       convergence_reasons)) {
            proof.reasons.push_back("ordinary call at physical " +
                                    std::to_string(call.call_address) +
                                    " lacks an X2 convergence proof: " +
                                    (convergence_reasons.empty() ? std::string("unknown reason")
                                                                 : convergence_reasons.front()));
          }
        }
      } else {
        if (call.entry_address != proof.helper_body_start_address)
          proof.reasons.push_back("divergent call must enter the common body directly");
        proof.divergent_call_item_index = call.call_item_index;
      }
    }
  }
  proof.calls = calls;

  const int helper_begin = proof.helper_body_start_address;
  const int helper_end = proof.helper_return_address;
  std::set<std::size_t> admitted_indirect_calls;
  for (const SharedHelperContinuationCall& call : calls) {
    if (call.indirect)
      admitted_indirect_calls.insert(call.call_item_index);
  }
  for (const auto& [flow_item, targets] : options.proved_indirect_flow_targets) {
    if (flow_item >= items.size()) {
      proof.reasons.push_back("indirect target map contains an out-of-range item index");
      continue;
    }
    for (const int target : targets) {
      const bool admitted_root_call =
          target == helper_begin && admitted_indirect_calls.contains(flow_item);
      if (target >= helper_begin && target <= helper_end && !admitted_root_call)
        proof.reasons.push_back("proved indirect flow can enter the helper body");
    }
  }
  (void)no_external_entry_to_continuations(items, index, calls, options, proof.reasons);

  proof.proved = proof.reasons.empty();
  return proof;
}

} // namespace

SharedHelperContinuationProof verify_shared_helper_continuation(
    const std::vector<MachineItem>& items, const std::string& helper_label,
    const SharedHelperContinuationOptions& options) {
  const auto index = index_artifact(items);
  SharedHelperRelocationCheck relocation;
  return verify_shared_helper_continuation_indexed(
      items, helper_label, options, index, relocation);
}

bool has_shared_helper_continuation_shape(const std::vector<MachineItem>& items) {
  std::array<std::uint16_t, 256> observed{};
  bool pair = false;
  std::size_t calls = 0;
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto& item = items[i];
    if (item.kind != MachineItemKind::Op) continue;
    std::size_t end = i;
    if (item.opcode == 0x53) {
      const auto operand = next_cell_item(items, i);
      if (!operand || items[*operand].kind != MachineItemKind::Address) continue;
      end = *operand;
    } else if (basic_kind_for_opcode(item.opcode) != IrKind::IndirectCall) {
      continue;
    }
    ++calls;
    if (!pair) {
      const auto shape = continuation_shape(items, end);
      if (shape.supported) {
        const auto bit = static_cast<std::uint16_t>(1U << (shape.store_opcode & 15));
        auto& matches = observed[static_cast<std::size_t>(shape.join_opcode)];
        pair = (matches & bit) != 0U;
        matches = static_cast<std::uint16_t>(matches | bit);
      }
    }
    if (calls >= 3U && pair) return true;
  }
  return false;
}

void visit_shared_helper_continuations(
    const std::vector<MachineItem>& items,
    const SharedHelperContinuationOptions& options,
    const std::function<bool(SharedHelperContinuationProof)>& visitor) {
  if (!visitor) return;
  const auto index = index_artifact(items);
  SharedHelperRelocationCheck relocation;
  for (const auto& [label, address] : index.label_addresses) {
    (void)address;
    if (!visitor(verify_shared_helper_continuation_indexed(
            items, label, options, index, relocation))) break;
  }
}

bool shared_helper_entry_reaches_body(
    const std::vector<MachineItem>& items, int entry_address, int body_address,
    const SharedHelperContinuationOptions& options) {
  return entry_reaches_body(items, index_artifact(items), entry_address, body_address, options);
}

SharedHelperContinuationProof
find_shared_helper_continuation(const std::vector<MachineItem>& items,
                                const SharedHelperContinuationOptions& options) {
  SharedHelperContinuationProof selected;
  visit_shared_helper_continuations(items, options, [&](auto candidate) {
    if (candidate.proved) { selected = std::move(candidate); return false; }
    if (selected.reasons.empty()) selected = std::move(candidate);
    return true;
  });
  return selected;
}

} // namespace mkpro::core
