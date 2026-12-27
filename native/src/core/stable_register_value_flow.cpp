#include "mkpro/core/stable_register_value_flow.hpp"

#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/opcodes.hpp"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <set>
#include <stdexcept>
#include <unordered_set>

namespace mkpro::core {

namespace {

constexpr std::size_t kTrackedRegisters = 8;  // R7..Re

bool is_indirect_flow_opcode(int opcode) {
  const int family = opcode & 0xf0;
  return family == 0x70 || family == 0x80 || family == 0x90 || family == 0xa0 ||
         family == 0xc0 || family == 0xe0;
}

bool is_indirect_memory_opcode(int opcode) {
  const int family = opcode & 0xf0;
  return family == 0xb0 || family == 0xd0;
}

std::string tracked_register_name(std::size_t slot) {
  static const char* const names[kTrackedRegisters] = {"7", "8", "9", "a",
                                                       "b", "c", "d", "e"};
  return names[slot];
}

// Number-entry buffer: absent while no entry is in progress, a digit string
// while an exact integer entry is being typed, and poisoned when the entry
// contains anything the analysis does not model (fraction, exponent, overlong
// integer entry, or an ambiguous join). Sign closes a proved integer entry.
struct EntryBuffer {
  bool poisoned = false;
  std::optional<std::string> digits;

  bool operator==(const EntryBuffer&) const = default;
};

using StableWord = const std::string*;
using StableRegisters = std::array<StableWord, kTrackedRegisters>;

class StableWords {
 public:
  StableWord intern(std::string value) {
    // References into an unordered_set survive rehash. Use exact spellings:
    // equality for the fixed point is stricter than equality at a join.
    return &*words_.insert(std::move(value)).first;
  }

  StableWord known(std::optional<std::string> value) {
    return value ? intern(std::move(*value)) : nullptr;
  }

  StableWord recall(std::size_t slot, StableWord value);
  StableWord write_back(std::size_t slot, StableWord value,
                        IndirectOperationKind kind, AddressSpaceModel model);

 private:
  // One entry per register and operation for this proof only. Exact interned
  // spellings matter, even when two words have equal decimal values.
  struct Projection {
    StableWord input = nullptr;
    StableWord output = nullptr;
    AddressSpaceModel model{};
  };
  std::array<Projection, kTrackedRegisters> recalls_{}, flow_{}, memory_{};
  std::unordered_set<std::string> words_;
};

struct AbstractState {
  StableWord x = nullptr;
  EntryBuffer entry;
  StableRegisters registers{};

  bool operator==(const AbstractState&) const = default;
};

StableWord join_value(StableWord left, StableWord right) {
  if (left == right)
    return left;
  // The selector evaluator canonicalizes the exponent marker to lower case.
  // This is spelling only, unlike rewriting a scientific machine word as a
  // fixed-point decimal (which can change its selector interpretation).
  const auto same_character = [](char a, char b) {
    return a == b || (a == 'E' && b == 'e') || (a == 'e' && b == 'E');
  };
  if (left && right && left->size() == right->size() &&
      std::equal(left->begin(), left->end(), right->begin(), same_character))
    return left;
  return nullptr;
}

std::optional<std::string> export_word(StableWord word) {
  return word ? std::optional<std::string>{*word} : std::nullopt;
}

EntryBuffer join_entry(const EntryBuffer& left, const EntryBuffer& right) {
  if (left == right)
    return left;
  return EntryBuffer{.poisoned = true};
}

AbstractState join_state(const AbstractState& left, const AbstractState& right) {
  AbstractState result;
  result.x = join_value(left.x, right.x);
  result.entry = join_entry(left.entry, right.entry);
  for (std::size_t slot = 0; slot < kTrackedRegisters; ++slot)
    result.registers[slot] = join_value(left.registers[slot], right.registers[slot]);
  return result;
}

std::optional<std::string> canonical_integer(const std::string& digits) {
  if (digits.empty() || digits.size() > 8)
    return std::nullopt;
  try {
    return std::to_string(std::stoll(digits));
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

StableWord negated_value(StableWords& words, StableWord value) {
  if (!value || value->empty())
    return nullptr;
  if (value->front() == '-')
    return words.intern(value->substr(1U));
  if (*value == "0")
    return value;
  return words.intern("-" + *value);
}

// Recall normalizes ordinary fractions in X without rewriting their source
// memory. A fixed-point spelling must not survive a later store as an order-0
// selector: for example, -0.1 and -1.0000000e-1 have different addressing.
StableWord recalled_value(StableWords& words, StableWord value) {
  if(!value)return nullptr;
  const auto normalized=normalized_finite_ordinary_word(*value);
  if(!normalized)return value;
  const auto exponent_at=normalized->find('e');
  const int exponent=std::stoi(normalized->substr(exponent_at+1U));
  int position=0;
  for(std::size_t i=normalized->starts_with('-')?1U:0U;i<exponent_at;++i) {
    const char digit=(*normalized)[i];
    if(digit=='.')continue;
    if(digit!='0' && position>exponent)return words.intern(*normalized);
    ++position;
  }
  // Integer spellings are already equivalent selector representatives. Keep
  // their established canonical-small-integer facts and entry-buffer policy.
  return value;
}

std::optional<std::string> selector_write_back(const std::string& register_name_value,
                                               StableWord value,
                                               IndirectOperationKind kind,
                                               AddressSpaceModel model) {
  if (!value)
    return std::nullopt;
  try {
    const std::optional<IndirectAddressEvaluation> evaluated =
        evaluate_indirect_address(register_name_value, *value, kind, model);
    if (!evaluated.has_value())
      return std::nullopt;
    return evaluated->result_value;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

StableWord StableWords::recall(std::size_t slot, StableWord value) {
  if (!value) return nullptr;
  auto& previous = recalls_[slot];
  if (previous.input != value) {
    previous.output = recalled_value(*this, value);
    previous.input = value;
  }
  return previous.output;
}

StableWord StableWords::write_back(std::size_t slot, StableWord value,
                                   IndirectOperationKind kind, AddressSpaceModel model) {
  if (!value) return nullptr;
  auto& previous = (kind == IndirectOperationKind::Flow ? flow_ : memory_)[slot];
  if (previous.input != value || previous.model != model) {
    previous = {value, known(selector_write_back(tracked_register_name(slot), value, kind, model)),
                model};
  }
  return previous.output;
}

// Transfer of one executed command over the abstract state. Everything not
// explicitly modeled forgets X and ends any number entry while keeping the
// tracked registers, which is sound because only stores, indirect memory
// stores, and the loop opcodes write data registers, and all of those are
// handled explicitly.
AbstractState transfer(const AbstractState& input, const MachineItem& item,
                       std::size_t item_index,
                       const AuthoritativePostLayoutControlFlow& flow,
                       AddressSpaceModel model, StableWords& words) {
  AbstractState state = input;
  const int opcode = item.opcode;

  if (opcode >= 0x00 && opcode <= 0x09) {
    if (state.entry.poisoned) {
      state.x = nullptr;
    } else {
      std::string digits = state.entry.digits.value_or("");
      digits.push_back(static_cast<char>('0' + opcode));
      state.entry.digits = digits;
      state.x = words.known(canonical_integer(digits));
      if (!state.x)
        state.entry.poisoned = true;
    }
    return state;
  }

  state.entry = EntryBuffer{};

  if (opcode == 0x0a || opcode == 0x0c) {  // '.' and ВП extend an entry
    state.entry.poisoned = true;
    state.x = nullptr;
    return state;
  }
  if (opcode == 0x0b) {  // /-/ closes a proved integer entry
    if (input.entry.poisoned) {
      // Fractional/exponent entry and ambiguous buffers have different
      // keyboard semantics and remain outside this integer-entry proof.
      state.entry.poisoned = true;
      state.x = nullptr;
    } else if (input.entry.digits && state.x && *state.x == "0") {
      // Do not turn a typed signed zero into an ordinary-word certificate.
      // The integer entry is nevertheless closed for the following digit.
      state.x = nullptr;
    } else {
      state.x = negated_value(words, state.x);
    }
    return state;
  }
  if (opcode == 0x0e) {  // В↑ keeps X and terminates the entry
    return state;
  }
  if (opcode >= 0x40 && opcode <= 0x4e) {  // X->П r
    const int register_index_value = opcode - 0x40;
    if (register_index_value >= 7)
      state.registers[static_cast<std::size_t>(register_index_value - 7)] = state.x;
    return state;
  }
  if (opcode >= 0x60 && opcode <= 0x6e) {  // П->X r
    const int register_index_value = opcode - 0x60;
    if (register_index_value >= 7) {
      const auto slot = static_cast<std::size_t>(register_index_value - 7);
      state.x = words.recall(slot, state.registers[slot]);
    } else {
      state.x = nullptr;
    }
    return state;
  }
  if (opcode == 0x50 || opcode == 0x51 || opcode == 0x52 || opcode == 0x53 ||
      opcode == 0x54) {  // С/П, БП, В/О, ПП, К НОП keep X
    return state;
  }
  if (opcode >= 0x57 && opcode <= 0x5e) {  // conditionals and FL counters keep X
    return state;
  }
  if (is_indirect_flow_opcode(opcode)) {
    const int selector = opcode & 0x0f;
    if (selector >= 7 && selector <= 0x0e) {
      const std::size_t slot = static_cast<std::size_t>(selector - 7);
      state.registers[slot] = words.write_back(
          slot, state.registers[slot], IndirectOperationKind::Flow, model);
    }
    return state;
  }
  if (is_indirect_memory_opcode(opcode)) {
    const int selector = opcode & 0x0f;
    if (selector >= 7 && selector <= 0x0e) {
      const std::size_t slot = static_cast<std::size_t>(selector - 7);
      state.registers[slot] = words.write_back(
          slot, state.registers[slot], IndirectOperationKind::Memory, model);
    }
    if ((opcode & 0xf0) == 0xb0) {  // К X->П r may write a tracked register
      const auto targets = flow.indirect_memory_targets.find(item_index);
      if (targets == flow.indirect_memory_targets.end()) {
        state.registers.fill(nullptr);
      } else {
        for (const int target : targets->second) {
          if (target >= 7 && target <= 0x0e)
            state.registers[static_cast<std::size_t>(target - 7)] = nullptr;
        }
      }
    } else {  // К П->X r replaces X with an untracked memory value
      state.x = nullptr;
    }
    return state;
  }

  state.x = nullptr;
  return state;
}

std::optional<std::size_t> previous_executable_item(const std::vector<MachineItem>& items,
                                                    std::size_t before) {
  for (std::size_t item_index = before; item_index-- > 0;) {
    if (items.at(item_index).kind != MachineItemKind::Label)
      return item_index;
  }
  return std::nullopt;
}

}  // namespace

PostLayoutInputBoundaryProof prove_post_layout_input_boundaries(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow) {
  PostLayoutInputBoundaryProof result;
  const auto fail = [&](std::string reason) {
    result.reasons.push_back(std::move(reason));
    return result;
  };
  if (!flow.proved || flow.execution_states.empty() ||
      flow.execution_successors.size() != flow.execution_states.size() ||
      flow.execution_edges.size() != flow.execution_states.size()) {
    return fail("stable-register value flow requires an authoritative execution graph");
  }
  // Only external input contexts need reverse edges. Still validate the
  // complete typed graph, including successors that cannot be entries.
  PostLayoutSuccessors states_by_item(items.size());
  std::vector<bool> entry_items(items.size(), false);
  for (const auto& entry : flow.external_entries)
    if (entry.entry.item_index < items.size()) entry_items[entry.entry.item_index] = true;
  std::vector<std::size_t> predecessor_row(flow.execution_states.size());
  PostLayoutSuccessors predecessors;
  for (std::size_t state = 0; state < flow.execution_states.size(); ++state) {
    const auto item = flow.execution_states[state].item_index;
    if (item >= items.size() || items[item].kind != MachineItemKind::Op)
      return fail("an execution state does not reference an ordinary command");
    if (entry_items[item]) {
      states_by_item[item].push_back(state);
      predecessor_row[state] = predecessors.size();
      predecessors.emplace_back();
    }
  }
  for (std::size_t state = 0; state < flow.execution_successors.size(); ++state) {
    for (const std::size_t successor : flow.execution_successors.at(state)) {
      if (successor >= flow.execution_states.size())
        return fail("the execution graph references a missing state");
      if (entry_items[flow.execution_states[successor].item_index])
        predecessors[predecessor_row[successor]].push_back(state);
    }
    const auto& successors = flow.execution_successors.at(state);
    const auto& edges = flow.execution_edges.at(state);
    for (const auto& edge : edges) {
      if (edge.target_state >= flow.execution_states.size())
        return fail("an execution edge references a missing state");
      if (std::find(successors.begin(), successors.end(), edge.target_state) ==
          successors.end())
        return fail("labelled execution edges do not match their successor projection");
    }
    if (std::any_of(successors.begin(), successors.end(), [&](std::size_t successor) {
          return std::none_of(edges.begin(), edges.end(),
                              [&](const auto& edge) { return edge.target_state == successor; });
        }))
      return fail("labelled execution edges do not match their successor projection");
  }

  const auto matching_states = [&](const PostLayoutExternalEntryState& entry) {
    detail::InlineProofRow<std::size_t, 2> matched;
    for (const auto state : states_by_item[entry.entry.item_index]) {
      const PostLayoutExecutionState& candidate = flow.execution_states.at(state);
      if (candidate.item_index != entry.entry.item_index ||
          candidate.address != entry.entry.address ||
          candidate.formal_opcode != entry.formal_opcode ||
          candidate.formal_return_stack != entry.formal_return_stack ||
          candidate.return_stack.size() != entry.return_stack.size()) {
        continue;
      }
      bool same_stack = true;
      for (std::size_t slot = 0; slot < entry.return_stack.size(); ++slot) {
        if (candidate.return_stack.at(slot) != entry.return_stack.at(slot).address) {
          same_stack = false;
          break;
        }
      }
      if (same_stack)
        matched.push_back(state);
    }
    return matched;
  };

  // Resume values travel only along their exact execution edges. Grouping
  // roots by stop item would mix distinct caller return contexts.
  auto& main_states = result.main_states;
  auto& input_boundary_states = result.input_boundary_states;
  input_boundary_states.resize(flow.execution_states.size(), false);
  for (const PostLayoutExternalEntryState& entry : flow.external_entries) {
    if (entry.entry.item_index >= items.size())
      return fail("an external entry references a missing item");
    const auto matched = matching_states(entry);
    if (matched.empty())
      return fail("an external entry has no exact execution context");
    switch (entry.kind) {
    case ExternalEntryKind::Main:
      main_states.insert(main_states.end(), matched.begin(), matched.end());
      break;
    case ExternalEntryKind::ManualSingleStep:
    case ExternalEntryKind::ManualContinuous: {
      const auto& command = items.at(entry.entry.item_index);
      const auto& anchor = entry.manual_interaction;
      const auto previous = previous_executable_item(items, entry.entry.item_index);
      const auto expected_kind = entry.kind == ExternalEntryKind::ManualSingleStep
          ? ManualInteractionAnchorKind::SingleStepCommand
          : ManualInteractionAnchorKind::ContinuousResume;
      if (!anchor || anchor->protocol_id < 0 || anchor->phase < 0 ||
          anchor->kind != expected_kind || command.manual_interaction != anchor ||
          command.raw || !previous)
        return fail("manual input has no matching typed protocol anchor");
      const auto& prior = items.at(*previous);
      const auto& prior_anchor = prior.manual_interaction;
      const bool first = anchor->phase == 0;
      if (prior.raw || !prior_anchor || prior_anchor->protocol_id != anchor->protocol_id ||
          (first
               ? prior_anchor->kind != ManualInteractionAnchorKind::PromptStop ||
                     prior_anchor->phase != -1 || prior.opcode != 0x50 ||
                     prior.stop_disposition != StopDisposition::Resumable
               : prior_anchor->kind != ManualInteractionAnchorKind::SingleStepCommand ||
                     prior_anchor->phase != anchor->phase - 1 ||
                     prior.opcode < 0x40 || prior.opcode > 0x4e))
        return fail("manual input does not follow its prompt or preceding store phase");
      for (const auto state : matched) {
        const auto& target = flow.execution_states.at(state);
        const auto& incoming = predecessors[predecessor_row[state]];
        const bool linked = std::any_of(incoming.begin(), incoming.end(),
            [&](std::size_t predecessor) {
              const auto& origin = flow.execution_states.at(predecessor);
              if (origin.item_index != *previous ||
                  origin.return_stack != target.return_stack ||
                  origin.formal_return_stack != target.formal_return_stack)
                return false;
              const auto& edges = flow.execution_edges.at(predecessor);
              return std::any_of(edges.begin(), edges.end(), [&](const auto& edge) {
                return edge.target_state == state &&
                       edge.kind == (first ? PostLayoutExecutionEdgeKind::Resume
                                           : PostLayoutExecutionEdgeKind::Fallthrough);
              });
            });
        if (!linked)
          return fail("manual input has no exact predecessor in its protocol");
        input_boundary_states.at(state) = true;
      }
      break;
    }
    case ExternalEntryKind::ResumableStop: {
      for (const auto state : matched) {
        const auto& target = flow.execution_states.at(state);
        const auto& incoming = predecessors[predecessor_row[state]];
        const bool linked = std::any_of(incoming.begin(), incoming.end(),
            [&](std::size_t predecessor) {
              const auto& origin = flow.execution_states.at(predecessor);
              const auto& stop = items.at(origin.item_index);
              if (stop.raw || (stop.opcode != 0x50 && stop.opcode != 0x29) ||
                  stop.stop_disposition != StopDisposition::Resumable ||
                  origin.return_stack != target.return_stack ||
                  origin.formal_return_stack != target.formal_return_stack)
                return false;
              const auto& edges = flow.execution_edges.at(predecessor);
              return std::any_of(edges.begin(), edges.end(), [&](const auto& edge) {
                return edge.target_state == state &&
                       edge.kind == PostLayoutExecutionEdgeKind::Resume;
              });
            });
        if (!linked)
          return fail("a resumable entry has no exact typed stop predecessor");
        input_boundary_states.at(state) = true;
      }
      break;
    }
    }
  }

  for (const auto& edges : flow.execution_edges)
    for (const auto& edge : edges)
      if (edge.kind == PostLayoutExecutionEdgeKind::Resume &&
          (edge.target_state >= input_boundary_states.size() ||
           !input_boundary_states.at(edge.target_state)))
        return fail("a resume edge has no validated external input boundary");

  if (result.main_states.empty())
    return fail("input-boundary proof requires a main entry");
  result.proved = true;
  return result;
}

StableRegisterValueFlow analyze_stable_register_value_flow(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& flow, AddressSpaceModel model) {
  StableRegisterValueFlow result;
  const auto fail = [&](std::string reason) {
    result.reasons.push_back(std::move(reason));
    return result;
  };
  if (has_executable_address_words(items)) {
    const auto image = materialize_post_layout_byte_image(
        items, {.address_space_model = model});
    if (!image.has_value())
      return fail("stable-register value flow requires a valid final operand byte image");
    return analyze_stable_register_value_flow(image->items, preloads, flow, model);
  }
  const auto boundaries = prove_post_layout_input_boundaries(items, flow);
  if (!boundaries.proved) {
    result.reasons = boundaries.reasons;
    return result;
  }
  const auto& main_states = boundaries.main_states;
  const auto& input_boundary_states = boundaries.input_boundary_states;
  StableWords words;
  AbstractState main_entry_state;
  for (const PreloadReport& preload : preloads) {
    const int register_index_value = register_index(preload.register_name);
    if (register_index_value >= 7 && register_index_value <= 0x0e)
      main_entry_state.registers[static_cast<std::size_t>(register_index_value - 7)] =
          words.intern(preload.value);
  }

  std::vector<std::optional<AbstractState>> in_value(flow.execution_states.size());
  std::vector<std::optional<AbstractState>> out_value(flow.execution_states.size());

  std::deque<std::size_t> worklist;
  std::vector<char> queued(flow.execution_states.size(), 0);
  const auto enqueue = [&](std::size_t state) {
    if (!queued.at(state)) {
      queued.at(state) = 1;
      worklist.push_back(state);
    }
  };
  const auto merge_in = [&](std::size_t state, const AbstractState& incoming) {
    std::optional<AbstractState>& current = in_value.at(state);
    AbstractState entered = incoming;
    if (input_boundary_states.at(state)) {
      entered.x = nullptr;
      entered.entry = EntryBuffer{.poisoned = true};
    }
    const AbstractState next =
        current.has_value() ? join_state(*current, entered) : entered;
    if (!current.has_value() || !(*current == next)) {
      current = next;
      enqueue(state);
    }
  };

  for (const std::size_t state : main_states)
    merge_in(state, main_entry_state);
  // Ordinary/error resumes and manual phases inherit registers only through
  // the authoritative graph, including skipped error padding and exact caller
  // frames. merge_in forgets X at every input boundary, also on loop re-entry.

  // One fixpoint over exact predecessor edges, with no extra cross-context
  // dependencies between executions of the same physical stop instruction.
  std::size_t iterations = 0;
  const std::size_t iteration_limit = flow.execution_states.size() * 64U + 1024U;
  while (!worklist.empty()) {
    if (++iterations > iteration_limit)
      return fail("stable-register value flow did not reach a fixpoint");
    const std::size_t state = worklist.front();
    worklist.pop_front();
    queued.at(state) = 0;
    if (!in_value.at(state).has_value())
      continue;
    const std::size_t item_index = flow.execution_states.at(state).item_index;
    const AbstractState next_out = transfer(*in_value.at(state), items.at(item_index),
                                            item_index, flow, model, words);
    if (out_value.at(state).has_value() && *out_value.at(state) == next_out)
      continue;
    out_value.at(state) = next_out;
    for (const std::size_t successor : flow.execution_successors.at(state))
      merge_in(successor, next_out);
  }

  result.total_states = flow.execution_states.size();
  result.x_before_state.resize(flow.execution_states.size());
  result.x_after_state.resize(flow.execution_states.size());
  std::vector<std::optional<StableRegisters>> by_item(items.size());
  for (std::size_t state = 0; state < flow.execution_states.size(); ++state) {
    if (!in_value.at(state).has_value() || !out_value.at(state).has_value())
      continue;
    ++result.valued_states;
    result.x_before_state[state] = export_word(in_value.at(state)->x);
    result.x_after_state[state] = export_word(out_value.at(state)->x);
    const std::size_t item_index = flow.execution_states.at(state).item_index;
    auto& existing = by_item[item_index];
    if (!existing) {
      existing = in_value.at(state)->registers;
    } else {
      for (std::size_t slot = 0; slot < kTrackedRegisters; ++slot) {
        (*existing)[slot] = join_value((*existing)[slot], in_value.at(state)->registers[slot]);
      }
    }
  }
  for (std::size_t item = 0; item < by_item.size(); ++item) {
    if (!by_item[item]) continue;
    std::array<std::optional<std::string>, kTrackedRegisters> registers;
    for (std::size_t slot = 0; slot < kTrackedRegisters; ++slot)
      registers[slot] = export_word((*by_item[item])[slot]);
    result.before_item.emplace_hint(result.before_item.end(), item, std::move(registers));
  }
  if (result.valued_states != result.total_states)
    return fail("execution context has no initialized or protocol-derived value state");
  result.proved = true;
  return result;
}


PostLayoutMantissaBitProof prove_post_layout_mantissa_bits(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<std::size_t>& requested_items,
    std::size_t maximum_work) {
  PostLayoutMantissaBitProof result;
  const auto boundaries = prove_post_layout_input_boundaries(items, flow);
  if (!boundaries.proved || requested_items.empty())
    return result;
  constexpr std::uint32_t unknown = 0x0fffffffU;
  using State = std::array<std::uint32_t, 19>; // X/Y/Z/T, R0..Re
  State initial;
  initial.fill(unknown);
  std::set<int> loaded;
  for (const auto& preload : preloads) {
    const auto name = preload.register_name;
    if (name.size() != 1U || std::string("0123456789abcde").find(name[0]) == std::string::npos)
      return result;
    const int reg = register_index(name);
    if (!loaded.insert(reg).second)
      return result;
    const auto& word = preload.value;
    if (preload.setup_expression || preload.setup_target_name ||
        word.size() != 8U || word[0] < '1' || word[0] > '9' ||
        !std::all_of(word.begin(), word.end(), [](char c) { return c >= '0' && c <= '9'; }))
      continue;
    std::uint32_t bits = 0;
    for (std::size_t i = 1; i < word.size(); ++i)
      bits = (bits << 4U) | static_cast<std::uint32_t>(word[i] - '0');
    initial[static_cast<std::size_t>(4 + reg)] = bits;
  }
  const auto count = flow.execution_states.size();
  std::vector<std::optional<State>> incoming(count);
  std::vector<bool> queued(count, false);
  std::deque<std::size_t> pending;
  const auto merge = [&](std::size_t state, State value) {
    if (boundaries.input_boundary_states[state])
      std::fill_n(value.begin(), 4, unknown);
    if (incoming[state]) {
      for (std::size_t slot = 0; slot < value.size(); ++slot)
        value[slot] |= (*incoming[state])[slot];
      if (value == *incoming[state])
        return;
    }
    incoming[state] = value;
    if (!queued[state]) {
      queued[state] = true;
      pending.push_back(state);
    }
  };
  for (const auto state : boundaries.main_states)
    merge(state, initial);

  while (!pending.empty()) {
    if (result.work >= maximum_work) {
      result.exhausted = true;
      return result;
    }
    ++result.work;
    const auto state = pending.front();
    pending.pop_front();
    queued[state] = false;
    const auto at = flow.execution_states[state].item_index;
    const auto& item = items[at];
    const auto before = *incoming[state];
    auto after = before;
    const int code = item.opcode, family = code & 0xf0, reg = code & 15;
    const auto push = [&](std::uint32_t x) {
      after[0] = x; after[1] = before[0]; after[2] = before[1]; after[3] = before[2];
    };
    const bool regular_register = reg < 15;
    if (item.raw || code < 0 || code > 0xee || code == 0x1f ||
        code == 0x4f || code == 0x6f ||
        (family >= 0x70 && !regular_register)) {
      after.fill(unknown);
    } else if (family == 0x40 && regular_register) {
      after[static_cast<std::size_t>(4 + reg)] = before[0];
    } else if (family == 0x60 && regular_register) {
      push(before[static_cast<std::size_t>(4 + reg)]);
    } else if (family == 0xb0 || family == 0xd0) {
      // Even a stable selector can change its stored BCD word on access.
      after[static_cast<std::size_t>(4 + reg)] = unknown;
      const auto found = flow.indirect_memory_targets.find(at);
      if (family == 0xb0) {
        if (found == flow.indirect_memory_targets.end() || found->second.empty()) {
          std::fill(after.begin() + 4, after.end(), unknown);
        } else {
          for (const int target : found->second) {
            if (target < 0 || target >= 15)
              return result;
            auto& bits = after[static_cast<std::size_t>(4 + target)];
            bits = found->second.size() == 1U ? before[0] : bits | before[0];
          }
        }
      } else {
        std::uint32_t bits = 0;
        if (found == flow.indirect_memory_targets.end() || found->second.empty()) {
          bits = unknown;
        } else {
          for (const int target : found->second) {
            if (target < 0 || target >= 15)
              return result;
            bits |= after[static_cast<std::size_t>(4 + target)];
          }
        }
        push(bits);
      }
    } else if (is_indirect_flow_opcode(code)) {
      after[static_cast<std::size_t>(4 + reg)] = unknown;
    } else if (code == 0x5d || code == 0x5b || code == 0x58 || code == 0x5a) {
      const int counter = code == 0x5d ? 0 : code == 0x5b ? 1 : code == 0x58 ? 2 : 3;
      after[static_cast<std::size_t>(4 + counter)] = unknown;
    } else if (code == 0x50 || code == 0x29) {
      std::fill_n(after.begin(), 4, unknown);
    } else if (code == 0x51 || code == 0x52 || code == 0x53 || code == 0x54 ||
               opcode_by_code(code).takes_address) {
      // Control transfers themselves do not change the data stack.
    } else if (code == 0x14) {
      std::swap(after[0], after[1]);
    } else if (code == 0x25) {
      after[0] = before[1]; after[1] = before[2]; after[2] = before[3]; after[3] = before[0];
    } else if (code == 0x0d) {
      after[0] = 0;
    } else if (code == 0x0e || code == 0x0f) {
      push(code == 0x0e ? before[0] : unknown);
    } else if (code <= 0x0c) {
      // Unknown numeric-entry mode may both edit X and lift the old stack.
      std::fill_n(after.begin(), 4, unknown);
    } else {
      const auto effect = opcode_by_code(code).stack_effect;
      switch (effect) {
      case StackEffect::ConsumeYDrop:
        after[1] = before[2]; after[2] = before[3]; after[3] = before[3];
        [[fallthrough]];
      case StackEffect::ConsumeYKeep:
        after[0] = code == 0x37 ? before[0] & before[1]
            : code == 0x38 || code == 0x39 ? before[0] | before[1] : unknown;
        break;
      case StackEffect::Preserves:
        after[0] = unknown;
        break;
      case StackEffect::Shifts:
        push(unknown);
        break;
      case StackEffect::Exposes:
        after[0] = before[1]; after[1] = before[2]; after[2] = before[3]; after[3] = before[3];
        break;
      case StackEffect::Unknown:
      case StackEffect::Barrier:
        after.fill(unknown);
        break;
      }
    }
    for (const auto next : flow.execution_successors[state])
      merge(next, after);
  }
  // A disconnected/external context is not bottom evidence about its value.
  if (std::any_of(incoming.begin(), incoming.end(), [](const auto& state) { return !state; }))
    return result;
  const std::set<std::size_t> wanted(requested_items.begin(), requested_items.end());
  for (std::size_t state = 0; state < count; ++state) {
    const auto at = flow.execution_states[state].item_index;
    if (!wanted.contains(at))
      continue;
    result.x_possible_bits[at] |= (*incoming[state])[0];
  }
  return result;
}

}  // namespace mkpro::core
