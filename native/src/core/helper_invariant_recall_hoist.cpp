#include "mkpro/core/helper_invariant_recall_hoist.hpp"

#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/stable_register_value_flow.hpp"
#include "mkpro/core/stack_value_equivalence.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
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

constexpr int kDirectCallOpcode = 0x53;
constexpr int kReturnOpcode = 0x52;
constexpr int kStopOpcode = 0x50;
constexpr int kDirectJumpOpcode = 0x51;
constexpr int kAndOpcode = 0x37;
constexpr int kOrOpcode = 0x38;
constexpr int kFirstDirectStoreOpcode = 0x40;
constexpr int kLastDirectStoreOpcode = 0x4e;
constexpr int kFirstDirectRecallOpcode = 0x60;
constexpr int kLastDirectRecallOpcode = 0x6e;
constexpr int kRegisterCount = 15;
// Four stack cells bound argument staging and permutation discovery. Larger
// bundles are rejected; no source identity or unbounded permutation search is used.
constexpr std::size_t kMaxCallPreparationCells = 4;

struct ArtifactIndex {
  std::vector<int> item_addresses;
  std::map<std::string, std::size_t> label_items;
  std::map<std::string, int> label_addresses;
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
      if (index.label_items.contains(item.name))
        index.duplicate_labels.insert(item.name);
      index.label_items[item.name] = item_index;
      index.label_addresses[item.name] = address;
    } else {
      index.cell_items[address] = item_index;
      ++address;
    }
  }
  index.cells = address;
  return index;
}

void add_reason(HelperInvariantRecallHoistProof& proof, std::string reason) {
  if (std::find(proof.reasons.begin(), proof.reasons.end(), reason) == proof.reasons.end())
    proof.reasons.push_back(std::move(reason));
}

int inserted_recall_cells(const HelperInvariantRecallHoistProof& proof) {
  return 1 + (proof.swap_return_operands ? 1 : 0) + (proof.preserve_entry_x ? 1 : 0);
}

int inserted_callsite_swap_cells(const HelperInvariantRecallHoistProof& proof) {
  return static_cast<int>(std::count_if(
      proof.calls.begin(), proof.calls.end(),
      [](const HelperInvariantRecallCall& call) { return call.insert_swap_before_join; }));
}

bool is_direct_recall(int opcode) {
  return opcode >= kFirstDirectRecallOpcode && opcode <= kLastDirectRecallOpcode;
}

bool is_direct_store(int opcode) {
  return opcode >= kFirstDirectStoreOpcode && opcode <= kLastDirectStoreOpcode;
}

bool is_direct_register_alias(int opcode) {
  return opcode == 0x4f || opcode == 0x6f;
}

bool is_commutative_join(int opcode) {
  return opcode == kAndOpcode || opcode == kOrOpcode;
}

bool is_ordinary_op(const MachineItem& item) {
  return item.kind == MachineItemKind::Op && !item.raw &&
         !item.manual_interaction.has_value();
}

std::vector<std::size_t> preceding_argument_recalls(
    const std::vector<MachineItem>& items, std::size_t call_item) {
  std::vector<std::size_t> recalls;
  for (std::size_t distance = 1;
       distance <= kMaxCallPreparationCells + 1U && distance <= call_item; ++distance) {
    const std::size_t candidate = call_item - distance;
    const MachineItem& item = items.at(candidate);
    if (!is_ordinary_op(item) || !is_direct_recall(item.opcode))
      break; // A label, manual entry, raw cell or evaluating command is a boundary.
    recalls.push_back(candidate);
  }
  return recalls;
}

struct CommutativeContinuation {
  std::size_t join_item = 0;
  std::vector<std::size_t> permutations;
};

std::optional<CommutativeContinuation> commutative_continuation(
    const std::vector<MachineItem>& items, std::size_t begin) {
  CommutativeContinuation result;
  for (std::size_t item_index = begin; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (!is_ordinary_op(item))
      return std::nullopt;
    if (is_commutative_join(item.opcode)) {
      result.join_item = item_index;
      return result;
    }
    if ((item.opcode != 0x14 && item.opcode != 0x25) ||
        result.permutations.size() == kMaxCallPreparationCells) {
      return std::nullopt;
    }
    result.permutations.push_back(item_index);
  }
  return std::nullopt;
}

bool is_any_indirect_opcode(int opcode) {
  const int high = opcode & 0xf0;
  return high >= 0x70 && high <= 0xe0;
}

bool is_indirect_flow_opcode(int opcode) {
  const int high = opcode & 0xf0;
  return high == 0x70 || high == 0x80 || high == 0x90 || high == 0xa0 || high == 0xc0 ||
         high == 0xe0;
}

bool is_indirect_call_opcode(int opcode) {
  return (opcode & 0xf0) == 0xa0;
}

bool is_flow_opcode(int opcode) {
  if (opcode == kStopOpcode || opcode == kDirectJumpOpcode || opcode == kReturnOpcode ||
      opcode == kDirectCallOpcode || is_indirect_flow_opcode(opcode)) {
    return true;
  }
  return opcode >= 0x57 && opcode <= 0x5e;
}

bool opcode_accesses_register(int opcode, int register_index) {
  if (is_direct_register_alias(opcode))
    return register_index == 0;
  if (is_direct_store(opcode))
    return opcode - kFirstDirectStoreOpcode == register_index;
  if (is_direct_recall(opcode))
    return opcode - kFirstDirectRecallOpcode == register_index;
  if (is_any_indirect_opcode(opcode))
    return (opcode & 0x0f) == register_index;
  return false;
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

bool has_fallthrough_barrier_before(const std::vector<MachineItem>& items,
                                    std::size_t label_item_index) {
  const std::optional<std::size_t> previous = previous_cell_item(items, label_item_index);
  if (!previous.has_value())
    return false;
  const MachineItem& cell = items.at(*previous);
  if (cell.kind == MachineItemKind::Op)
    return cell.opcode == kStopOpcode || cell.opcode == kReturnOpcode ||
           (cell.opcode & 0xf0) == 0x80;
  if (cell.kind != MachineItemKind::Address || *previous == 0)
    return false;
  const MachineItem& flow = items.at(*previous - 1U);
  return flow.kind == MachineItemKind::Op && flow.opcode == kDirectJumpOpcode;
}

bool helper_entry_after_dead_padding(const std::vector<MachineItem>& items,
    std::size_t label, std::size_t command, const HelperInvariantRecallHoistOptions& options,
    const std::vector<HelperInvariantRecallCall>& calls) {
  if(!options.complete_program_control || command>=items.size())return false;
  auto previous=previous_cell_item(items,label);std::size_t count=0,first=0;
  while(previous && is_ordinary_op(items[*previous]) && items[*previous].opcode==0x54){
    first=*previous;++count;previous=previous_cell_item(items,*previous);
  }
  if(count==0U || !has_fallthrough_barrier_before(items,first))return false;
  for(const auto& item:items)if(item.formal_opcode || item.indirect_flow_formal_targets)return false;
  const auto flow=build_post_layout_control_flow(items,*options.complete_program_control);
  if(!flow.proved || flow.execution_states.size()!=flow.execution_edges.size())return false;
  bool reached=false;
  for(std::size_t to=0;to<flow.execution_states.size();++to){
    if (flow.execution_states[to].item_index != command)
      continue;
    reached = true;
    for(const auto& entry:flow.external_entries)
      if(post_layout_execution_matches_external_entry(flow.execution_states[to],entry))return false;
    bool incoming=false;
    for(std::size_t from=0;from<flow.execution_edges.size();++from)for(const auto& edge:flow.execution_edges[from]){
      if (edge.target_state != to)
        continue;
      incoming = true;
      const auto source=flow.execution_states[from].item_index;if(source>=items.size())return false;
      const int opcode=items[source].opcode;
      if(std::none_of(calls.begin(),calls.end(),[&](const auto& call){return call.call_item_index==source;}))return false;
      if(!((edge.kind==PostLayoutExecutionEdgeKind::DirectTarget && opcode==kDirectCallOpcode) ||
           (edge.kind==PostLayoutExecutionEdgeKind::IndirectTarget && is_indirect_call_opcode(opcode))))return false;
    }
    if(!incoming)return false;
  }
  return reached;
}

struct SymbolicState {
  std::array<std::string, 4> stack;
  std::string x2;
  std::string x1;
  std::array<std::string, kRegisterCount> registers;
};

SymbolicState initial_symbolic_state() {
  SymbolicState result;
  result.stack = {"stack.X", "stack.Y", "stack.Z", "stack.T"};
  result.x2 = "stack.X2";
  result.x1 = "stack.X1";
  for (int index = 0; index < kRegisterCount; ++index)
    result.registers.at(static_cast<std::size_t>(index)) = "reg." + std::to_string(index);
  return result;
}

std::string unary_expression(int opcode, const std::string& value) {
  return "u" + std::to_string(opcode) + "(" + value + ")";
}

std::string binary_expression(int opcode, std::string left, std::string right) {
  if (is_commutative_join(opcode) && right < left)
    std::swap(left, right);
  return "b" + std::to_string(opcode) + "(" + left + "," + right + ")";
}

bool execute_symbolic_op(SymbolicState& state, const MachineItem& item, bool allow_return,
                         std::string& rejection) {
  if (!is_ordinary_op(item)) {
    rejection = "symbolic transfer encountered a raw, manual or non-opcode cell";
    return false;
  }
  const int opcode = item.opcode;
  const std::array<std::string, 4> old = state.stack;
  if (opcode_saves_physical_x1(opcode))
    state.x1 = old.at(0);

  if (is_direct_register_alias(opcode)) {
    rejection = "symbolic transfer encountered an undocumented direct-register alias";
    return false;
  }

  if (is_direct_store(opcode)) {
    state.registers.at(static_cast<std::size_t>(opcode - kFirstDirectStoreOpcode)) = old.at(0);
    return true;
  }
  if (is_direct_recall(opcode)) {
    state.stack = {state.registers.at(static_cast<std::size_t>(opcode - kFirstDirectRecallOpcode)),
                   old.at(0), old.at(1), old.at(2)};
    state.x2 = old.at(0);
    return true;
  }
  if (opcode == kReturnOpcode && allow_return) {
    state.x2 = old.at(0);
    return true;
  }
  if (is_flow_opcode(opcode) || is_any_indirect_opcode(opcode)) {
    rejection = "symbolic transfer encountered control flow or indirect memory";
    return false;
  }

  // Stack-only commands whose metadata is intentionally conservative.
  if (opcode == 0x0d) { // Cx
    state.stack.at(0) = "zero";
    state.x2 = old.at(0);
    return true;
  }
  if (opcode == 0x0e) { // B-up: X, X, Y, Z
    state.stack = {old.at(0), old.at(0), old.at(1), old.at(2)};
    state.x2 = old.at(0);
    return true;
  }
  if (opcode == 0x0f) { // F Bx: X1, X, Y, Z
    state.stack = {state.x1, old.at(0), old.at(1), old.at(2)};
    state.x2 = old.at(0);
    return true;
  }
  if (opcode == 0x14) { // X <-> Y
    state.stack = {old.at(1), old.at(0), old.at(2), old.at(3)};
    return true;
  }
  if (opcode == 0x25) { // F reverse: Y, Z, T, X
    state.stack = {old.at(1), old.at(2), old.at(3), old.at(0)};
    return true;
  }

  const OpcodeInfo& info = opcode_by_code(opcode);
  if (info.takes_address || info.stack_effect == StackEffect::Barrier ||
      info.stack_effect == StackEffect::Unknown || info.x2_effect == X2Effect::Restores ||
      info.x2_effect == X2Effect::Unknown) {
    rejection = "symbolic transfer encountered an unsupported stack/X2 effect";
    return false;
  }

  switch (info.stack_effect) {
  case StackEffect::Preserves:
    state.stack.at(0) = unary_expression(opcode, old.at(0));
    break;
  case StackEffect::Shifts:
    state.stack = {"constant." + std::to_string(opcode), old.at(0), old.at(1), old.at(2)};
    break;
  case StackEffect::ConsumeYDrop:
    state.stack = {binary_expression(opcode, old.at(1), old.at(0)), old.at(2), old.at(3),
                   old.at(3)};
    break;
  case StackEffect::ConsumeYKeep:
    state.stack = {binary_expression(opcode, old.at(1), old.at(0)), old.at(1), old.at(2),
                   old.at(3)};
    break;
  case StackEffect::Exposes:
    state.stack = {old.at(1), old.at(2), old.at(3), old.at(3)};
    break;
  case StackEffect::Barrier:
  case StackEffect::Unknown:
    rejection = "symbolic transfer encountered an unsupported stack effect";
    return false;
  }

  if (info.x2_effect == X2Effect::Affects)
    state.x2 = old.at(0);
  return true;
}

bool same_evaluated_operands(const SymbolicState& left, const SymbolicState& right, int opcode,
                             bool allow_commutative) {
  if (opcode == 0x0d || opcode == 0x0e || opcode == 0x0f || opcode == 0x14 ||
      opcode == 0x25 || is_direct_store(opcode) || is_direct_recall(opcode)) {
    return true;
  }
  const OpcodeInfo& info = opcode_by_code(opcode);
  switch (info.stack_effect) {
  case StackEffect::Preserves:
    return left.stack.at(0) == right.stack.at(0);
  case StackEffect::ConsumeYDrop:
  case StackEffect::ConsumeYKeep:
    if (left.stack.at(0) == right.stack.at(0) && left.stack.at(1) == right.stack.at(1))
      return true;
    return allow_commutative && is_commutative_join(opcode) &&
           left.stack.at(0) == right.stack.at(1) && left.stack.at(1) == right.stack.at(0);
  case StackEffect::Shifts:
  case StackEffect::Exposes:
    return true;
  case StackEffect::Barrier:
  case StackEffect::Unknown:
    return false;
  }
  return false;
}

bool execute_symbolic_pair(SymbolicState& left, SymbolicState& right, const MachineItem& item,
                           bool allow_return, bool allow_commutative, std::string& rejection) {
  if (!is_ordinary_op(item)) {
    rejection = "paired symbolic transfer encountered a raw, manual or non-opcode cell";
    return false;
  }
  if (item.opcode != kReturnOpcode &&
      !same_evaluated_operands(left, right, item.opcode, allow_commutative)) {
    rejection = "symbolic operands diverge before an evaluating command";
    return false;
  }
  std::string left_rejection;
  std::string right_rejection;
  if (!execute_symbolic_op(left, item, allow_return, left_rejection) ||
      !execute_symbolic_op(right, item, allow_return, right_rejection)) {
    rejection = !left_rejection.empty() ? left_rejection : right_rejection;
    return false;
  }
  return true;
}

struct ContinuationProof {
  bool proved = false;
  std::size_t cells = 0;
  std::string reason;
};

std::optional<std::size_t> next_cell_item(const std::vector<MachineItem>& items,
                                          std::size_t start) {
  while (start < items.size()) {
    if (items.at(start).kind != MachineItemKind::Label)
      return start;
    ++start;
  }
  return std::nullopt;
}

int equality_state_key(const StackValueEqualityState& state, bool number_entry_active) {
  return stack_value_equality_key(state) | (number_entry_active ? 64 : 0);
}

bool apply_flow_x2(StackValueEqualityState& state, const OpcodeInfo& info, bool jump,
                   std::string& rejection) {
  X2Effect effect = info.x2_effect;
  if (info.conditional_x2_effect.has_value())
    effect = jump ? info.conditional_x2_effect->jump : info.conditional_x2_effect->fallthrough;
  switch (effect) {
  case X2Effect::Affects:
    state.x2_equal = state.stack_equal.at(0);
    return true;
  case X2Effect::Preserves:
    return true;
  case X2Effect::Restores:
    rejection = "X2 is observed before a proved overwrite";
    return false;
  case X2Effect::Unknown:
    rejection = "control flow has an unknown X2 effect";
    return false;
  }
  rejection = "control flow has an unknown X2 effect";
  return false;
}

bool is_direct_x_conditional(int opcode) {
  return opcode == 0x57 || opcode == 0x59 || opcode == 0x5c || opcode == 0x5e;
}

bool is_direct_loop(int opcode) {
  return opcode == 0x58 || opcode == 0x5a || opcode == 0x5b || opcode == 0x5d;
}

bool is_indirect_conditional(int opcode) {
  const int high = opcode & 0xf0;
  return high == 0x70 || high == 0x90 || high == 0xc0 || high == 0xe0;
}

ContinuationProof prove_continuation(const std::vector<MachineItem>& items,
                                     std::size_t start_item_index, SymbolicState original,
                                     SymbolicState rewritten,
                                     const HelperInvariantRecallHoistOptions& options) {
  ContinuationProof proof;
  if (original.registers != rewritten.registers) {
    proof.reason = "symbolic continuation starts with unequal registers";
    return proof;
  }

  StackValueEqualityState initial;
  for (std::size_t index = 0; index < initial.stack_equal.size(); ++index)
    initial.stack_equal.at(index) = original.stack.at(index) == rewritten.stack.at(index);
  initial.x2_equal = original.x2 == rewritten.x2;
  initial.x1_equal = original.x1 == rewritten.x1;
  if (stack_values_fully_equal(initial)) {
    proof.proved = true;
    return proof;
  }

  const ArtifactIndex artifact = index_artifact(items);
  const auto resolve_address_target = [&](std::size_t address_item) -> std::optional<std::size_t> {
    if (address_item >= items.size() || items.at(address_item).kind != MachineItemKind::Address ||
        items.at(address_item).formal_opcode.has_value()) {
      return std::nullopt;
    }
    const MachineItem& address = items.at(address_item);
    if (const auto* label = std::get_if<std::string>(&address.target)) {
      const auto found = artifact.label_items.find(*label);
      if (found == artifact.label_items.end() || artifact.duplicate_labels.contains(*label))
        return std::nullopt;
      return next_cell_item(items, found->second);
    }
    const auto found = artifact.cell_items.find(std::get<int>(address.target));
    if (found == artifact.cell_items.end())
      return std::nullopt;
    return found->second;
  };
  const auto resolve_numeric_target = [&](int address) -> std::optional<std::size_t> {
    const auto found = artifact.cell_items.find(address);
    if (found == artifact.cell_items.end())
      return std::nullopt;
    return found->second;
  };

  struct WorkState {
    std::size_t item_index = 0;
    StackValueEqualityState equality;
    bool number_entry_active = false;
    std::vector<std::size_t> return_items;
    std::size_t cells = 0;
  };
  const std::optional<std::size_t> start = next_cell_item(items, start_item_index);
  if (!start.has_value()) {
    proof.reason = "symbolic continuation ends before stack/X2 convergence";
    return proof;
  }
  std::vector<WorkState> work = {WorkState{.item_index = *start, .equality = initial}};
  std::set<std::tuple<std::size_t, int, std::vector<std::size_t>>> visited;

  const auto reject = [&](std::string reason) {
    proof.reason = std::move(reason);
    proof.proved = false;
  };
  const auto enqueue = [&](std::vector<WorkState>& queue, std::optional<std::size_t> target,
                           const WorkState& from, StackValueEqualityState equality,
                           bool number_entry_active, std::vector<std::size_t> return_items,
                           std::size_t consumed_cells) -> bool {
    if (!target.has_value()) {
      reject("symbolic continuation reaches the end of the artifact before convergence");
      return false;
    }
    const std::size_t cells = from.cells + consumed_cells;
    proof.cells = std::max(proof.cells, cells);
    if (cells > options.max_continuation_cells) {
      reject("symbolic continuation exceeds the configured bound");
      return false;
    }
    queue.push_back(WorkState{.item_index = *target,
                              .equality = equality,
                              .number_entry_active = number_entry_active,
                              .return_items = std::move(return_items),
                              .cells = cells});
    return true;
  };

  while (!work.empty()) {
    WorkState current = std::move(work.back());
    work.pop_back();
    if (stack_values_fully_equal(current.equality))
      continue;
    if (current.item_index >= items.size()) {
      reject("symbolic continuation leaves the artifact before convergence");
      return proof;
    }
    if (!visited
             .insert({current.item_index,
                      equality_state_key(current.equality, current.number_entry_active),
                      current.return_items})
             .second) {
      continue;
    }
    const MachineItem& item = items.at(current.item_index);
    if (item.kind != MachineItemKind::Op || item.raw) {
      reject("symbolic continuation reaches a raw/address cell before convergence");
      return proof;
    }

    const std::optional<std::size_t> fallthrough =
        next_cell_item(items, current.item_index + 1U);
    const OpcodeInfo& info = opcode_by_code(item.opcode);

    if (item.opcode == kStopOpcode) {
      StackValueEqualityState stopped = current.equality;
      stopped.x2_equal = stopped.stack_equal.at(0);
      if (!stack_values_fully_equal(stopped)) {
        reject("non-converged stack reaches an observable stop");
        return proof;
      }
      continue;
    }
    if (item.opcode == kReturnOpcode) {
      current.equality.x2_equal = current.equality.stack_equal.at(0);
      if (current.return_items.empty()) {
        if (!stack_values_fully_equal(current.equality)) {
          reject("non-converged stack reaches an observable return");
          return proof;
        }
        continue;
      }
      const std::size_t continuation = current.return_items.back();
      current.return_items.pop_back();
      if (!enqueue(work, continuation, current, current.equality, false,
                   std::move(current.return_items), 1U)) {
        return proof;
      }
      continue;
    }

    if (item.opcode == kDirectJumpOpcode || item.opcode == kDirectCallOpcode ||
        is_direct_x_conditional(item.opcode) || is_direct_loop(item.opcode)) {
      const std::optional<std::size_t> operand = fallthrough;
      if (!operand.has_value() || items.at(*operand).kind != MachineItemKind::Address) {
        reject("symbolic continuation reached unresolved direct control flow");
        return proof;
      }
      const std::optional<std::size_t> target = resolve_address_target(*operand);
      const std::optional<std::size_t> after_operand = next_cell_item(items, *operand + 1U);
      if (!target.has_value()) {
        reject("symbolic continuation reached a missing direct target");
        return proof;
      }
      if (item.opcode == kDirectCallOpcode) {
        if (!after_operand.has_value()) {
          reject("symbolic continuation reached a call without a continuation");
          return proof;
        }
        StackValueEqualityState called = current.equality;
        std::string rejection;
        if (!apply_flow_x2(called, info, true, rejection)) {
          reject(std::move(rejection));
          return proof;
        }
        std::vector<std::size_t> returns = current.return_items;
        returns.push_back(*after_operand);
        if (!enqueue(work, target, current, called, false, std::move(returns), 2U))
          return proof;
        continue;
      }
      if (item.opcode == kDirectJumpOpcode) {
        StackValueEqualityState jumped = current.equality;
        std::string rejection;
        if (!apply_flow_x2(jumped, info, true, rejection)) {
          reject(std::move(rejection));
          return proof;
        }
        if (!enqueue(work, target, current, jumped, false, current.return_items, 2U))
          return proof;
        continue;
      }
      if (is_direct_x_conditional(item.opcode) && !current.equality.stack_equal.at(0)) {
        reject("symbolic continuation reaches a branch with unequal X");
        return proof;
      }
      if (!after_operand.has_value()) {
        reject("symbolic continuation reached a conditional without fallthrough");
        return proof;
      }
      for (const auto& [successor, jump] :
           std::array<std::pair<std::optional<std::size_t>, bool>, 2>{
               std::pair{target, true}, std::pair{after_operand, false}}) {
        StackValueEqualityState branched = current.equality;
        std::string rejection;
        if (!apply_flow_x2(branched, info, jump, rejection)) {
          reject(std::move(rejection));
          return proof;
        }
        if (!enqueue(work, successor, current, branched, false, current.return_items, 2U))
          return proof;
      }
      continue;
    }

    if (is_indirect_flow_opcode(item.opcode)) {
      const auto proved_targets = options.proved_indirect_flow_targets.find(current.item_index);
      if (proved_targets == options.proved_indirect_flow_targets.end() ||
          proved_targets->second.empty()) {
        reject("symbolic continuation reaches unknown indirect control flow");
        return proof;
      }
      const int high = item.opcode & 0xf0;
      if (is_indirect_conditional(item.opcode) && !current.equality.stack_equal.at(0)) {
        reject("symbolic continuation reaches an indirect branch with unequal X");
        return proof;
      }
      StackValueEqualityState jumped = current.equality;
      std::string rejection;
      if (!apply_flow_x2(jumped, info, true, rejection)) {
        reject(std::move(rejection));
        return proof;
      }
      for (const int address : proved_targets->second) {
        const std::optional<std::size_t> target = resolve_numeric_target(address);
        if (!target.has_value()) {
          reject("symbolic continuation reaches an out-of-artifact indirect target");
          return proof;
        }
        if (high == 0xa0) {
          if (!fallthrough.has_value()) {
            reject("symbolic continuation reaches an indirect call without a continuation");
            return proof;
          }
          std::vector<std::size_t> returns = current.return_items;
          returns.push_back(*fallthrough);
          if (!enqueue(work, target, current, jumped, false, std::move(returns), 1U))
            return proof;
        } else if (!enqueue(work, target, current, jumped, false, current.return_items, 1U)) {
          return proof;
        }
      }
      if (is_indirect_conditional(item.opcode)) {
        StackValueEqualityState not_taken = current.equality;
        if (!apply_flow_x2(not_taken, info, false, rejection)) {
          reject(std::move(rejection));
          return proof;
        }
        if (!enqueue(work, fallthrough, current, not_taken, false, current.return_items, 1U))
          return proof;
      }
      continue;
    }

    if (item.opcode >= 0x00 && item.opcode <= 0x09) {
      const StackValueEqualityTransfer transfer = transfer_decimal_digit_equality(
          current.equality, current.number_entry_active);
      if (transfer == StackValueEqualityTransfer::Rejected) {
        reject("continued decimal entry observes unequal X");
        return proof;
      }
      if (transfer == StackValueEqualityTransfer::Converged)
        continue;
      if (!enqueue(work, fallthrough, current, current.equality, true,
                   current.return_items, 1U)) {
        return proof;
      }
      continue;
    }

    if (item.opcode == 0x0b && current.number_entry_active) {
      if (transfer_decimal_sign_equality(current.equality, true) ==
          StackValueEqualityTransfer::Rejected) {
        reject("literal sign entry observes unequal X or X2");
        return proof;
      }
      if (!enqueue(work, fallthrough, current, current.equality, true,
                   current.return_items, 1U)) {
        return proof;
      }
      continue;
    }

    StackValueEqualityStepKind step_kind = StackValueEqualityStepKind::Plain;
    if (is_direct_recall(item.opcode) || (item.opcode & 0xf0) == 0xd0)
      step_kind = StackValueEqualityStepKind::Recall;
    else if (is_direct_store(item.opcode) || (item.opcode & 0xf0) == 0xb0)
      step_kind = StackValueEqualityStepKind::Store;
    else if (is_any_indirect_opcode(item.opcode) || is_direct_register_alias(item.opcode)) {
      reject("symbolic continuation reaches unsupported indirect/register-alias memory");
      return proof;
    }
    if (info.x2_effect == X2Effect::Restores && !current.equality.x2_equal) {
      reject("X2 is observed before a proved overwrite");
      return proof;
    }
    const StackValueEqualityTransfer transfer =
        transfer_stack_value_equality(current.equality, item.opcode, step_kind);
    if (transfer == StackValueEqualityTransfer::Rejected) {
      reject(std::string("symbolic continuation observes an unequal value at ") + info.name);
      return proof;
    }
    if (transfer == StackValueEqualityTransfer::Converged)
      continue;
    if (!enqueue(work, fallthrough, current, current.equality, false,
                 current.return_items, 1U)) {
      return proof;
    }
  }

  proof.proved = true;
  return proof;
}

bool simulate_helper_body_pair(const std::vector<MachineItem>& items, std::size_t begin,
                               std::size_t return_index, SymbolicState& original,
                               SymbolicState& rewritten,
                               const std::optional<std::size_t>& rewritten_skip_item,
                               std::string& rejection,
                                const MachineItem* rewritten_return_prefix = nullptr,
                                bool rewritten_return_swap = false) {
  for (std::size_t item_index = begin; item_index < return_index; ++item_index) {
    if (items.at(item_index).kind == MachineItemKind::Label)
      continue;
    if (rewritten_skip_item == item_index) {
      if (!execute_symbolic_op(original, items.at(item_index), false, rejection))
        return false;
      continue;
    }
    if (!execute_symbolic_pair(original, rewritten, items.at(item_index), false, false,
                               rejection)) {
      return false;
    }
  }
  // Model the emitted order: the moved recall precedes V/O, which itself
  // overwrites X2. Simulating a caller-side recall after V/O is not equivalent.
  if (rewritten_return_prefix != nullptr &&
      !execute_symbolic_op(rewritten, *rewritten_return_prefix, false, rejection)) {
    return false;
  }
  if (rewritten_return_swap &&
      !execute_symbolic_op(rewritten, MachineItem::op(0x14, "swap return operands"),
                           false, rejection)) {
    return false;
  }
  return execute_symbolic_pair(original, rewritten, items.at(return_index), true, false, rejection);
}

// Reuse the whole-program relational transfer when the local walker cannot
// represent an indirect-memory boundary or a selected callback context. The
// body/join proof above remains mandatory; this proves only non-observation
// of its residual stack differences.
bool prove_contextual_continuation(
    const std::vector<MachineItem>& items, const HelperInvariantRecallHoistProof& helper,
    const HelperInvariantRecallCall& call, const SymbolicState& original,
    const SymbolicState& rewritten, const HelperInvariantRecallHoistOptions& options) {
  if (!options.complete_program_control || original.registers != rewritten.registers ||
      options.max_continuation_cells == 0) return false;
  auto flow = build_post_layout_control_flow(items, *options.complete_program_control);
  if (!flow.proved || !prove_post_layout_input_boundaries(items, flow).proved) return false;
  if (options.deferred_target_origins) {
    const auto selected = build_deferred_selector_consistent_execution_graph(
        items, flow, *options.deferred_target_origins).execution;
    if (!selected.proved) return false;
    const auto states = flow.execution_states;
    flow.execution_states.clear();
    for (const auto state : selected.original_states) flow.execution_states.push_back(states[state]);
    flow.execution_successors = selected.successors;
    flow.execution_edges = selected.execution_edges;
  }
  const auto entry = next_cell_item(items, call.continuation_item_index);
  if (!entry) return false;
  StackValueEqualityState equality;
  for (std::size_t slot = 0; slot < 4; ++slot)
    equality.stack_equal[slot] = original.stack[slot] == rewritten.stack[slot];
  equality.x1_equal = original.x1 == rewritten.x1;
  equality.x2_equal = original.x2 == rewritten.x2;
  auto proof_items = items;
  // A later command changed by the same transaction cannot serve as a
  // convergence witness. This includes every invocation of the changed ABI,
  // not just the recalls scheduled for deletion.
  for (const auto& other : helper.calls) {
    proof_items[other.recall_item_index].raw = true;
    proof_items[other.call_item_index].raw = true;
    for (const auto permutation : other.join_permutation_items)
      if (helper.erased_permutation_items.contains(permutation)) proof_items[permutation].raw = true;
  }
  if (helper.erased_helper_entry_recall_item)
    proof_items[*helper.erased_helper_entry_recall_item].raw = true;
  const bool after_join = call.placement != HelperInvariantRecallPlacement::BeforeCall &&
      call.continuation_item_index > 0 &&
      is_commutative_join(items[call.continuation_item_index - 1U].opcode);
  const PostLayoutStackEntryProofOptions proof_options{
      .refine_runtime_selectors = !options.deferred_target_origins.has_value(),
      .numeric_entry_closed = after_join,
      .transport_closed_entry_through_control = true,
      .use_indirect_store_entry_facts = true,
      .maximum_work = options.max_continuation_cells};
  bool reached = false;
  for (std::size_t state = 0; state < flow.execution_states.size(); ++state) {
    if (flow.execution_states[state].item_index != *entry) continue;
    reached = true;
    if (!prove_post_layout_stack_state_equality(proof_items, flow, {state}, equality, proof_options))
      return false;
  }
  return reached;
}

bool prove_call_transfer(const std::vector<MachineItem>& items,
                         const HelperInvariantRecallHoistProof& helper,
                         HelperInvariantRecallCall& call,
                         const HelperInvariantRecallHoistOptions& options, std::string& rejection) {
  SymbolicState original = initial_symbolic_state();
  SymbolicState rewritten = initial_symbolic_state();
  const MachineItem& recall = items.at(call.recall_item_index);
  if (helper.erased_helper_entry_recall_item.has_value()) {
    const int entry_opcode = items.at(*helper.erased_helper_entry_recall_item).opcode;
    const std::size_t register_index =
        static_cast<std::size_t>(entry_opcode - kFirstDirectRecallOpcode);
    original.stack.at(0) = original.registers.at(register_index);
    rewritten.stack.at(0) = rewritten.registers.at(register_index);
  }

  const auto replay = [&](const std::vector<std::size_t>& item_indices) {
    for (const std::size_t item_index : item_indices) {
      if (!execute_symbolic_pair(original, rewritten, items.at(item_index), false, false,
                                 rejection)) {
        return false;
      }
    }
    return true;
  };
  const bool recall_before_call =
      call.placement != HelperInvariantRecallPlacement::AfterReturnBeforeCommutative;
  if (recall_before_call &&
      !execute_symbolic_op(original, recall, false, rejection)) {
    return false;
  }
  if (!replay(call.argument_preparation_items))
    return false;

  if (helper.insertion == HelperInvariantRecallInsertion::BeforeReturn) {
    if (call.placement == HelperInvariantRecallPlacement::BeforeCall) {
      rejection = "tail recall insertion requires a commutative call continuation";
      return false;
    }
    if (!simulate_helper_body_pair(items, helper.helper_body_begin_item_index,
                                   helper.helper_return_item_index, original, rewritten,
                                   helper.erased_helper_entry_recall_item, rejection, &recall,
                                   helper.swap_return_operands)) {
      return false;
    }
  } else {
    if (!execute_symbolic_op(rewritten, recall, false, rejection) ||
        (helper.preserve_entry_x &&
         !execute_symbolic_op(rewritten, MachineItem::op(0x14, "swap entry operands"),
                              false, rejection)) ||
        !simulate_helper_body_pair(items, helper.helper_body_begin_item_index,
                                   helper.helper_return_item_index, original, rewritten,
                                   helper.erased_helper_entry_recall_item, rejection)) {
      return false;
    }
  }
  if (!recall_before_call &&
      !execute_symbolic_op(original, recall, false, rejection)) {
    return false;
  }
  if (call.insert_swap_before_join &&
      !execute_symbolic_op(rewritten, MachineItem::op(0x14, "caller operand repair"),
                           false, rejection)) {
    return false;
  }
  for (const std::size_t permutation : call.join_permutation_items) {
    if (helper.erased_permutation_items.contains(permutation)) {
      if (!execute_symbolic_op(original, items.at(permutation), false, rejection))
        return false;
    } else if (!execute_symbolic_pair(original, rewritten, items.at(permutation),
                                      false, false, rejection)) {
      return false;
    }
  }
  if (call.placement != HelperInvariantRecallPlacement::BeforeCall) {
    const MachineItem& join = items.at(call.continuation_item_index - 1U);
    if (!execute_symbolic_pair(original, rewritten, join, false, true, rejection)) {
      rejection = "recall insertion did not preserve the commutative continuation: " + rejection;
      return false;
    }
  }

  const bool erased_caller_permutation = std::any_of(
      call.join_permutation_items.begin(), call.join_permutation_items.end(),
      [&](std::size_t item) { return helper.erased_permutation_items.contains(item); });
  if (helper.swap_return_operands || helper.preserve_entry_x || call.insert_swap_before_join ||
      erased_caller_permutation) {
    // Equal numeric X at V/O is not enough to equate the hidden decimal-entry
    // context. In particular, caller recall/swap/join/VP and tail recall/swap/
    // V/O/join/VP can restore different mantissa shapes. Keep that component
    // unproved until the ordinary continuation transfer independently
    // synchronizes it; never infer equality from the reordered return itself.
    rewritten.x2 = "unproved.operand-ABI.X2-context";
  }
  const ContinuationProof continuation =
      prove_continuation(items, call.continuation_item_index, original, rewritten, options);
  call.proved_continuation_cells = continuation.cells;
  if (!continuation.proved) {
    if (prove_contextual_continuation(items, helper, call, original, rewritten, options)) {
      call.proved_continuation_cells = options.max_continuation_cells;
      return true;
    }
    rejection = continuation.reason;
    return false;
  }
  return true;
}

void validate_pre_artifact_flow(const std::vector<MachineItem>& items, const ArtifactIndex& index,
                                const std::set<std::size_t>& removed_recall_items,
                                const HelperInvariantRecallHoistOptions& options,
                                HelperInvariantRecallHoistProof& proof) {
  const auto bypasses_recall = [&](int target) {
    return std::any_of(proof.calls.begin(), proof.calls.end(),
                       [&](const HelperInvariantRecallCall& call) {
                         return call.placement !=
                                    HelperInvariantRecallPlacement::AfterReturnBeforeCommutative &&
                                target > index.item_addresses.at(call.recall_item_index) &&
                                target <= index.item_addresses.at(call.operand_item_index);
                       });
  };
  const auto nop_safe_call_entry = [&](std::size_t item_index) {
    return std::any_of(proof.calls.begin(), proof.calls.end(),
                       [&](const HelperInvariantRecallCall& call) {
                         return call.recall_item_index == item_index &&
                                (call.placement ==
                                     HelperInvariantRecallPlacement::BeforeCall ||
                                 call.placement ==
                                     HelperInvariantRecallPlacement::
                                         BeforeCallBeforeCommutative);
                       });
  };
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind == MachineItemKind::Op && is_indirect_flow_opcode(item.opcode)) {
      const auto targets = options.proved_indirect_flow_targets.find(item_index);
      if (targets == options.proved_indirect_flow_targets.end()) {
        add_reason(proof, "unknown indirect flow prevents a complete helper-entry proof");
      } else {
        const int helper_start = index.item_addresses.at(proof.helper_label_item_index);
        const int helper_return = index.item_addresses.at(proof.helper_return_item_index);
        for (const int target : targets->second) {
          const bool proved_root_call =
              target == helper_start && is_indirect_call_opcode(item.opcode) &&
              std::any_of(proof.calls.begin(), proof.calls.end(),
                          [&](const HelperInvariantRecallCall& call) {
                            return call.indirect && call.call_item_index == item_index;
                          });
          const auto target_item = index.cell_items.find(target);
          if (target_item == index.cell_items.end()) {
            add_reason(proof, "proved indirect target is outside the input artifact");
          } else if (items.at(target_item->second).kind != MachineItemKind::Op) {
            add_reason(proof, "proved indirect target is not a stable opcode cell");
          } else if (target >= helper_start && target <= helper_return &&
                     !proved_root_call) {
            add_reason(proof, "proved indirect target can enter the helper body");
          } else if (bypasses_recall(target)) {
            add_reason(proof, "proved indirect target bypasses a moved recall inside call preparation");
          } else if (removed_recall_items.contains(target_item->second) &&
                     !proved_root_call &&
                     !nop_safe_call_entry(target_item->second)) {
            add_reason(proof, "proved indirect target names a removed call-site recall");
          }
        }
      }
    }
    if (item.kind != MachineItemKind::Address)
      continue;
    if (!item.formal_opcode.has_value()) {
      if (const auto* label = std::get_if<std::string>(&item.target)) {
        const auto target = index.label_addresses.find(*label);
        if (target != index.label_addresses.end()) {
          if (bypasses_recall(target->second))
            add_reason(proof, "direct target bypasses a moved recall inside call preparation");
          const auto target_item = index.cell_items.find(target->second);
          if (target_item != index.cell_items.end() &&
              proof.erased_permutation_items.contains(target_item->second)) {
            add_reason(proof, "direct target enters an erased caller permutation");
          }
        }
      }
    }
    if (item.formal_opcode.has_value() || std::holds_alternative<int>(item.target)) {
      const auto fixed = options.fixed_direct_address_targets.find(item_index);
      if (fixed == options.fixed_direct_address_targets.end() ||
          !index.cell_items.contains(fixed->second)) {
        add_reason(proof, "fixed/formal direct address lacks an authoritative target proof");
      } else if (bypasses_recall(fixed->second)) {
        add_reason(proof, "fixed/formal target bypasses a moved recall inside call preparation");
      } else if (removed_recall_items.contains(index.cell_items.at(fixed->second)) &&
                 !nop_safe_call_entry(index.cell_items.at(fixed->second))) {
        std::string detail = "fixed/formal direct address at " +
                             std::to_string(index.item_addresses.at(item_index)) + " targets " +
                             std::to_string(fixed->second) + " (item " +
                             std::to_string(index.cell_items.at(fixed->second)) +
                             "), a removed call-site recall; recalls=";
        bool first = true;
        for (const std::size_t recall_item : removed_recall_items) {
          if (!first)
            detail += ",";
          first = false;
          detail += std::to_string(index.item_addresses.at(recall_item)) + "/" +
                    std::to_string(recall_item);
        }
        add_reason(proof, std::move(detail));
      }
    }
  }

  for (const auto& [item_index, targets] : options.proved_indirect_flow_targets) {
    (void)targets;
    if (item_index >= items.size() || items.at(item_index).kind != MachineItemKind::Op ||
        !is_indirect_flow_opcode(items.at(item_index).opcode)) {
      add_reason(proof, "indirect-flow proof map contains a stale item index");
    }
  }
  for (const auto& [item_index, target] : options.fixed_direct_address_targets) {
    (void)target;
    if (item_index >= items.size() || items.at(item_index).kind != MachineItemKind::Address ||
        (!items.at(item_index).formal_opcode.has_value() &&
         !std::holds_alternative<int>(items.at(item_index).target))) {
      add_reason(proof, "fixed direct-address proof map contains a stale item index");
    }
  }
}

bool reindex_indirect_flow_proof(const std::vector<MachineItem>& original,
                                 const ArtifactIndex& original_index,
                                 const std::vector<MachineItem>& candidate,
                                 const ArtifactIndex& candidate_index,
                                 const std::vector<std::optional<std::size_t>>& old_to_new_item,
                                 const HelperInvariantRecallHoistOptions& options,
                                 HelperInvariantRecallHoistProof& proof) {
  proof.final_indirect_flow_targets.clear();
  const auto original_root = original_index.label_addresses.find(proof.helper_label);
  const auto candidate_root = candidate_index.label_addresses.find(proof.helper_label);
  if (original_root == original_index.label_addresses.end() ||
      candidate_root == candidate_index.label_addresses.end()) {
    add_reason(proof, "helper root disappeared while reindexing indirect flow");
    return false;
  }
  for (const auto& [old_flow_item, old_targets] : options.proved_indirect_flow_targets) {
    if (old_flow_item >= original.size() || old_flow_item >= old_to_new_item.size() ||
        !old_to_new_item.at(old_flow_item).has_value()) {
      add_reason(proof, "proved indirect-flow command disappeared during rewrite");
      return false;
    }
    const std::size_t new_flow_item = *old_to_new_item.at(old_flow_item);
    if (new_flow_item >= candidate.size() ||
        candidate.at(new_flow_item).kind != MachineItemKind::Op ||
        !is_indirect_flow_opcode(candidate.at(new_flow_item).opcode)) {
      add_reason(proof, "proved indirect-flow command changed during rewrite");
      return false;
    }

    std::vector<int> new_targets;
    new_targets.reserve(old_targets.size());
    for (const int old_target : old_targets) {
      if (old_target == original_root->second &&
          is_indirect_call_opcode(original.at(old_flow_item).opcode)) {
        new_targets.push_back(candidate_root->second);
        continue;
      }
      const auto old_target_item = original_index.cell_items.find(old_target);
      if (old_target_item == original_index.cell_items.end() ||
          old_target_item->second >= old_to_new_item.size() ||
          !old_to_new_item.at(old_target_item->second).has_value()) {
        add_reason(proof, "proved indirect target disappeared during rewrite");
        return false;
      }
      const std::size_t new_target_item = *old_to_new_item.at(old_target_item->second);
      if (new_target_item >= candidate_index.item_addresses.size()) {
        add_reason(proof, "proved indirect target could not be reindexed");
        return false;
      }
      new_targets.push_back(candidate_index.item_addresses.at(new_target_item));
    }
    const auto fixed = options.fixed_indirect_flow_targets.find(old_flow_item);
    if (fixed != options.fixed_indirect_flow_targets.end() &&
        new_targets != fixed->second) {
      add_reason(proof, "fixed indirect target changed address during rewrite");
      return false;
    }
    proof.final_indirect_flow_targets.emplace(new_flow_item, std::move(new_targets));
  }
  return true;
}

bool retarget_or_verify_direct_targets(
    const std::vector<MachineItem>& original, const ArtifactIndex& original_index,
    std::vector<MachineItem>& candidate, const ArtifactIndex& candidate_index,
    const std::vector<std::optional<std::size_t>>& old_to_new_item,
    const HelperInvariantRecallHoistOptions& options,
    const HelperInvariantRecallHoistProof& proof) {
  const int original_root = original_index.item_addresses.at(proof.helper_label_item_index);
  const auto candidate_root = candidate_index.label_addresses.find(proof.helper_label);
  if (candidate_root == candidate_index.label_addresses.end())
    return false;
  for (const auto& [old_operand_item, target] : options.fixed_direct_address_targets) {
    if (old_operand_item >= original.size() || old_operand_item >= old_to_new_item.size() ||
        !old_to_new_item.at(old_operand_item).has_value()) {
      return false;
    }
    const std::size_t new_operand_item = *old_to_new_item.at(old_operand_item);
    if (new_operand_item >= candidate.size() ||
        candidate.at(new_operand_item).kind != MachineItemKind::Address) {
      return false;
    }
    int new_target_address = -1;
    if (target == original_root) {
      new_target_address = candidate_root->second;
    } else {
      const auto old_target_item = original_index.cell_items.find(target);
      if (old_target_item == original_index.cell_items.end())
        return false;
      std::optional<std::size_t> new_target_item;
      if (old_target_item->second < old_to_new_item.size())
        new_target_item = old_to_new_item.at(old_target_item->second);
      if (!new_target_item.has_value()) {
        const auto call = std::find_if(
            proof.calls.begin(), proof.calls.end(), [&](const HelperInvariantRecallCall& entry) {
              return entry.recall_item_index == old_target_item->second &&
                     (entry.placement == HelperInvariantRecallPlacement::BeforeCall ||
                      entry.placement ==
                          HelperInvariantRecallPlacement::BeforeCallBeforeCommutative);
            });
        if (call == proof.calls.end())
          return false;
        const std::size_t replacement_entry = call->argument_preparation_items.empty()
                                                  ? call->call_item_index
                                                  : call->argument_preparation_items.front();
        if (replacement_entry >= old_to_new_item.size())
          return false;
        new_target_item = old_to_new_item.at(replacement_entry);
      }
      if (!new_target_item.has_value() ||
          *new_target_item >= candidate_index.item_addresses.size()) {
        return false;
      }
      new_target_address = candidate_index.item_addresses.at(*new_target_item);
    }
    if (options.retargetable_direct_address_items.contains(old_operand_item)) {
      candidate.at(new_operand_item).target = new_target_address;
      candidate.at(new_operand_item).formal_opcode.reset();
    } else if (new_target_address != target ||
               candidate.at(new_operand_item).target != original.at(old_operand_item).target ||
               candidate.at(new_operand_item).formal_opcode !=
                   original.at(old_operand_item).formal_opcode) {
      return false;
    }
  }
  return true;
}

bool verify_final_artifact(const std::vector<MachineItem>& original,
                           const std::vector<MachineItem>& candidate,
                           HelperInvariantRecallHoistProof& proof) {
  const ArtifactIndex index = index_artifact(candidate);
  const int expected_cells =
      proof.input_cells - static_cast<int>(proof.erased_recall_items.size()) -
      static_cast<int>(proof.erased_permutation_items.size()) +
      inserted_recall_cells(proof) + inserted_callsite_swap_cells(proof) -
      (proof.erased_helper_entry_recall_item.has_value() ? 1 : 0);
  proof.output_cells = index.cells;
  if (index.cells != expected_cells) {
    add_reason(proof, "final artifact has an unexpected cell count");
    return false;
  }
  const auto root = index.label_items.find(proof.helper_label);
  if (root == index.label_items.end()) {
    add_reason(proof, "final artifact lost the helper root");
    return false;
  }
  std::optional<std::size_t> final_helper_return;
  for (std::size_t item_index = root->second + 1U; item_index < candidate.size(); ++item_index) {
    if (candidate.at(item_index).kind == MachineItemKind::Op &&
        candidate.at(item_index).opcode == kReturnOpcode) {
      final_helper_return = item_index;
      break;
    }
  }
  if (!final_helper_return.has_value()) {
    add_reason(proof, "final artifact lost the helper return");
    return false;
  }
  const auto first_command = index.cell_items.find(index.label_addresses.at(proof.helper_label));
  if (first_command == index.cell_items.end()) {
    add_reason(proof, "final artifact lost the helper entry command");
    return false;
  }
  const std::size_t expected_recall_item =
      proof.insertion == HelperInvariantRecallInsertion::BeforeReturn
          ? *final_helper_return - (proof.swap_return_operands ? 2U : 1U)
          : first_command->second;
  if (expected_recall_item >= candidate.size() ||
      candidate.at(expected_recall_item).kind != MachineItemKind::Op ||
      candidate.at(expected_recall_item).opcode != proof.recall_opcode) {
    add_reason(proof,
               proof.insertion == HelperInvariantRecallInsertion::BeforeReturn
                   ? "final artifact does not end the helper with the hoisted recall"
                   : "final artifact does not start the helper with the hoisted recall");
    return false;
  }
  const std::size_t expected_swap_item = expected_recall_item + 1U;
  if ((proof.swap_return_operands || proof.preserve_entry_x) &&
      (expected_swap_item >= candidate.size() ||
       candidate.at(expected_swap_item).kind != MachineItemKind::Op ||
       candidate.at(expected_swap_item).opcode != 0x14)) {
    add_reason(proof, "final helper lost the proved operand-ABI swap");
    return false;
  }
  const int original_swaps = static_cast<int>(std::count_if(
      original.begin(), original.end(), [](const MachineItem& item) {
        return item.kind == MachineItemKind::Op && item.opcode == 0x14;
      }));
  const int candidate_swaps = static_cast<int>(std::count_if(
      candidate.begin(), candidate.end(), [](const MachineItem& item) {
        return item.kind == MachineItemKind::Op && item.opcode == 0x14;
      }));
  if (candidate_swaps != original_swaps -
                              static_cast<int>(proof.erased_permutation_items.size()) +
                              (proof.swap_return_operands ? 1 : 0) +
                              (proof.preserve_entry_x ? 1 : 0) +
                              inserted_callsite_swap_cells(proof)) {
    add_reason(proof, "final artifact changed an unproved stack permutation");
    return false;
  }
  for (const HelperInvariantRecallCall& call : proof.calls) {
    if (!call.insert_swap_before_join)
      continue;
    const std::size_t old_join = call.continuation_item_index - 1U;
    if (old_join >= proof.old_to_new_item_indices.size() ||
        !proof.old_to_new_item_indices.at(old_join).has_value()) {
      add_reason(proof, "final artifact lost a repaired call continuation");
      return false;
    }
    const std::size_t join = *proof.old_to_new_item_indices.at(old_join);
    if (join == 0 || join >= candidate.size() ||
        candidate.at(join - 1U).kind != MachineItemKind::Op ||
        candidate.at(join - 1U).opcode != 0x14 ||
        candidate.at(join).kind != MachineItemKind::Op ||
        candidate.at(join).opcode != call.commutative_opcode) {
      add_reason(proof, "final artifact lost a proved caller-side operand repair");
      return false;
    }
  }
  const int final_helper_start_address = index.item_addresses.at(root->second);
  const int final_helper_return_address = index.item_addresses.at(*final_helper_return);

  int original_recall_count = 0;
  int candidate_recall_count = 0;
  for (const MachineItem& item : original)
    if (item.kind == MachineItemKind::Op && item.opcode == proof.recall_opcode)
      ++original_recall_count;
  for (const MachineItem& item : candidate)
    if (item.kind == MachineItemKind::Op && item.opcode == proof.recall_opcode)
      ++candidate_recall_count;
  if (candidate_recall_count != original_recall_count - static_cast<int>(proof.calls.size()) + 1) {
    add_reason(proof, "final artifact did not remove exactly one recall per call site");
    return false;
  }
  if (proof.erased_helper_entry_recall_item.has_value()) {
    const int entry_opcode = original.at(*proof.erased_helper_entry_recall_item).opcode;
    const int original_entry_count = static_cast<int>(std::count_if(
        original.begin(), original.end(), [&](const MachineItem& item) {
          return item.kind == MachineItemKind::Op && item.opcode == entry_opcode;
        }));
    const int candidate_entry_count = static_cast<int>(std::count_if(
        candidate.begin(), candidate.end(), [&](const MachineItem& item) {
          return item.kind == MachineItemKind::Op && item.opcode == entry_opcode;
        }));
    if (candidate_entry_count != original_entry_count - 1) {
      add_reason(proof, "final artifact did not erase exactly one helper entry recall");
      return false;
    }
  }

  const int nop_padding_count = static_cast<int>(std::count_if(
      candidate.begin(), candidate.end(), [](const MachineItem& item) {
        return std::find(item.roles.begin(), item.roles.end(),
                         "helper-invariant-recall-hoist:fixed-target-padding") != item.roles.end();
      }));
  if (nop_padding_count != static_cast<int>(proof.nop_recall_items.size())) {
    add_reason(proof, "final artifact lost fixed-target NOP padding");
    return false;
  }

  int root_calls = 0;
  for (std::size_t item_index = 0; item_index < candidate.size(); ++item_index) {
    const MachineItem& item = candidate.at(item_index);
    if (item.kind == MachineItemKind::Op && is_indirect_flow_opcode(item.opcode)) {
      const auto targets = proof.final_indirect_flow_targets.find(item_index);
      if (targets == proof.final_indirect_flow_targets.end()) {
        add_reason(proof, "final artifact contains unknown indirect flow");
        return false;
      }
      for (const int target : targets->second) {
        const auto target_item = index.cell_items.find(target);
        if (target_item == index.cell_items.end()) {
          add_reason(proof, "final proved indirect target is outside the artifact");
          return false;
        }
        if (candidate.at(target_item->second).kind != MachineItemKind::Op) {
          add_reason(proof, "final proved indirect target is not an opcode cell");
          return false;
        }
        const bool proved_root_call = target == final_helper_start_address &&
                                      is_indirect_call_opcode(item.opcode);
        if (target >= final_helper_start_address &&
            target <= final_helper_return_address && !proved_root_call) {
          add_reason(proof, "final proved indirect target can enter the helper body");
          return false;
        }
        if (proved_root_call)
          ++root_calls;
      }
    }
    if (item.kind != MachineItemKind::Address)
      continue;
    // Numeric/formal operands were decoded authoritatively and either retargeted
    // or identity/address-checked before this whole-artifact verifier runs.
    if (item.formal_opcode.has_value() || std::holds_alternative<int>(item.target))
      continue;
    const std::string& label = std::get<std::string>(item.target);
    if (!index.label_items.contains(label)) {
      add_reason(proof, "final artifact contains a missing label target");
      return false;
    }
    if (index.label_addresses.at(label) != final_helper_start_address)
      continue;
    if (item_index == 0 || candidate.at(item_index - 1U).kind != MachineItemKind::Op ||
        candidate.at(item_index - 1U).opcode != kDirectCallOpcode) {
      add_reason(proof, "final helper root has a non-PP reference");
      return false;
    }
    ++root_calls;
  }
  if (root_calls != static_cast<int>(proof.calls.size())) {
    add_reason(proof, "final helper call set differs from the proved set");
    return false;
  }
  for (const auto& [item_index, targets] : proof.final_indirect_flow_targets) {
    (void)targets;
    if (item_index >= candidate.size() || candidate.at(item_index).kind != MachineItemKind::Op ||
        !is_indirect_flow_opcode(candidate.at(item_index).opcode)) {
      add_reason(proof, "final indirect-flow proof map contains a stale item index");
      return false;
    }
  }
  return true;
}

void plan_fixed_target_recall_erasure(const ArtifactIndex& index,
                                      const HelperInvariantRecallHoistOptions& options,
                                      HelperInvariantRecallHoistProof& proof) {
  std::vector<std::pair<int, std::size_t>> recalls;
  recalls.reserve(proof.calls.size());
  for (const HelperInvariantRecallCall& call : proof.calls) {
    recalls.emplace_back(index.item_addresses.at(call.recall_item_index),
                         call.recall_item_index);
  }
  std::sort(recalls.begin(), recalls.end());

  const auto force_nop_target = [&](int target) {
    const auto target_item = index.cell_items.find(target);
    if (target_item == index.cell_items.end())
      return;
    const auto call = std::find_if(
        proof.calls.begin(), proof.calls.end(), [&](const HelperInvariantRecallCall& candidate) {
          return candidate.recall_item_index == target_item->second &&
                 (candidate.placement == HelperInvariantRecallPlacement::BeforeCall ||
                  candidate.placement ==
                      HelperInvariantRecallPlacement::BeforeCallBeforeCommutative);
        });
    if (call != proof.calls.end())
      proof.nop_recall_items.insert(call->recall_item_index);
  };
  for (const auto& [flow_item, targets] : options.proved_indirect_flow_targets) {
    (void)flow_item;
    for (const int target : targets)
      force_nop_target(target);
  }
  for (const auto& [operand_item, target] : options.fixed_direct_address_targets) {
    if (!options.retargetable_direct_address_items.contains(operand_item))
      force_nop_target(target);
  }

  std::vector<int> fixed_targets;
  for (const auto& [flow_item, targets] : options.fixed_indirect_flow_targets) {
    const auto proved = options.proved_indirect_flow_targets.find(flow_item);
    if (proved == options.proved_indirect_flow_targets.end()) {
      add_reason(proof, "fixed indirect target lacks a complete flow proof");
      return;
    }
    for (const int target : targets) {
      if (std::find(proved->second.begin(), proved->second.end(), target) ==
          proved->second.end()) {
        add_reason(proof, "fixed indirect target is absent from the complete flow proof");
        return;
      }
      if (!index.cell_items.contains(target)) {
        add_reason(proof, "fixed indirect target is outside the input artifact");
        return;
      }
      fixed_targets.push_back(target);
    }
  }
  for (const auto& [operand_item, target] : options.fixed_direct_address_targets) {
    if (!options.retargetable_direct_address_items.contains(operand_item))
      fixed_targets.push_back(target);
  }
  std::sort(fixed_targets.begin(), fixed_targets.end());
  fixed_targets.erase(std::unique(fixed_targets.begin(), fixed_targets.end()),
                      fixed_targets.end());

  if (fixed_targets.empty()) {
    for (const auto& [address, item] : recalls) {
      (void)address;
      if (!proof.nop_recall_items.contains(item))
        proof.erased_recall_items.insert(item);
    }
    return;
  }

  const int helper_start = index.item_addresses.at(proof.helper_label_item_index);
  int previous_target = -1;
  for (const int target : fixed_targets) {
    int required_deletions = target > helper_start
                                  ? inserted_recall_cells(proof)
                                  : 0;
    for (const HelperInvariantRecallCall& call : proof.calls) {
      if (call.insert_swap_before_join &&
          index.item_addresses.at(call.continuation_item_index - 1U) <= target) {
        ++required_deletions;
      }
    }
    for (const std::size_t permutation : proof.erased_permutation_items) {
      if (index.item_addresses.at(permutation) < target)
        --required_deletions;
    }
    if (proof.erased_helper_entry_recall_item.has_value() &&
        index.item_addresses.at(*proof.erased_helper_entry_recall_item) < target) {
      --required_deletions;
    }
    int selected_before = 0;
    for (const auto& [address, item] : recalls) {
      if (address < target && proof.erased_recall_items.contains(item))
        ++selected_before;
    }
    if (selected_before > required_deletions) {
      add_reason(proof, "fixed indirect targets require incompatible recall padding");
      return;
    }
    int needed = required_deletions - selected_before;
    for (auto recall = recalls.rbegin(); recall != recalls.rend() && needed > 0; ++recall) {
      if (recall->first < previous_target || recall->first >= target ||
          proof.erased_recall_items.contains(recall->second) ||
          proof.nop_recall_items.contains(recall->second)) {
        continue;
      }
      proof.erased_recall_items.insert(recall->second);
      --needed;
    }
    if (needed != 0) {
      add_reason(proof, "fixed indirect target cannot retain its address after recall hoisting");
      return;
    }
    previous_target = target;
  }

  for (const auto& [address, item] : recalls) {
    if (address >= previous_target && !proof.nop_recall_items.contains(item))
      proof.erased_recall_items.insert(item);
  }
  for (const auto& [address, item] : recalls) {
    (void)address;
    if (!proof.erased_recall_items.contains(item))
      proof.nop_recall_items.insert(item);
  }
}

} // namespace

HelperInvariantRecallHoistProof
verify_helper_invariant_recall_hoist(const std::vector<MachineItem>& items,
                                     const std::string& helper_label,
                                     const HelperInvariantRecallHoistOptions& options) {
  HelperInvariantRecallHoistProof proof;
  proof.helper_label = helper_label;
  const ArtifactIndex index = index_artifact(items);
  proof.input_cells = index.cells;

  if (options.max_helper_body_cells == 0 || options.max_continuation_cells == 0)
    add_reason(proof, "symbolic proof bounds must both be positive");
  if (!index.duplicate_labels.empty())
    add_reason(proof, "helper artifact contains an ambiguous duplicated label");
  const auto root = index.label_items.find(helper_label);
  if (root == index.label_items.end()) {
    add_reason(proof, "helper root label is absent");
    return proof;
  }
  proof.helper_label_item_index = root->second;
  proof.helper_body_begin_item_index = root->second + 1U;
  while (proof.helper_body_begin_item_index < items.size() &&
         items[proof.helper_body_begin_item_index].kind == MachineItemKind::Label)
    ++proof.helper_body_begin_item_index;

  bool found_return = false;
  for (std::size_t item_index = proof.helper_body_begin_item_index; item_index < items.size();
       ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind == MachineItemKind::Label) {
      continue;
    }
    if (item.kind != MachineItemKind::Op) {
      add_reason(proof, "helper contains an address cell before its return");
      break;
    }
    if (item.raw || item.manual_interaction.has_value())
      add_reason(proof, "helper contains a raw or manual command");
    if (item.opcode == kReturnOpcode) {
      proof.helper_return_item_index = item_index;
      found_return = true;
      break;
    }
    ++proof.helper_body_cells;
    if (proof.helper_body_cells > options.max_helper_body_cells)
      add_reason(proof, "helper body exceeds the configured symbolic bound");
    if (item.raw || is_flow_opcode(item.opcode) || is_any_indirect_opcode(item.opcode) ||
        is_direct_register_alias(item.opcode))
      add_reason(proof, "helper is not a supported straight-line direct-register body");
    const OpcodeInfo& info = opcode_by_code(item.opcode);
    if (info.takes_address || info.stack_effect == StackEffect::Barrier ||
        info.stack_effect == StackEffect::Unknown || info.x2_effect == X2Effect::Restores ||
        info.x2_effect == X2Effect::Unknown) {
      add_reason(proof, "helper contains an unsupported stack/X2 command");
    }
  }
  if (!found_return)
    add_reason(proof, "helper has no explicit straight-line return");
  if (proof.helper_body_cells == 0)
    add_reason(proof, "helper body is empty");

  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind != MachineItemKind::Address || !std::holds_alternative<std::string>(item.target))
      continue;
    const std::string& label = std::get<std::string>(item.target);
    const auto target = index.label_addresses.find(label);
    if (target == index.label_addresses.end()) {
      add_reason(proof, "address operand references a missing label");
      continue;
    }
    const bool targets_helper_range =
        found_return && target->second >= index.item_addresses.at(root->second) &&
        target->second <= index.item_addresses.at(proof.helper_return_item_index);
    if (!targets_helper_range)
      continue;
    if (target->second != index.item_addresses.at(root->second)) {
      add_reason(proof, "helper has a second referenced entry");
      continue;
    }
    if (item_index == 0 || items.at(item_index - 1U).kind != MachineItemKind::Op ||
        items.at(item_index - 1U).opcode != kDirectCallOpcode) {
      add_reason(proof, "helper root has a non-PP reference");
      continue;
    }
    proof.calls.push_back(HelperInvariantRecallCall{
        .call_item_index = item_index - 1U,
        .operand_item_index = item_index,
    });
  }
  if (found_return) {
    const int helper_start = index.item_addresses.at(root->second);
    for (const auto& [call_item_index, targets] :
         options.proved_indirect_flow_targets) {
      if (call_item_index >= items.size() || targets.size() != 1U ||
          targets.front() != helper_start ||
          items.at(call_item_index).kind != MachineItemKind::Op ||
          !is_indirect_call_opcode(items.at(call_item_index).opcode)) {
        continue;
      }
      proof.calls.push_back(HelperInvariantRecallCall{
          .call_item_index = call_item_index,
          .operand_item_index = call_item_index,
          .indirect = true,
      });
    }
  }
  if (!has_fallthrough_barrier_before(items, root->second) &&
      !helper_entry_after_dead_padding(items,root->second,proof.helper_body_begin_item_index,options,proof.calls))
    add_reason(proof, "official control can fall through into the helper root");
  if (proof.calls.empty() || (!options.allow_size_neutral && proof.calls.size() < 2U))
    add_reason(proof, "helper needs a complete proved call family (at least two in greedy mode)");

  if (!proof.reasons.empty())
    return proof;

  const std::vector<HelperInvariantRecallCall> unplanned_calls = proof.calls;
  std::set<int> candidate_recall_opcodes;
  for (const HelperInvariantRecallCall& call : unplanned_calls) {
    for (const std::size_t recall : preceding_argument_recalls(items, call.call_item_index))
      candidate_recall_opcodes.insert(items.at(recall).opcode);
    const std::size_t after_return = call.operand_item_index + 1U;
    if (after_return < items.size() && is_ordinary_op(items.at(after_return)) &&
        is_direct_recall(items.at(after_return).opcode) &&
        commutative_continuation(items, after_return + 1U).has_value()) {
      candidate_recall_opcodes.insert(items.at(after_return).opcode);
    }
  }

  const auto validate_candidate = [&](HelperInvariantRecallHoistProof candidate) {
    if ((candidate.swap_return_operands &&
         candidate.insertion != HelperInvariantRecallInsertion::BeforeReturn) ||
        (candidate.preserve_entry_x &&
         candidate.insertion != HelperInvariantRecallInsertion::HelperRoot)) {
      add_reason(candidate, "operand permutation does not match the helper insertion point");
    }
    for (const HelperInvariantRecallCall& call : candidate.calls) {
      if (!is_ordinary_op(items.at(call.call_item_index)) ||
          items.at(call.operand_item_index).raw ||
          items.at(call.operand_item_index).manual_interaction.has_value()) {
        add_reason(candidate, "call preparation contains a raw or manual command");
      }
    }
    if (options.simultaneous_entry_recall_opcode.has_value()) {
      const int entry_opcode = *options.simultaneous_entry_recall_opcode;
      if (candidate.insertion != HelperInvariantRecallInsertion::BeforeReturn) {
        add_reason(candidate, "entry-recall erasure requires the helper-tail plan");
      } else if (!is_direct_recall(entry_opcode) ||
                 candidate.helper_body_begin_item_index >= items.size() ||
                 items.at(candidate.helper_body_begin_item_index).kind != MachineItemKind::Op ||
                 items.at(candidate.helper_body_begin_item_index).opcode != entry_opcode) {
        add_reason(candidate, "proved entry recall is not the first helper opcode");
      } else if (entry_opcode == candidate.recall_opcode) {
        add_reason(candidate, "entry recall and hoisted invariant recall must be distinct");
      } else {
        candidate.erased_helper_entry_recall_item = candidate.helper_body_begin_item_index;
      }
      for (const HelperInvariantRecallCall& call : candidate.calls) {
        if (!call.argument_preparation_items.empty())
          add_reason(candidate, "entry-X proof cannot precede staged argument preparation");
        if (!options.entry_x_proved_call_items.contains(call.call_item_index)) {
          add_reason(candidate, "entry-X proof does not cover every helper call");
          break;
        }
      }
      for (const std::size_t call_item : options.entry_x_proved_call_items) {
        if (std::none_of(candidate.calls.begin(), candidate.calls.end(),
                         [&](const HelperInvariantRecallCall& call) {
                           return call.call_item_index == call_item;
                         })) {
          add_reason(candidate, "entry-X proof contains a stale helper call item");
          break;
        }
      }
    }
  
    if (found_return && candidate.register_index >= 0) {
      for (std::size_t item_index = candidate.helper_body_begin_item_index;
           item_index < candidate.helper_return_item_index; ++item_index) {
        const MachineItem& item = items.at(item_index);
        if (item.kind == MachineItemKind::Op &&
            opcode_accesses_register(item.opcode, candidate.register_index)) {
          add_reason(candidate, "helper reads or writes the register selected for recall hoisting");
        }
      }
    }
  
    std::set<std::size_t> removed_recall_items;
    for (const HelperInvariantRecallCall& call : candidate.calls) {
      if (call.recall_item_index < items.size() &&
          items.at(call.recall_item_index).kind == MachineItemKind::Op &&
          is_direct_recall(items.at(call.recall_item_index).opcode)) {
        removed_recall_items.insert(call.recall_item_index);
      }
    }
    removed_recall_items.insert(candidate.erased_permutation_items.begin(),
                                candidate.erased_permutation_items.end());
    if (candidate.erased_helper_entry_recall_item.has_value())
      removed_recall_items.insert(*candidate.erased_helper_entry_recall_item);
    if (found_return)
      validate_pre_artifact_flow(items, index, removed_recall_items, options, candidate);
  
    if (candidate.reasons.empty()) {
      for (HelperInvariantRecallCall& call : candidate.calls) {
        std::string rejection;
        bool proved = prove_call_transfer(items, candidate, call, options, rejection);
        if (options.allow_callsite_operand_swap &&
            !candidate.swap_return_operands && !candidate.preserve_entry_x &&
            !call.join_permutation_items.empty()) {
          const std::size_t permutation = call.join_permutation_items.front();
          if (items.at(permutation).opcode == 0x14 &&
              items.at(permutation).roles.empty() &&
              !candidate.erased_permutation_items.contains(permutation)) {
            // Choose each caller's proved continuation independently at either
            // helper insertion point. A memory-backed root can already leave
            // result/common in the order formerly prepared by this swap.
            // Commutativity alone never proves retained Y or X2 dead.
            candidate.erased_permutation_items.insert(permutation);
            HelperInvariantRecallCall without_swap = call;
            without_swap.proved_continuation_cells = 0;
            std::string erasure_rejection;
            if (prove_call_transfer(items, candidate, without_swap, options,
                                    erasure_rejection)) {
              call = std::move(without_swap);
              proved = true;
              rejection.clear();
            } else {
              candidate.erased_permutation_items.erase(permutation);
            }
          }
        }
        if (!proved && options.allow_callsite_operand_swap &&
            candidate.insertion == HelperInvariantRecallInsertion::BeforeReturn &&
            !candidate.swap_return_operands && !candidate.preserve_entry_x &&
            call.placement == HelperInvariantRecallPlacement::BeforeCallBeforeCommutative &&
            call.join_permutation_items.empty() &&
            items.at(call.continuation_item_index - 1U).roles.empty()) {
          // Only this caller is changed. Replay the complete original/final
          // transfer, including hidden entry context, rather than assuming
          // commutativity also preserves the operand retained in Y.
          call.insert_swap_before_join = true;
          call.proved_continuation_cells = 0;
          rejection.clear();
          proved = prove_call_transfer(items, candidate, call, options, rejection);
        }
        if (!proved) {
          add_reason(candidate, "call-site " +
                                std::to_string(index.item_addresses.at(call.call_item_index)) +
                                " symbolic proof failed: " + rejection);
        }
      }
    }
  
    if (candidate.reasons.empty() &&
        std::any_of(candidate.erased_permutation_items.begin(),
                    candidate.erased_permutation_items.end(),
                    [&](std::size_t item) { return !removed_recall_items.contains(item); })) {
      removed_recall_items.insert(candidate.erased_permutation_items.begin(),
                                  candidate.erased_permutation_items.end());
      validate_pre_artifact_flow(items, index, removed_recall_items, options, candidate);
    }
    if (candidate.reasons.empty())
      plan_fixed_target_recall_erasure(index, options, candidate);
    candidate.output_cells =
        candidate.input_cells - static_cast<int>(candidate.erased_recall_items.size()) -
        static_cast<int>(candidate.erased_permutation_items.size()) +
        inserted_recall_cells(candidate) + inserted_callsite_swap_cells(candidate) -
        (candidate.erased_helper_entry_recall_item.has_value() ? 1 : 0);
    if (candidate.output_cells > candidate.input_cells ||
        (candidate.output_cells == candidate.input_cells && !options.allow_size_neutral))
      add_reason(candidate, "recall hoist is not cell-profitable");
    candidate.proved = candidate.reasons.empty();
    return candidate;
  };

  // Evaluate all complete candidates, rather than allowing an unrelated last
  // argument (a lower-numbered recall) to hide a provable common operand.
  // There are at most 15 registers, two insertion modes and two return orders,
  // not a Cartesian search over the individual callers' permutations.
  std::vector<bool> tail_modes{options.allow_before_call_commutative_tail};
  if (options.allow_before_call_commutative_tail && !options.prefer_before_return_plan)
    tail_modes.push_back(false);
  std::optional<HelperInvariantRecallHoistProof> best;
  std::optional<HelperInvariantRecallHoistProof> rejected;
  for (const bool allow_tail : tail_modes) {
    for (const int candidate_opcode : candidate_recall_opcodes) {
      HelperInvariantRecallHoistProof candidate = proof;
      bool complete = true;
      for (HelperInvariantRecallCall& call : candidate.calls) {
        std::optional<std::size_t> before_call;
        bool ambiguous_before = false;
        for (const std::size_t recall : preceding_argument_recalls(items, call.call_item_index)) {
          if (items.at(recall).opcode != candidate_opcode)
            continue;
          if (before_call.has_value())
            ambiguous_before = true;
          before_call = recall;
        }
        const std::size_t after_return = call.operand_item_index + 1U;
        const auto after_join = commutative_continuation(items, after_return + 1U);
        const bool matching_after =
            after_return < items.size() && is_ordinary_op(items.at(after_return)) &&
            items.at(after_return).opcode == candidate_opcode && after_join.has_value();
        if (ambiguous_before || before_call.has_value() == matching_after) {
          complete = false;
          break;
        }
        if (before_call.has_value()) {
          call.recall_item_index = *before_call;
          for (std::size_t staged = *before_call + 1U; staged < call.call_item_index; ++staged)
            call.argument_preparation_items.push_back(staged);
          const auto join = commutative_continuation(items, after_return);
          if (allow_tail && join.has_value()) {
            call.placement = HelperInvariantRecallPlacement::BeforeCallBeforeCommutative;
            call.join_permutation_items = join->permutations;
            call.commutative_opcode = items.at(join->join_item).opcode;
            call.continuation_item_index = join->join_item + 1U;
          } else {
            call.placement = HelperInvariantRecallPlacement::BeforeCall;
            call.continuation_item_index = after_return;
          }
        } else {
          call.placement = HelperInvariantRecallPlacement::AfterReturnBeforeCommutative;
          call.recall_item_index = after_return;
          call.join_permutation_items = after_join->permutations;
          call.commutative_opcode = items.at(after_join->join_item).opcode;
          call.continuation_item_index = after_join->join_item + 1U;
        }
      }
      if (!complete)
        continue;
      candidate.recall_opcode = candidate_opcode;
      candidate.register_index = candidate_opcode - kFirstDirectRecallOpcode;
      if ((allow_tail || !options.allow_x_preserving_root) &&
          std::all_of(candidate.calls.begin(), candidate.calls.end(), [](const auto& call) {
            return call.placement != HelperInvariantRecallPlacement::BeforeCall;
          })) {
        candidate.insertion = HelperInvariantRecallInsertion::BeforeReturn;
      }
      const bool at_return =
          candidate.insertion == HelperInvariantRecallInsertion::BeforeReturn;
      const bool try_swapped = at_return ? options.allow_swapped_return
                                        : options.allow_x_preserving_root;
      for (const bool permute_operand : {false, true}) {
        if (permute_operand && !try_swapped)
          continue;
        HelperInvariantRecallHoistProof ordered = candidate;
        ordered.swap_return_operands = permute_operand && at_return;
        ordered.preserve_entry_x = permute_operand && !at_return;
        if (permute_operand) {
          for (const HelperInvariantRecallCall& call : ordered.calls) {
            if (call.placement ==
                    HelperInvariantRecallPlacement::AfterReturnBeforeCommutative &&
                !call.join_permutation_items.empty() &&
                items.at(call.join_permutation_items.front()).opcode == 0x14) {
              ordered.erased_permutation_items.insert(call.join_permutation_items.front());
            }
          }
        }
        ordered = validate_candidate(std::move(ordered));
        if (ordered.proved) {
          if (!best.has_value() || ordered.output_cells < best->output_cells)
            best = std::move(ordered);
        } else if (!rejected.has_value()) {
          rejected = std::move(ordered);
        }
      }
    }
  }
  if (best.has_value())
    return std::move(*best);
  if (rejected.has_value())
    return std::move(*rejected);
  add_reason(proof, "no single direct-register recall covers every helper call site");
  return proof;
}

HelperInvariantRecallHoistResult
rewrite_helper_invariant_recall_hoist(const std::vector<MachineItem>& items,
                                      const std::string& helper_label,
                                      const HelperInvariantRecallHoistOptions& options) {
  HelperInvariantRecallHoistResult result;
  result.items = items;
  result.proof = verify_helper_invariant_recall_hoist(items, helper_label, options);
  if (!result.proof.proved)
    return result;

  MachineItem hoisted = items.at(result.proof.calls.front().recall_item_index);
  hoisted.roles.push_back(result.proof.insertion == HelperInvariantRecallInsertion::BeforeReturn
                              ? "helper-invariant-recall-hoist:tail"
                              : "helper-invariant-recall-hoist:root");

  std::vector<MachineItem> candidate;
  candidate.reserve(items.size() - result.proof.erased_recall_items.size() + 2U);
  std::set<std::size_t> repaired_join_items;
  for (const HelperInvariantRecallCall& call : result.proof.calls)
    if (call.insert_swap_before_join)
      repaired_join_items.insert(call.continuation_item_index - 1U);
  std::vector<std::optional<std::size_t>> old_to_new_item(items.size());
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    if (result.proof.erased_recall_items.contains(item_index) ||
        result.proof.erased_permutation_items.contains(item_index) ||
        result.proof.erased_helper_entry_recall_item == item_index)
      continue;
    if (result.proof.insertion == HelperInvariantRecallInsertion::BeforeReturn &&
        item_index == result.proof.helper_return_item_index) {
      candidate.push_back(hoisted);
      if (result.proof.swap_return_operands) {
        MachineItem swap = MachineItem::op(0x14, "X<->Y");
        swap.comment = "helper return ABI keeps result in X; X2 convergence proved separately";
        swap.roles.push_back("helper-invariant-recall-hoist:return-swap");
        candidate.push_back(std::move(swap));
      }
    }
    if (repaired_join_items.contains(item_index)) {
      MachineItem swap = MachineItem::op(0x14, "X<->Y");
      swap.comment = "caller-side retained-operand ABI repair; stack/X1/X2 proved";
      swap.roles.push_back("helper-invariant-recall-hoist:caller-swap");
      candidate.push_back(std::move(swap));
    }
    old_to_new_item.at(item_index) = candidate.size();
    if (result.proof.nop_recall_items.contains(item_index)) {
      MachineItem padding = MachineItem::op(0x54, "К НОП");
      padding.comment = "fixed-target padding for helper recall hoist";
      padding.roles.push_back("helper-invariant-recall-hoist:fixed-target-padding");
      candidate.push_back(std::move(padding));
    } else {
      candidate.push_back(items.at(item_index));
    }
    if (result.proof.insertion == HelperInvariantRecallInsertion::HelperRoot &&
        item_index + 1U == result.proof.helper_body_begin_item_index) {
      candidate.push_back(hoisted);
      if (result.proof.preserve_entry_x) {
        MachineItem swap = MachineItem::op(0x14, "X<->Y");
        swap.comment = "helper entry ABI preserves its original X argument";
        swap.roles.push_back("helper-invariant-recall-hoist:entry-swap");
        candidate.push_back(std::move(swap));
      }
    }
  }

  const ArtifactIndex original_index = index_artifact(items);
  const ArtifactIndex candidate_index = index_artifact(candidate);
  if (!reindex_indirect_flow_proof(items, original_index, candidate, candidate_index,
                                   old_to_new_item, options, result.proof)) {
    result.proof.proved = false;
    result.items = items;
    return result;
  }
  if (!retarget_or_verify_direct_targets(items, original_index, candidate, candidate_index,
                                         old_to_new_item, options, result.proof)) {
    add_reason(result.proof,
               "fixed/formal direct target changed address or command identity after rewrite");
    result.proof.proved = false;
    result.items = items;
    return result;
  }
  result.proof.old_to_new_item_indices = old_to_new_item;
  result.proof.final_artifact_proved = verify_final_artifact(items, candidate, result.proof);
  if (!result.proof.final_artifact_proved) {
    result.proof.proved = false;
    result.items = items;
    return result;
  }

  result.items = std::move(candidate);
  result.applied = 1;
  result.optimizations.push_back(passes::AppliedOptimization{
      .name = "helper-invariant-recall-hoist",
      .detail = "Hoisted one invariant direct-register recall into the " +
                std::string(result.proof.insertion == HelperInvariantRecallInsertion::BeforeReturn
                                ? "tail of straight-line helper "
                                : "root of straight-line helper ") +
                helper_label + " after bounded X/Y/Z/T/X2 proofs at " +
                std::to_string(result.proof.calls.size()) + " complete call sites" +
                (result.proof.swap_return_operands
                     ? "; selected result/common-operand return order with independent X2 convergence"
                     : "") +
                (result.proof.preserve_entry_x
                     ? "; preserved the X argument with a root recall/swap and independent X2 convergence"
                     : "") +
                "; saved " +
                std::to_string(result.proof.input_cells - result.proof.output_cells) + " cells.",
  });
  const std::size_t erased_caller_swaps =
      !result.proof.swap_return_operands && !result.proof.preserve_entry_x
          ? result.proof.erased_permutation_items.size()
          : 0U;
  if (!repaired_join_items.empty() || erased_caller_swaps != 0U) {
    result.optimizations.push_back(passes::AppliedOptimization{
        .name = "helper-callsite-operand-repair",
        .detail = "Selected a plain common-operand helper tail with " +
                  std::to_string(repaired_join_items.size()) +
                  " inserted and " + std::to_string(erased_caller_swaps) +
                  " erased caller-side swap(s), independently proved through each retained-Y "
                  "continuation and charged to the final relocated artifact.",
    });
  }
  return result;
}

HelperInvariantRecallHoistResult
optimize_helper_invariant_recall_hoist(const std::vector<MachineItem>& items,
                                       const HelperInvariantRecallHoistOptions& options) {
  std::vector<std::string> labels;
  std::set<std::string> seen;
  for (const MachineItem& item : items) {
    if (item.kind == MachineItemKind::Label &&
        (!item.procedure_boundary.has_value() ||
         *item.procedure_boundary != "end") &&
        seen.insert(item.name).second) {
      labels.push_back(item.name);
    }
  }

  HelperInvariantRecallHoistResult rejection;
  rejection.items = items;
  HelperInvariantRecallHoistResult best;
  for (const std::string& label : labels) {
    HelperInvariantRecallHoistResult candidate =
        rewrite_helper_invariant_recall_hoist(items, label, options);
    if (candidate.applied > 0) {
      if (best.applied == 0 || candidate.proof.output_cells < best.proof.output_cells)
        best = std::move(candidate);
      continue;
    }
    if (!candidate.proof.reasons.empty() &&
        (candidate.proof.calls.size() > rejection.proof.calls.size() ||
         (candidate.proof.calls.size() == rejection.proof.calls.size() &&
          (rejection.proof.reasons.empty() ||
           candidate.proof.reasons.size() < rejection.proof.reasons.size())))) {
      rejection.proof = std::move(candidate.proof);
    }
  }
  return best.applied > 0 ? std::move(best) : std::move(rejection);
}

std::vector<HelperInvariantRecallHoistResult>
helper_invariant_recall_hoist_candidates(
    const std::vector<MachineItem>& items,
    const HelperInvariantRecallHoistOptions& options,
    std::size_t maximum_candidates) {
  std::vector<HelperInvariantRecallHoistResult> result;
  if (maximum_candidates == 0) return result;
  std::set<std::string> labels;
  std::set<std::tuple<std::size_t,int,int,bool,bool>> identities;
  for (const auto& item : items) {
    if (item.kind != MachineItemKind::Label ||
        (item.procedure_boundary && *item.procedure_boundary == "end") ||
        !labels.insert(item.name).second) continue;
    auto candidate = rewrite_helper_invariant_recall_hoist(items,item.name,options);
    if (candidate.applied <= 0 || !candidate.proof.proved ||
        !candidate.proof.final_artifact_proved) continue;
    const auto& p = candidate.proof;
    if (!identities.emplace(p.helper_body_begin_item_index,p.recall_opcode,
            static_cast<int>(p.insertion),p.swap_return_operands,p.preserve_entry_x).second)
      continue;
    result.push_back(std::move(candidate));
  }
  std::stable_sort(result.begin(),result.end(),[](const auto& a,const auto& b){
    return a.proof.output_cells < b.proof.output_cells;
  });
  if (result.size() > maximum_candidates) result.resize(maximum_candidates);
  return result;
}

} // namespace mkpro::core
