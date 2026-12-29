#include "mkpro/core/instruction_effects.hpp"
#include "mkpro/core/passes/liveness_analysis.hpp"
#include "ir_analysis.hpp"

#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/post_layout_packed_sign.hpp"
#include "mkpro/core/passes/cfg.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/stable_register_value_flow.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <exception>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace mkpro::core::passes {

namespace {

void insert_if_named(RegisterValueSet& registers, const std::string& register_name) {
  if (!register_name.empty())
    registers.insert(register_name);
}

void add_indirect_selector_definition(RegisterEffects& effects, const IrOp& op) {
  if (op.register_name.empty())
    return;
  // Symbolic analysis cannot derive the selector class from register_name, so
  // it uses the lowered opcode. Ordinary IR tests and hand-built passes may
  // carry only a base opcode; retain their physical-name contract.
  if (!op.meta.logical_register_analysis) {
    try {
      if (!core::is_stable_indirect_selector(op.register_name))
        effects.must_defs.insert(op.register_name);
    } catch (const std::exception&) {
    }
    return;
  }
  int selector = op.opcode & 0x0f;
  // The xF aliases are the R0 pre-decrement forms on the stock machine.
  if (selector == 0x0f)
    selector = 0;
  if (selector >= 0 && selector <= 6)
    effects.must_defs.insert(op.register_name);
}

constexpr std::string_view physical_names = "0123456789abcde";

RegisterValueSet physical_register_universe() {
  RegisterValueSet registers;
  for (const char name : physical_names)
    registers.emplace_hint(registers.end(), 1U, name);
  return registers;
}

RegisterValueSet register_universe(const std::vector<IrOp>& ops,
                                   const std::vector<RegisterEffects>& effects,
                                   bool include_physical_register_universe) {
  RegisterValueSet registers =
      include_physical_register_universe ? physical_register_universe() : RegisterValueSet{};
  for (std::size_t index = 0; index < ops.size(); ++index) {
    const IrOp& op = ops.at(index);
    switch (op.kind) {
    case IrKind::Store:
    case IrKind::Recall:
    case IrKind::IndirectStore:
    case IrKind::IndirectRecall:
    case IrKind::IndirectJump:
    case IrKind::IndirectCall:
    case IrKind::IndirectCondJump:
      insert_if_named(registers, op.register_name);
      break;
    case IrKind::Loop:
      insert_if_named(registers,
                      op.meta.logical_register_analysis && op.meta.logical_register_name.has_value()
                          ? *op.meta.logical_register_name
                          : loop_counter_register(op.counter));
      break;
    case IrKind::Label:
    case IrKind::Jump:
    case IrKind::CondJump:
    case IrKind::Call:
    case IrKind::Return:
    case IrKind::Stop:
    case IrKind::Plain:
    case IrKind::OrphanAddress:
      break;
    }
    registers.insert(effects.at(index).uses.begin(), effects.at(index).uses.end());
    registers.insert(effects.at(index).must_defs.begin(), effects.at(index).must_defs.end());
    registers.insert(effects.at(index).may_defs.begin(), effects.at(index).may_defs.end());
  }
  return registers;
}

// The equations are independent for each register. Solve 64 names at once,
// then publish the same sorted sets as the public API. Logical registers
// are not limited to the hardware bank or to a single word.
template<class Index, class Instruction>
auto solve_live_sets(const RegisterValueSet& universe, const std::vector<RegisterEffects>& effects,
                     const std::vector<std::vector<Index>>& successors,
                     const std::vector<std::vector<Index>>& predecessors,
                     Instruction instruction, LivenessInfo* projection = nullptr) {
  const auto count = successors.size();
  std::vector<RegisterValueSet> live_in(count), live_out(count);
  using Mask = std::uint64_t;
  for (auto next = universe.begin(); next != universe.end();) {
    std::array<const std::string*, 64> names{};
    std::map<std::string_view, Mask> bits;
    for (std::size_t i = 0; i < names.size() && next != universe.end(); ++i, ++next) {
      names[i] = &*next;
      bits.emplace(*next, Mask{1} << i);
    }
    const auto encode = [&](const RegisterValueSet& values) {
      Mask mask = 0;
      for (const auto& reg : values)
        if (const auto found = bits.find(reg); found != bits.end()) mask |= found->second;
      return mask;
    };
    struct Transfer { Mask uses, kills; };
    std::vector<Transfer> transfers;
    transfers.reserve(effects.size());
    for (const auto& effect : effects)
      transfers.push_back({encode(effect.uses), encode(effect.must_defs)});

    std::vector<Mask> in(count), out(count);
    std::vector<bool> queued(count, true);
    std::deque<std::size_t> work;
    for (std::size_t id = count; id-- > 0U;) work.push_back(id);
    while (!work.empty()) {
      const auto id = work.front();
      work.pop_front();
      queued[id] = false;
      Mask outgoing = 0;
      for (const auto target : successors[id])
        outgoing |= in[static_cast<std::size_t>(target)];
      out[id] = outgoing;
      const auto transfer = transfers[instruction(id)];
      const auto incoming = transfer.uses | (outgoing & ~transfer.kills);
      // A predecessor reads only IN, not OUT. A killed change stops here.
      if (in[id] == incoming) continue;
      in[id] = incoming;
      for (const auto source : predecessors[id]) {
        const auto pred = static_cast<std::size_t>(source);
        if (!queued[pred]) {
          queued[pred] = true;
          work.push_back(pred);
        }
      }
    }
    const auto publish = [&](Mask mask, RegisterValueSet& values) {
      for (; mask; mask &= mask - 1U)
        values.insert(values.end(), *names[static_cast<std::size_t>(std::countr_zero(mask))]);
    };
    // Each batch represents a disjoint sorted slice of the universe. Union
    // contexts in that representation instead of rebuilding a tree for
    // every context and then merging its strings into the instruction sets.
    std::vector<Mask> projected_in(projection ? effects.size() : 0U);
    std::vector<Mask> projected_out(projected_in.size());
    for (std::size_t id = 0; id < count; ++id) {
      publish(in[id], live_in[id]);
      publish(out[id], live_out[id]);
      if (projection) {
        const auto at = instruction(id);
        projected_in[at] |= in[id];
        projected_out[at] |= out[id];
      }
    }
    for (std::size_t at = 0; at < projected_in.size(); ++at) {
      publish(projected_in[at], projection->live_in[at]);
      publish(projected_out[at], projection->live_out[at]);
    }
  }
  return std::pair{std::move(live_in), std::move(live_out)};
}

void add_interference(RegisterInterferenceGraph& graph, const std::string& left,
                      const std::string& right) {
  if (left.empty() || right.empty() || left == right)
    return;
  graph.neighbors[left].insert(right);
  graph.neighbors[right].insert(left);
}

void add_clique(RegisterInterferenceGraph& graph, const RegisterValueSet& registers) {
  for (auto left = registers.begin(); left != registers.end(); ++left) {
    graph.neighbors.try_emplace(*left);
    for (auto right = std::next(left); right != registers.end(); ++right)
      add_interference(graph, *left, *right);
  }
}

// A demand proof, not a replacement for conservative liveness. Cutting a
// queried value's definitions restricts the graph to paths that could still
// observe its OLD value. On that graph a conditional select can retain its
// previous input, exposing a constant guard that rules out the remaining read.
// No IR instruction, stack effect or condition is rewritten here.
struct GuardedLifetimeProof {
  std::set<std::pair<std::string, std::string>> disjoint_pairs;
  RegisterValueSet dead_at_entry;
  std::set<GuardedDefinitionUseQuery> excluded_uses;
  std::set<GuardedOldWordQuery> dead_words;
  std::size_t work = 0;
  bool exhausted = false;
};

// The only learned memory facts are literal entry values and guards. Intern
// those names once. A hardware bank fits inline; arbitrary logical liveness
// namespaces retain the same join and kill operations in the spill slots.
class GuardedMemory {
 public:
  static constexpr std::size_t kInlineSlots = 16;
  explicit GuardedMemory(std::size_t count = 0)
      : spill_(count > kInlineSlots ? count - kInlineSlots : 0U) {}

  static std::uint32_t bit(std::size_t slot) { return std::uint32_t{1} << slot; }

  std::optional<int> value(std::size_t slot) const {
    if (slot >= kInlineSlots) return spill_[slot - kInlineSlots];
    return (known_ & bit(slot)) != 0U ? std::optional{values_[slot]} : std::nullopt;
  }

  void set(std::size_t slot, int number) {
    if (slot >= kInlineSlots) {
      spill_[slot - kInlineSlots] = number;
    } else {
      values_[slot] = number;
      known_ |= bit(slot);
    }
  }

  void kill(std::uint32_t inline_mask, const std::vector<std::size_t>& spill_slots) {
    known_ &= ~inline_mask;
    for (const auto slot : spill_slots) spill_[slot - kInlineSlots].reset();
  }

  bool meet(const GuardedMemory& incoming) {
    auto common = known_ & incoming.known_;
    for (auto pending = common; pending != 0U; pending &= pending - 1U) {
      const auto slot = static_cast<std::size_t>(std::countr_zero(pending));
      if (values_[slot] != incoming.values_[slot]) common &= ~bit(slot);
    }
    bool changed = known_ != common;
    known_ = common;
    for (std::size_t slot = 0; slot < spill_.size(); ++slot)
      if (spill_[slot] && spill_[slot] != incoming.spill_[slot]) {
        spill_[slot].reset();
        changed = true;
      }
    return changed;
  }

 private:
  std::array<int, kInlineSlots> values_{};
  std::uint32_t known_ = 0;
  std::vector<std::optional<int>> spill_;
};

template <class Successors>
GuardedLifetimeProof guarded_register_lifetimes(
    const std::vector<IrOp>& ops, const std::vector<RegisterEffects>& effects,
    const std::vector<std::size_t>& instructions,
    const Successors& successors,
    const std::vector<std::vector<std::size_t>>& predecessors,
    const std::vector<std::size_t>& roots, const LivenessOptions& options,
    const std::vector<GuardedDefinitionUseQuery>& queries = {},
    std::size_t maximum_work = 400000U,
    const std::map<std::size_t,int>* exact_signs = nullptr,
    const std::map<std::size_t,std::string>* stable_sign_carriers = nullptr,
    const std::vector<GuardedOldWordQuery>& old_queries = {}) {
  using Id = std::size_t;
  using Pair = std::pair<std::string, std::string>;
  GuardedLifetimeProof proved;
  if ((options.equal_entry_value_classes.size() < 2U && !options.closed_program_entry &&
       queries.empty() && old_queries.empty()) ||
      instructions.empty() ||
      std::any_of(effects.begin(), effects.end(), [](const RegisterEffects& effect) {
        return effect.uses_all_registers || effect.may_define_any_register;
      }))
    return proved;

  struct SelectWindow {
    Id store = 0;
    Id branch = 0;
    Id zero = 0;
    Id nonzero = 0;
    std::string reg;
  };
  std::vector<SelectWindow> windows;
  RegisterValueSet guards;
  const auto op_at = [&](Id id) -> const IrOp& { return ops.at(instructions.at(id)); };
  // Branch encoding is not a predicate fact. Indirect conditions use the
  // same zero/sign tests; their selector effects still come from the original
  // IR and their exact alternatives still come from the caller's graph.
  const auto condition_code = [](const IrOp& op) {
    if (op.kind == IrKind::CondJump) return op.opcode;
    if (op.kind == IrKind::IndirectCondJump) {
      switch (op.opcode & 0xf0) {
      case 0x70: return 0x57;
      case 0x90: return 0x59;
      case 0xc0: return 0x5c;
      case 0xe0: return 0x5e;
      }
    }
    return -1;
  };
  const auto fallthrough_edge = [&](Id from, Id to) {
    // The IR liveness graph includes labels; the authoritative physical graph
    // skips them. Both describe the same fallthrough command.
    for (Id site = instructions.at(from) + 1U; site < ops.size(); ++site) {
      if (site == instructions.at(to))
        return true;
      if (ops.at(site).kind != IrKind::Label)
        break;
    }
    return false;
  };
  const auto unique_next = [&](Id id) -> std::optional<Id> {
    for (int labels = 0; labels < 16; ++labels) {
      if (successors.at(id).size() != 1U)
        return std::nullopt;
      id = successors.at(id).front();
      if (predecessors.at(id).size() != 1U)
        return std::nullopt;
      if (op_at(id).kind != IrKind::Label)
        return id;
    }
    return std::nullopt;
  };
  for (Id begin = 0; begin < instructions.size(); ++begin) {
    const IrOp& input = op_at(begin);
    if (input.kind != IrKind::Recall || input.register_name.empty() ||
        input.meta.manual_interaction.has_value())
      continue;
    const auto select = unique_next(begin);
    const auto write = select.has_value() ? unique_next(*select) : std::nullopt;
    const auto difference = write.has_value() ? unique_next(*write) : std::nullopt;
    const auto branch = difference.has_value() ? unique_next(*difference) : std::nullopt;
    if (!branch.has_value() || op_at(*select).meta.manual_interaction.has_value() ||
        op_at(*write).meta.manual_interaction.has_value() ||
        op_at(*difference).meta.manual_interaction.has_value() ||
        op_at(*branch).meta.manual_interaction.has_value() || op_at(*select).kind != IrKind::Plain ||
        op_at(*select).opcode != 0x36 || op_at(*write).kind != IrKind::Store ||
        op_at(*write).register_name != input.register_name ||
        op_at(*difference).kind != IrKind::Plain || op_at(*difference).opcode != 0x11 ||
        (condition_code(op_at(*branch)) != 0x5e && condition_code(op_at(*branch)) != 0x57) ||
        successors.at(*branch).size() != 2U)
      continue;
    const auto& edges = successors.at(*branch);
    const auto fallthrough = std::find_if(edges.begin(), edges.end(), [&](Id to) {
      return fallthrough_edge(*branch, to);
    });
    if (fallthrough == edges.end() ||
        std::count_if(edges.begin(), edges.end(), [&](Id to) {
          return fallthrough_edge(*branch, to);
        }) != 1)
      continue;
    const Id taken = edges.front() == *fallthrough ? edges.back() : edges.front();
    const bool equality = condition_code(op_at(*branch)) == 0x5e;
    windows.push_back({*write, *branch, equality ? *fallthrough : taken,
                       equality ? taken : *fallthrough, input.register_name});
    guards.insert(input.register_name);
  }
  // A demanded old-word proof can also rely on an ordinary loaded guard.
  // Track only its actual direct recall followed by a closed zero/sign test;
  // unknown values remain unknown. Max-select retention below stays separate.
  for(Id state=0;state<instructions.size();++state){
    const auto& input=op_at(state);
    if(input.kind!=IrKind::Recall || input.register_name.empty() || input.meta.manual_interaction)continue;
    const auto branch=unique_next(state);
    if(branch && !op_at(*branch).meta.manual_interaction && condition_code(op_at(*branch))>=0)
      guards.insert(input.register_name);
  }
  if (windows.empty() && guards.empty() && old_queries.empty()) {
    if (std::getenv("MKPRO_NATIVE_TRACE_GUARDED_LIFETIMES") != nullptr)
      std::cerr << "[guarded-register-lifetime] no select window, ops=" << ops.size() << '\n';
    return proved;
  }

  std::vector<Pair> pairs;
  for (auto left = options.equal_entry_value_classes.begin();
       queries.empty() && left != options.equal_entry_value_classes.end(); ++left) {
    if (!left->second.starts_with("literal:"))
      continue;
    for (auto right = std::next(left); right != options.equal_entry_value_classes.end(); ++right) {
      if (left->second != right->second)
        continue;
      bool eligible = true;
      bool writes_left = false;
      bool writes_right = false;
      for (Id site = 0; site < ops.size(); ++site) {
        const auto& effect = effects.at(site);
        const bool touches = effect.uses.contains(left->first) || effect.uses.contains(right->first) ||
            effect.must_defs.contains(left->first) || effect.must_defs.contains(right->first) ||
            effect.may_defs.contains(left->first) || effect.may_defs.contains(right->first);
        if (touches && ops.at(site).kind != IrKind::Recall && ops.at(site).kind != IrKind::Store) {
          eligible = false;
          break;
        }
        writes_left = writes_left || effect.must_defs.contains(left->first);
        writes_right = writes_right || effect.must_defs.contains(right->first);
      }
      if (eligible && writes_left && writes_right)
        pairs.emplace_back(left->first, right->first);
    }
  }
  std::vector<std::string> eligible_registers;
  if (options.closed_program_entry && queries.empty() && old_queries.empty() && !windows.empty()) {
    RegisterValueSet defined;
    RegisterValueSet used;
    RegisterValueSet disqualified;
    for (Id site = 0; site < ops.size(); ++site) {
      const auto& effect = effects.at(site);
      const bool direct_memory =
          ops.at(site).kind == IrKind::Recall || ops.at(site).kind == IrKind::Store;
      for (const std::string& reg : effect.must_defs) {
        defined.insert(reg);
        if (!direct_memory)
          disqualified.insert(reg);
      }
      for (const std::string& reg : effect.uses) {
        used.insert(reg);
        if (!direct_memory)
          disqualified.insert(reg);
      }
      for (const std::string& reg : effect.may_defs)
        disqualified.insert(reg);
    }
    for (const auto& [reg, value_class] : options.equal_entry_value_classes) {
      (void)value_class;
      if (defined.contains(reg) && used.contains(reg) && !disqualified.contains(reg))
        eligible_registers.push_back(reg);
    }
  }
  if (pairs.empty() && eligible_registers.empty() && queries.empty() && old_queries.empty())
    return proved;

  enum class Entry { Unknown, Closed, Digits };
  struct Facts {
    GuardedMemory memory;
    std::optional<int> x;
    Entry entry = Entry::Unknown;
    // A demand starts in a real reference execution. Global certificates remain
    // valid until a select-store is hypothetically retained by the slice.
    // Once a path diverges, only explicit unaffected-carrier facts may return.
    bool reference_execution = true;
    bool meet(const Facts& incoming) {
      bool changed = memory.meet(incoming.memory);
      if (reference_execution && !incoming.reference_execution) {
        reference_execution = false;
        changed = true;
      }
      if (x && x != incoming.x) {
        x.reset();
        changed = true;
      }
      if (entry != Entry::Unknown && entry != incoming.entry) {
        entry = Entry::Unknown;
        changed = true;
      }
      return changed;
    }
  };
  const auto small_integer = [](const std::string& value) -> std::optional<int> {
    if (!value.starts_with("literal:"))
      return std::nullopt;
    const char* first = value.data() + 8;
    const char* last = value.data() + value.size();
    int number = 0;
    const auto parsed = std::from_chars(first, last, number);
    if (parsed.ec != std::errc{} || parsed.ptr != last || number < -1024 || number > 1024)
      return std::nullopt;
    return number;
  };
  std::map<std::string, Id> memory_slots;
  std::vector<std::pair<Id, int>> entry_values;
  for (const auto& [reg, value] : options.equal_entry_value_classes)
    if (const auto number = small_integer(value)) {
      const auto slot = memory_slots.try_emplace(reg, memory_slots.size()).first->second;
      entry_values.emplace_back(slot, *number);
    }
  for (const auto& guard : guards)
    memory_slots.try_emplace(guard, memory_slots.size());

  struct MemoryTransfer {
    std::optional<Id> operand;
    std::uint32_t kill_mask = 0;
    std::vector<Id> spill_kills;
  };
  std::vector<MemoryTransfer> memory_transfers(ops.size());
  for (Id site = 0; site < ops.size(); ++site) {
    auto& memory = memory_transfers[site];
    const auto& op = ops[site];
    if (op.kind == IrKind::Recall || (op.kind == IrKind::Store && guards.contains(op.register_name)))
      if (const auto slot = memory_slots.find(op.register_name); slot != memory_slots.end())
        memory.operand = slot->second;
    for (const auto* defs : {&effects[site].must_defs, &effects[site].may_defs})
      for (const auto& reg : *defs)
        if (const auto slot = memory_slots.find(reg); slot != memory_slots.end()) {
          if (slot->second < GuardedMemory::kInlineSlots)
            memory.kill_mask |= GuardedMemory::bit(slot->second);
          else
            memory.spill_kills.push_back(slot->second);
        }
  }
  const auto transfer = [&](Facts state, Id id, bool retain_selector, bool global_path,
                            const RegisterValueSet* sliced_payload = nullptr) {
    const IrOp& op = op_at(id);
    const auto& memory = memory_transfers[instructions[id]];
    const auto old_word = retain_selector && memory.operand
        ? state.memory.value(*memory.operand) : std::nullopt;
    state.memory.kill(memory.kill_mask, memory.spill_kills);
    if (op.meta.manual_interaction.has_value()) {
      state.x.reset();
      state.entry = Entry::Unknown;
    }
    if (op.kind == IrKind::Store) {
      if (memory.operand) {
        if (retain_selector) {
          state.reference_execution = false;
          if (old_word) state.memory.set(*memory.operand, *old_word);
        } else if (state.x.has_value()) {
          state.memory.set(*memory.operand, *state.x);
        }
      }
      state.entry = Entry::Closed;
    } else if (op.kind == IrKind::Recall) {
      state.x = memory.operand ? state.memory.value(*memory.operand) : std::nullopt;
      state.entry = Entry::Closed;
    } else if (op.kind == IrKind::IndirectRecall) {
      state.x.reset();
      state.entry = Entry::Closed;
    } else if (op.kind == IrKind::IndirectStore) {
      // Even a singleton write is conservatively forgotten, not inferred from
      // X: this proof never needs an indirect write to establish a constant.
      state.entry = Entry::Closed;
    } else if (op.kind == IrKind::Stop) {
      state.x.reset();
      state.entry = Entry::Unknown;
    } else if (op.kind == IrKind::Plain) {
      if (op.opcode >= 0 && op.opcode <= 9) {
        if (state.entry == Entry::Closed)
          state.x = op.opcode;
        else if (state.entry == Entry::Digits && state.x.has_value() && *state.x >= 0 &&
                 *state.x * 10 + op.opcode <= 1024)
          state.x = *state.x * 10 + op.opcode;
        else
          state.x.reset();
        state.entry = Entry::Digits;
      } else if (op.opcode == 0x0b) {
        if (state.x.has_value())
          state.x = -*state.x;
        // The numeric value is known, but sign entry is not a proof that a
        // following digit starts a new mantissa rather than continuing input.
        state.entry = Entry::Unknown;
      } else if (op.opcode == 0x32 && exact_signs && exact_signs->contains(id) &&
          (global_path || state.reference_execution || (sliced_payload && stable_sign_carriers && stable_sign_carriers->contains(id) &&
              !sliced_payload->contains(stable_sign_carriers->at(id)) &&
              !guards.contains(stable_sign_carriers->at(id))))) {
        state.x=exact_signs->at(id);
        state.entry=Entry::Closed;
      } else if (op.opcode == 0x0d) {
        state.x = 0;
        state.entry = Entry::Closed;
      } else if (op.opcode == 0x0e) {
        state.entry = Entry::Closed;
      } else if (op.opcode == 0x54) {
        if (state.entry != Entry::Closed)
          state.entry = Entry::Unknown;
      } else {
        state.x.reset();
        state.entry = op.opcode >= 0x10 && op.opcode <= 0x3b ? Entry::Closed : Entry::Unknown;
      }
    } else if (op.kind != IrKind::Label && state.entry != Entry::Closed) {
      // Calls/returns preserve X, but an open keyboard entry is not assumed
      // to survive a flow instruction. A closed entry cannot become open.
      state.entry = Entry::Unknown;
    }
    // Exact finite values have the same physical dependency discipline as
    // projected signs. They may restore X after a closed carrier read/update,
    // never after a definition erased by this demand slice or its own guard.
    if(exact_signs && exact_signs->contains(id) &&
        (op.kind==IrKind::Recall || op.kind==IrKind::Store ||
         (op.kind==IrKind::Plain && op.opcode==0x0b)) &&
        (global_path || state.reference_execution || (sliced_payload && stable_sign_carriers && stable_sign_carriers->contains(id) &&
            !sliced_payload->contains(stable_sign_carriers->at(id)) &&
            !guards.contains(stable_sign_carriers->at(id))))){
      state.x=exact_signs->at(id);
      // A value fact is not an entry-mode certificate. In particular, the
      // sign-edit key must not manufacture a fresh-literal boundary.
      if(op.kind==IrKind::Recall || op.kind==IrKind::Store)state.entry=Entry::Closed;
    }
    return state;
  };
  struct Branch {
    int code = -1;
    std::optional<Id> fallthrough;
  };
  std::vector<Branch> branches(instructions.size());
  for (Id from = 0; from < instructions.size(); ++from) {
    auto& branch = branches[from];
    const auto& op = op_at(from);
    branch.code = condition_code(op);
    if (branch.code < 0 || op.meta.manual_interaction || successors.at(from).size() != 2U)
      continue;
    const auto& links = successors.at(from);
    const bool first = fallthrough_edge(from, links.front());
    const bool last = fallthrough_edge(from, links.back());
    if (first != last) branch.fallthrough = first ? links.front() : links.back();
  }
  const auto permits = [&](Id from, Id to, const Facts& input) {
    const auto& branch = branches[from];
    if (!input.x || !branch.fallthrough)
      return true;
    bool predicate = false;
    switch (branch.code) {
      case 0x5e: predicate = *input.x == 0; break;
      case 0x57: predicate = *input.x != 0; break;
      case 0x5c: predicate = *input.x < 0; break;
      case 0x59: predicate = *input.x >= 0; break;
      default: return true;
    }
    return (to == *branch.fallthrough) == predicate;
  };
  using Seed = std::pair<Id, Facts>;
  struct PropagationRows {
    explicit PropagationRows(std::size_t count) : states(count), queued(count, false) {}
    std::vector<std::optional<Facts>> states;
    std::vector<bool> queued;
    std::vector<Id> touched;
    std::deque<Id> work;

    void clear() {
      for (const auto id : touched) {
        states[id].reset();
        queued[id] = false;
      }
      touched.clear();
      work.clear();
    }
  };

  const bool trace_details = std::getenv("MKPRO_NATIVE_TRACE_GUARDED_LIFETIME_DETAILS") != nullptr;
  bool& exhausted = proved.exhausted;
  const auto propagate = [&](PropagationRows& rows, const std::vector<Seed>& seeds,
                             const std::vector<bool>* relevant,
                             const RegisterValueSet* payload, const std::set<Id>& retain,
                             std::optional<Id> observed_use = std::nullopt,
                             std::optional<Id> observed_context = std::nullopt,
                             bool observe_terminal_bank = false) {
    rows.clear();
    auto& [states, queued, touched, work] = rows;
    const auto merge = [&](Id id, const Facts& incoming) {
      if (relevant != nullptr && !relevant->at(id))
        return;
      auto& fact = states.at(id);
      if (fact) {
        if (!fact->meet(incoming)) return;
      } else {
        fact = incoming;
        touched.push_back(id);
      }
      if (!queued.at(id)) {
        queued.at(id) = true;
        work.push_back(id);
      }
    };
    for (const auto& [id, facts] : seeds)
      merge(id, facts);
    while (!work.empty()) {
      if (proved.work >= maximum_work) {
        exhausted = true;
        return false;
      }
      ++proved.work;
      const Id id = work.front();
      work.pop_front();
      queued.at(id) = false;
      const auto& effect = effects.at(instructions.at(id));
      if (payload != nullptr) {
        const std::string& name = *payload->begin();
        if (observed_use.has_value()
                ? (instructions.at(id) == *observed_use &&
                   (!observed_context || id == *observed_context))
                : (effect.uses.contains(name) ||
                   (observe_terminal_bank && successors.at(id).empty() &&
                    !(interaction(op_at(id)).terminal_stop() && interaction(op_at(id)).display_xy)))) {
          if (trace_details) {
            std::cerr << "[guarded-register-lifetime] old read " << name << " at "
                      << instructions.at(id) << " facts:";
            for (const auto& [reg, slot] : memory_slots)
              if (const auto value = states.at(id)->memory.value(slot))
                std::cerr << ' ' << reg << '=' << *value;
            std::cerr << '\n';
          }
          return false;
        }
        if (effect.must_defs.contains(name))
          continue;
      }
      const Facts after = transfer(*states.at(id), id, retain.contains(id), payload == nullptr, payload);
      for (const Id to : successors.at(id))
        if (permits(id, to, *states.at(id)))
          merge(to, after);
    }
    return true;
  };

  Facts entry{.memory = GuardedMemory(memory_slots.size())};
  if (trace_details) {
    for (std::size_t i = 0; i < ops.size(); ++i) {
      const auto& op = ops.at(i);
      std::cerr << "[guarded-register-lifetime] ir " << i << " kind="
                << static_cast<int>(op.kind) << " opcode=" << op.opcode
                << " reg=" << op.register_name
                << " manual=" << op.meta.manual_interaction.has_value() << '\n';
    }
  }
  if (trace_details)
    for (const auto& [reg, value] : options.equal_entry_value_classes)
      std::cerr << "[guarded-register-lifetime] setup " << reg << '=' << value << '\n';
  for (const auto& [slot, number] : entry_values) entry.memory.set(slot, number);
  std::vector<Seed> seeds;
  Facts invariant = entry;
  for (const auto& memory : memory_transfers)
    invariant.memory.kill(memory.kill_mask, memory.spill_kills);
  for (const Id root : roots)
    if (root == 0U || !options.closed_program_entry)
      seeds.emplace_back(root, root == 0U ? entry : invariant);
  PropagationRows global(instructions.size());
  if (!propagate(global, seeds, nullptr, nullptr, {}))
    return proved;
  PropagationRows demand(instructions.size());
  std::vector<core::detail::InlineProofRow<Id, 2>> contexts(
      queries.empty() && old_queries.empty() ? 0U : ops.size());
  if (!contexts.empty())
    for (Id id = 0; id < instructions.size(); ++id)
      contexts[instructions[id]].push_back(id);

  struct Slice {
    std::vector<bool> relevant;
    std::set<Id> retain;
  };
  using SliceKey = std::tuple<std::string, std::optional<Id>, std::optional<Id>>;
  std::map<SliceKey, Slice> slices;
  const auto get_slice = [&](const std::string& payload,
                             std::optional<Id> observed_use = std::nullopt,
                             std::optional<Id> observed_context = std::nullopt) -> const Slice& {
    const SliceKey key{payload, observed_use, observed_context};
    if (const auto found = slices.find(key); found != slices.end())
      return found->second;
    Slice slice{std::vector<bool>(instructions.size(), false), {}};
    std::deque<Id> work;
    for (Id id = 0; id < instructions.size(); ++id)
      if (observed_use.has_value()
              ? (instructions.at(id) == *observed_use &&
                 (!observed_context || id == *observed_context))
              : effects.at(instructions.at(id)).uses.contains(payload)) {
        slice.relevant.at(id) = true;
        work.push_back(id);
      }
    while (!work.empty()) {
      const Id id = work.front();
      work.pop_front();
      for (const Id from : predecessors.at(id))
        if (!slice.relevant.at(from) &&
            !effects.at(instructions.at(from)).must_defs.contains(payload)) {
          slice.relevant.at(from) = true;
          work.push_back(from);
        }
    }
    for (const SelectWindow& window : windows)
      if (slice.relevant.at(window.branch) && !slice.relevant.at(window.zero) &&
          slice.relevant.at(window.nonzero))
        slice.retain.insert(window.store);
    return slices.emplace(key, std::move(slice)).first->second;
  };
  const auto dead_after_other_writes = [&](const std::string& payload, const std::string& other) {
    const Slice& slice = get_slice(payload);
    std::vector<Seed> starts;
    for (Id id = 0; id < instructions.size(); ++id) {
      if (!effects.at(instructions.at(id)).must_defs.contains(other))
        continue;
      // With a closed entry contract, an unreachable execution context is
      // not an additional invocation. Unknown or unresolved transfers have
      // already rejected the matched-context proof before reaching here.
      if (!global.states.at(id))
        continue;
      const Facts after = transfer(*global.states.at(id), id, false, true);
      for (const Id to : successors.at(id))
        starts.emplace_back(to, after);
    }
    const RegisterValueSet query{payload};
    return propagate(demand, starts, &slice.relevant, &query, slice.retain);
  };
  if (!eligible_registers.empty() && options.closed_program_entry) {
    for (const std::string& candidate : eligible_registers) {
      if (exhausted)
        break;
      Facts entry_without = entry;
      if (const auto slot = memory_slots.find(candidate); slot != memory_slots.end()) {
        if (slot->second < GuardedMemory::kInlineSlots)
          entry_without.memory.kill(GuardedMemory::bit(slot->second), {});
        else
          entry_without.memory.kill(0U, {slot->second});
      }
      std::vector<Seed> entry_seeds;
      for (const Id root : roots) {
        if (root == 0U)
          entry_seeds.emplace_back(root, entry_without);
      }
      if (entry_seeds.empty())
        continue;
      const Slice& slice = get_slice(candidate);
      const RegisterValueSet query{candidate};
      if (propagate(demand, entry_seeds, &slice.relevant, &query, slice.retain))
        proved.dead_at_entry.insert(candidate);
    }
    if (!proved.dead_at_entry.empty()) {
      std::set<Pair> seen_pairs(pairs.begin(), pairs.end());
      for (const std::string& dead : proved.dead_at_entry) {
        for (const std::string& other : eligible_registers) {
          if (dead == other)
            continue;
          const Pair pair = dead < other ? Pair{dead, other} : Pair{other, dead};
          if (seen_pairs.insert(pair).second)
            pairs.push_back(pair);
        }
      }
    }
  }
  for (const Pair& pair : pairs) {
    if (exhausted)
      break;
    if (dead_after_other_writes(pair.first, pair.second) &&
        dead_after_other_writes(pair.second, pair.first))
      proved.disjoint_pairs.insert(pair);
  }
  for (const GuardedDefinitionUseQuery& query : queries) {
    if (exhausted)
      break;
    if (query.definition >= ops.size() || query.use >= ops.size() ||
        query.register_name.empty() ||
        !effects.at(query.definition).must_defs.contains(query.register_name) ||
        contexts[query.use].empty() ||
        (query.definition_state && (*query.definition_state >= instructions.size() ||
            instructions[*query.definition_state] != query.definition)) ||
        (query.use_state && (*query.use_state >= instructions.size() ||
            instructions[*query.use_state] != query.use)) ||
        ops.at(query.definition).meta.manual_interaction.has_value())
      continue;
    const Slice& slice = get_slice(query.register_name, query.use, query.use_state);
    std::vector<Seed> starts;
    for (const auto id : contexts[query.definition]) {
      if ((query.definition_state && id != *query.definition_state) || !global.states[id])
        continue;
      const Facts after = transfer(*global.states[id], id, false, true);
      for (const Id to : successors.at(id))
        if (permits(id, to, *global.states[id]))
          starts.emplace_back(to, after);
    }
    const RegisterValueSet payload{query.register_name};
    if (!starts.empty() &&
        propagate(demand, starts, &slice.relevant, &payload, slice.retain, query.use, query.use_state))
      proved.excluded_uses.insert(query);
  }
  for (const GuardedOldWordQuery& query : old_queries) {
    if (exhausted) break;
    if (query.after_instruction >= ops.size() || query.register_name.size()!=1U ||
        std::string{"0123456789abcde"}.find(query.register_name.front())==std::string::npos ||
        effects.at(query.after_instruction).must_defs.contains(query.register_name) ||
        effects.at(query.after_instruction).may_defs.contains(query.register_name) ||
        (query.execution_state && (*query.execution_state >= instructions.size() ||
            instructions[*query.execution_state] != query.after_instruction)))
      continue;
    const Slice& slice = get_slice(query.register_name);
    std::vector<Seed> starts;
    for (const auto id : contexts[query.after_instruction]) {
      if ((query.execution_state && id != *query.execution_state) || !global.states[id]) continue;
      const Facts after = transfer(*global.states[id], id, false, true);
      for (const Id to : successors.at(id))
        if (permits(id, to, *global.states[id])) starts.emplace_back(to, after);
    }
    const RegisterValueSet payload{query.register_name};
    // The reverse slice includes reads. Public terminal observations must be
    // included separately; otherwise an empty relevance set would hide them.
    std::vector<bool> relevant = slice.relevant;
    std::deque<Id> terminal;
    for (Id id = 0; id < instructions.size(); ++id)
      if (successors[id].empty() &&
          !(interaction(op_at(id)).terminal_stop() && interaction(op_at(id)).display_xy)) {
        relevant[id] = true; terminal.push_back(id);
      }
    while (!terminal.empty()) {
      const Id id = terminal.front(); terminal.pop_front();
      for (const Id from : predecessors[id])
        if (!relevant[from] && !effects.at(instructions[from]).must_defs.contains(query.register_name)) {
          relevant[from] = true; terminal.push_back(from);
        }
    }
    std::set<Id> retain;
    for (const SelectWindow& window : windows)
      if (relevant[window.branch] && !relevant[window.zero] && relevant[window.nonzero])
        retain.insert(window.store);
    if (!starts.empty() && propagate(demand, starts, &relevant, &payload, retain,
                                    std::nullopt, std::nullopt, true))
      proved.dead_words.insert(query);
  }
  if (std::getenv("MKPRO_NATIVE_TRACE_GUARDED_LIFETIMES") != nullptr) {
    std::cerr << "[guarded-register-lifetime] states=" << instructions.size()
              << " select-windows=" << windows.size() << " pairs=" << pairs.size()
              << " proved=" << proved.disjoint_pairs.size()
              << " excluded-uses=" << proved.excluded_uses.size()
              << " exhausted=" << exhausted << '\n';
    for (const auto& [left, right] : proved.disjoint_pairs)
      std::cerr << "[guarded-register-lifetime] disjoint " << left << " / " << right << '\n';
  }
  return proved;
}

// A bounded pushdown expansion keeps a return attached to its actual caller.
// Repeated loop iterations reuse the same state; the bound is on proof states,
// not iterations of the compiled program. Unsupported graphs use the original
// context-insensitive fixed point without changing any optimization premise.
std::optional<LivenessInfo> matched_call_liveness(const std::vector<IrOp>& ops,
                                                 LivenessOptions options) {
  if (ops.empty() ||
      (options.equal_entry_value_classes.size() < 2U &&
       !(options.closed_program_entry &&
         std::any_of(ops.begin(), ops.end(), [](const IrOp& op) {
           return op.kind == IrKind::Plain && op.opcode == 0x36;
         })) &&
       std::none_of(ops.begin(), ops.end(), [](const IrOp& op) {
        return op.kind == IrKind::Call || op.kind == IrKind::IndirectCall;
      })) ||
      std::any_of(ops.begin(), ops.end(), [](const IrOp& op) {
        return op.meta.raw || op.kind == IrKind::OrphanAddress ||
               std::find(op.meta.roles.begin(), op.meta.roles.end(),
                         kResumableErrorPaddingRole) != op.meta.roles.end();
      })) {
    return std::nullopt;
  }

  const ControlFlowGraph graph =
      build_control_flow_graph(ops, BuildCfgOptions{.terminal_stop_fallthrough = false});
  if (!graph.targets_are_exact())
    return std::nullopt;

  const CfgTargetIndexes indexes = build_target_indexes(ops);
  const auto address_one = indexes.address_index.find(1);
  std::vector<std::size_t> call_returns;
  for (std::size_t index = 0; index < ops.size(); ++index) {
    if (ops.at(index).kind == IrKind::Call || ops.at(index).kind == IrKind::IndirectCall) {
      if (index + 1U == ops.size())
        return std::nullopt;
      call_returns.push_back(index + 1U);
    }
  }

  constexpr std::size_t kMaximumStates = 8192U;
  constexpr std::size_t kMaximumEdges = 65536U;
  constexpr std::size_t kMaximumReturnDepth = 5U;
  struct ExecutionState {
    std::size_t instruction = 0;
    std::array<std::size_t, kMaximumReturnDepth> returns{};
    std::size_t depth = 0;
    // Unreachable fragments are still analyzed. Their unmodeled caller prefix
    // returns conservatively to every call continuation, but calls made inside
    // the fragment retain their own matched suffix.
    bool unknown_prefix = false;
    bool operator==(const ExecutionState&) const = default;
  };
  struct StateHash {
    std::size_t operator()(const ExecutionState& state) const noexcept {
      std::size_t hash = state.instruction * 2U + static_cast<std::size_t>(state.unknown_prefix);
      for (std::size_t i = 0; i < state.depth; ++i)
        hash = hash * 131U + state.returns[i];
      return hash;
    }
  };
  // Only lookup uses the hash table. IDs stay in CFG traversal order.
  std::unordered_map<ExecutionState, std::size_t, StateHash> identities;
  identities.reserve(std::min(ops.size(), kMaximumStates));
  std::vector<ExecutionState> states;
  std::vector<std::vector<std::size_t>> successors;
  std::vector<bool> covered(ops.size(), false);
  bool failed = false;
  std::size_t edge_count = 0;
  const auto intern = [&](ExecutionState state) -> std::optional<std::size_t> {
    if (state.instruction >= ops.size() || state.depth > kMaximumReturnDepth) {
      failed = true;
      return std::nullopt;
    }
    const auto [existing, inserted] = identities.try_emplace(state, states.size());
    if (!inserted) return existing->second;
    if (states.size() >= kMaximumStates) {
      failed = true;
      return std::nullopt;
    }
    const std::size_t id = states.size();
    covered.at(state.instruction) = true;
    states.push_back(std::move(state));
    successors.emplace_back();
    return id;
  };
  const auto connect = [&](std::size_t from, ExecutionState target) {
    const std::optional<std::size_t> to = intern(std::move(target));
    if (!to.has_value())
      return;
    auto& row = successors.at(from);
    if (std::find(row.begin(), row.end(), *to) == row.end()) {
      row.push_back(*to);
      if (++edge_count > kMaximumEdges)
        failed = true;
    }
  };

  (void)intern(ExecutionState{});
  std::vector<std::size_t> root_states{0U};
  std::size_t processed = 0;
  // Do not let physically present but unreachable code silently disappear
  // from the allocation proof. Seed such fragments only after all ordinary
  // entry contexts have been explored, avoiding fictitious roots in callees.
  for (std::size_t seed = 0; seed < ops.size() && !failed; ++seed) {
    if (!covered.at(seed)) {
      if (const auto root = intern(ExecutionState{.instruction = seed, .unknown_prefix = true}))
        root_states.push_back(*root);
    }
    while (processed < states.size() && !failed) {
      const std::size_t from = processed++;
      const ExecutionState state = states.at(from);
      const IrOp& op = ops.at(state.instruction);
      if (op.kind == IrKind::Return) {
        ExecutionState target = state;
        if (target.depth != 0U) {
          target.instruction = target.returns[--target.depth];
          target.returns[target.depth] = 0; // Canonical unused suffix for equality.
          connect(from, std::move(target));
        } else if (state.unknown_prefix) {
          for (const std::size_t continuation : call_returns) {
            target.instruction = continuation;
            connect(from, target);
          }
          if (address_one != indexes.address_index.end()) {
            target.instruction = static_cast<std::size_t>(address_one->second);
            connect(from, target);
          }
        } else if (address_one != indexes.address_index.end()) {
          // An empty hardware return goes to physical 01, not main/00.
          target.instruction = static_cast<std::size_t>(address_one->second);
          connect(from, std::move(target));
        } else {
          failed = true;
        }
        continue;
      }
      const bool call = op.kind == IrKind::Call || op.kind == IrKind::IndirectCall;
      if (call && (state.depth == kMaximumReturnDepth ||
                   graph.edges.at(state.instruction).empty())) {
        failed = true;
        continue;
      }
      for (const CfgEdge& edge : graph.edges.at(state.instruction)) {
        if (edge.target < 0 || static_cast<std::size_t>(edge.target) >= ops.size()) {
          failed = true;
          break;
        }
        ExecutionState target = state;
        target.instruction = static_cast<std::size_t>(edge.target);
        if (call)
          target.returns[target.depth++] = state.instruction + 1U;
        connect(from, std::move(target));
      }
    }
  }
  if (failed)
    return std::nullopt;

  std::vector<RegisterEffects> effects;
  effects.reserve(ops.size());
  for (const IrOp& op : ops)
    effects.push_back(register_effects(op));
  const RegisterValueSet universe =
      register_universe(ops, effects, options.include_physical_register_universe);
  for (RegisterEffects& effect : effects) {
    if (effect.uses_all_registers)
      effect.uses.insert(universe.begin(), universe.end());
    if (effect.may_define_any_register)
      effect.may_defs.insert(universe.begin(), universe.end());
  }

  std::vector<std::vector<std::size_t>> predecessors(states.size());
  for (std::size_t from = 0; from < states.size(); ++from)
    for (const std::size_t to : successors.at(from))
      predecessors.at(to).push_back(from);
  LivenessInfo result;
  result.live_in.resize(ops.size());
  result.live_out.resize(ops.size());
  auto [live_in, live_out] = solve_live_sets(universe, effects, successors, predecessors,
      [&](std::size_t id) { return states[id].instruction; }, &result);
  result.includes_physical_register_universe = options.include_physical_register_universe;
  result.matched_call_contexts = true;
  std::vector<std::size_t> instructions;
  instructions.reserve(states.size());
  for (const ExecutionState& state : states)
    instructions.push_back(state.instruction);
  GuardedLifetimeProof guarded = guarded_register_lifetimes(
      ops, effects, instructions, successors, predecessors, root_states, options);
  result.guarded_disjoint_pairs = std::move(guarded.disjoint_pairs);
  result.guarded_dead_at_entry = std::move(guarded.dead_at_entry);
  result.call_context_lifetimes.reserve(states.size());
  for (std::size_t id = 0; id < states.size(); ++id) {
    const std::size_t instruction = states.at(id).instruction;
    result.call_context_lifetimes.push_back(CallContextLifetime{
        .instruction = instruction,
        .live_in = std::move(live_in.at(id)),
        .live_out = std::move(live_out.at(id)),
    });
  }
  return result;
}

} // namespace

static GuardedDefinitionUseProof analyze_guarded_lifetime_queries(
    const std::vector<IrOp>& ops, const core::AuthoritativePostLayoutControlFlow& flow,
    const std::vector<GuardedDefinitionUseQuery>& queries, LivenessOptions options,
    std::size_t maximum_work, const std::vector<GuardedOldWordQuery>& old_queries,
    GuardedOldWordProof* old_result) {
  if ((queries.empty() && old_queries.empty()) || queries.size() + old_queries.size() > 64U || !flow.proved ||
      flow.execution_states.empty() ||
      flow.execution_states.size() != flow.execution_successors.size())
    return {};
  if (!old_queries.empty() && !prove_post_layout_input_boundaries(lower_ir_to_machine(ops),flow).proved)
    return {};
  std::vector<RegisterEffects> effects;
  std::map<int, std::size_t> instruction_at;
  int address = 0;
  for (std::size_t i = 0; i < ops.size(); ++i) {
    if (ops[i].meta.raw || ops[i].meta.logical_register_analysis)
      return {};
    if (ops[i].kind != IrKind::Label)
      instruction_at.emplace(address, i);
    address += cells_per_op(ops[i]);
    effects.push_back(register_effects(ops[i]));
  }
  std::vector<std::size_t> instructions;
  std::vector<std::vector<std::size_t>> predecessors(flow.execution_states.size());
  std::vector<std::size_t> roots{0};
  for (std::size_t id = 0; id < flow.execution_states.size(); ++id) {
    const auto& state = flow.execution_states[id];
    const auto found = instruction_at.find(state.address);
    if (found == instruction_at.end())
      return {};
    instructions.push_back(found->second);
    for (const auto next : flow.execution_successors[id]) {
      if (next >= predecessors.size())
        return {};
      predecessors[next].push_back(id);
    }
    // Include every externally admissible return context. Resumed/manual
    // entries have only invariant setup facts, never a presumed old X value.
    for (const auto& entry : flow.external_entries) {
      if (core::post_layout_execution_matches_external_entry(state, entry) && id != 0U) {
        roots.push_back(id);
        break;
      }
    }
  }
  options.closed_program_entry = false;
  std::map<std::size_t,int> sign_facts;
  std::map<std::size_t,std::string> stable_sign_carriers;
  std::size_t sign_work=0;
  std::vector<std::size_t> sign_queries;
  for(std::size_t s=0;s<instructions.size();++s)
    if(ops[instructions[s]].kind==IrKind::Plain && ops[instructions[s]].opcode==0x32 &&
        std::find(ops[instructions[s]].meta.roles.begin(),ops[instructions[s]].meta.roles.end(),core::kUnitProjectionDemandRole)!=ops[instructions[s]].meta.roles.end())
      sign_queries.push_back(s);
  if(!sign_queries.empty()) {
    const auto items=lower_ir_to_machine(ops);
    const auto lift=analyze_post_layout_automatic_entry_lift(items,flow,maximum_work);
    std::vector<PreloadReport> fallback_preloads;
    const std::vector<PreloadReport>* active_preloads = options.runtime_preloads;
    if (!active_preloads) {
      for(const auto& [reg,word]:options.equal_entry_value_classes)
        if(word.starts_with("literal:")) fallback_preloads.push_back({.register_name=reg,.value=word.substr(8)});
      active_preloads = &fallback_preloads;
    }
    if(lift) {
      auto signs=core::prove_post_layout_packed_sign_inputs(items,flow,*lift,sign_queries,active_preloads,maximum_work);
      sign_work=signs.work; if(signs.exhausted) return {{},sign_work,true};
      sign_facts=std::move(signs.signs);
    }
  }
  if(options.discover_toggle_projection_signs) {
    std::vector<std::size_t> demanded;
    for(std::size_t s=0;s<instructions.size();++s)
      if(!sign_facts.contains(s) &&
          (ops[instructions[s]].kind==IrKind::Recall || ops[instructions[s]].kind==IrKind::Store ||
           (ops[instructions[s]].kind==IrKind::Plain &&
            (ops[instructions[s]].opcode==0x32 || ops[instructions[s]].opcode==0x0b))))
        demanded.push_back(s);
    std::vector<PreloadReport> words;
    for(const auto& [reg,word]:options.equal_entry_value_classes)
      if(word.starts_with("literal:"))words.push_back({.register_name=reg,.value=word.substr(8)});
    const auto finite=core::prove_post_layout_toggle_sign_inputs(lower_ir_to_machine(ops),flow,demanded,words,
        maximum_work-std::min(maximum_work,sign_work));
    sign_work+=finite.work;if(finite.exhausted)return {{},sign_work,true};
    sign_facts.insert(finite.signs.begin(),finite.signs.end());
    stable_sign_carriers=finite.carriers;
    sign_facts.insert(finite.values.begin(),finite.values.end());
    stable_sign_carriers.insert(finite.value_carriers.begin(),finite.value_carriers.end());
    if(std::getenv("MKPRO_NATIVE_TRACE_REGISTER_WEBS"))
      std::cerr<<"[register-web-demand] finite-signs="<<finite.signs.size()<<'\n';
  }
  auto proof = guarded_register_lifetimes(ops, effects, instructions, flow.execution_successors,
      predecessors, roots, options, queries, maximum_work-std::min(maximum_work,sign_work),
      &sign_facts, &stable_sign_carriers, old_queries);
  if (old_result && !proof.exhausted) old_result->dead_words = std::move(proof.dead_words);
  return {proof.exhausted ? std::set<GuardedDefinitionUseQuery>{}
                          : std::move(proof.excluded_uses),
          proof.work+sign_work, proof.exhausted};
}

GuardedDefinitionUseProof analyze_unreachable_definition_uses(
    const std::vector<IrOp>& ops, const core::AuthoritativePostLayoutControlFlow& flow,
    const std::vector<GuardedDefinitionUseQuery>& queries, LivenessOptions options,
    std::size_t maximum_work) {
  return analyze_guarded_lifetime_queries(ops,flow,queries,std::move(options),maximum_work,{},nullptr);
}

GuardedOldWordProof analyze_dead_old_words(
    const std::vector<IrOp>& ops, const core::AuthoritativePostLayoutControlFlow& flow,
    const std::vector<GuardedOldWordQuery>& queries, LivenessOptions options,
    std::size_t maximum_work) {
  GuardedOldWordProof result;
  const auto proof = analyze_guarded_lifetime_queries(
      ops,flow,{},std::move(options),maximum_work,queries,&result);
  result.work = proof.work; result.exhausted = proof.exhausted;
  if (result.exhausted) result.dead_words.clear();
  return result;
}

std::set<GuardedDefinitionUseQuery> prove_unreachable_definition_uses(
    const std::vector<IrOp>& ops, const core::AuthoritativePostLayoutControlFlow& flow,
    const std::vector<GuardedDefinitionUseQuery>& queries, LivenessOptions options) {
  return analyze_unreachable_definition_uses(ops, flow, queries, std::move(options)).excluded_uses;
}

PostLayoutRegisterDeadnessProof prove_post_layout_register_deadness(
    const std::vector<IrOp>& ops, const core::AuthoritativePostLayoutControlFlow& flow,
    std::size_t maximum_work) {
  PostLayoutRegisterDeadnessProof result;
  const auto fail = [&](const char* reason) {
    result.before_state.clear();
    result.reasons.emplace_back(reason);
    return result;
  };
  const auto items = lower_ir_to_machine(ops);
  const auto inputs = prove_post_layout_input_boundaries(items, flow);
  if (!inputs.proved)
    return fail("register lifetime proof requires validated input continuations");

  std::set<int> typed_protocols;
  for (const auto& item : items)
    if (!item.raw && item.manual_interaction &&
        item.manual_interaction->kind == ManualInteractionAnchorKind::PromptStop &&
        std::find(item.roles.begin(), item.roles.end(), kTypedDisplayObservationRole) !=
            item.roles.end())
      typed_protocols.insert(item.manual_interaction->protocol_id);

  std::map<std::size_t, RegisterEffects> effects;
  std::size_t machine = 0;
  for (const auto& op : ops) {
    if (op.kind == IrKind::Label) {
      ++machine;
      continue;
    }
    // A discarded source value may still reach the physical stack.
    auto effect = [&] {
      if (!op.meta.discarded_indirect_recall_value) return register_effects(op);
      auto observed = op;
      observed.meta.discarded_indirect_recall_value = false;
      return register_effects(observed);
    }();
    const bool opaque = op.meta.raw || op.meta.logical_register_analysis ||
        op.kind == IrKind::OrphanAddress || op.opcode == 0x4f || op.opcode == 0x6f ||
        (op.opcode >= 0x70 && (op.opcode & 15) == 15) ||
        // Decimal entry only touches stack/entry state, never R0..Re.
        (op.kind == IrKind::Plain && op.opcode > 0x0f &&
         (opcode_by_code(op.opcode).risk == OpcodeRisk::Dangerous ||
          opcode_by_code(op.opcode).stack_effect == StackEffect::Unknown ||
          opcode_by_code(op.opcode).stack_effect == StackEffect::Barrier));
    if (opaque)
      effect.uses_all_registers = true;
    effects.emplace(machine, std::move(effect));
    machine += static_cast<std::size_t>(cells_per_op(op));
  }
  if (machine != items.size())
    return fail("register lifetime proof has an inconsistent command mapping");

  // The meet starts at the physical universe on every edge. A non-bank
  // definition can therefore appear locally but never propagate. Keep one
  // change bit for it so even the queue order and work budget are identical.
  using Mask = std::uint32_t;
  constexpr Mask local = Mask{1} << physical_names.size();
  constexpr Mask bank = local - 1U;
  const auto bit = [](const std::string& reg) -> Mask {
    if (reg.size() != 1U) return 0;
    const auto i = physical_names.find(reg[0]);
    return i == std::string_view::npos ? 0U : Mask{1} << i;
  };
  struct Transfer {
    Mask uses = 0, defs = 0;
    bool barrier = false;
    const RegisterEffects* extra = nullptr;
  };
  const auto count = flow.execution_states.size();
  std::vector<Transfer> transfers;
  std::vector<std::vector<std::size_t>> predecessors(count);
  transfers.reserve(count);
  for (std::size_t state = 0; state < count; ++state) {
    const auto item_index = flow.execution_states[state].item_index;
    const auto found = effects.find(item_index);
    if (found == effects.end())
      return fail("register lifetime context does not reference a typed instruction");
    const auto& effect = found->second;
    Transfer transfer;
    transfer.barrier = effect.uses_all_registers || effect.may_define_any_register;
    const auto& item = items[item_index];
    if (item.manual_interaction) {
      const auto& anchor = *item.manual_interaction;
      if (!typed_protocols.contains(anchor.protocol_id) ||
          (anchor.kind != ManualInteractionAnchorKind::PromptStop &&
           !inputs.input_boundary_states[state]))
        transfer.barrier = true;
    } else if (item.opcode == 0x50 || item.opcode == 0x29) {
      // Do not leave private memory unequal at arbitrary stops or exits.
      transfer.barrier = true;
    }
    for (const auto& reg : effect.uses) transfer.uses |= bit(reg);
    for (const auto& reg : effect.must_defs) {
      if (const auto physical = bit(reg)) transfer.defs |= physical;
      else if (!effect.uses.contains(reg)) {
        transfer.defs |= local;
        transfer.extra = &effect;
      }
    }
    transfers.push_back(transfer);
    for (const auto next : flow.execution_successors[state])
      predecessors[next].push_back(state);
  }

  // Greatest safety fixed point: a word can remain dead around a cycle.
  // Reads and untyped exits remove facts backwards; definite writes cut
  // the demand. A cycle with ANY path to an old-word observation is rejected.
  std::vector<Mask> before(count, bank);
  std::deque<std::size_t> work;
  std::vector<bool> queued(count, true);
  for (std::size_t state = count; state-- > 0;)
    work.push_back(state);
  while (!work.empty()) {
    if (++result.work > maximum_work) {
      result.exhausted = true;
      return fail("register lifetime proof budget exhausted");
    }
    const auto state = work.front();
    work.pop_front();
    queued[state] = false;
    const auto& effect = transfers[state];
    Mask next = 0;
    if (!effect.barrier) {
      const auto& successors = flow.execution_successors[state];
      if (!successors.empty()) {
        next = bank;
        for (const auto successor : successors) {
          if (++result.work > maximum_work) {
            result.exhausted = true;
            return fail("register lifetime proof budget exhausted");
          }
          next &= before[successor];
        }
      }
      next = (next | effect.defs) & ~effect.uses;
    }
    if (next == before[state]) continue;
    before[state] = next;
    for (const auto predecessor : predecessors[state])
      if (!queued[predecessor]) {
        queued[predecessor] = true;
        work.push_back(predecessor);
      }
  }
  result.before_state.resize(count);
  for (std::size_t state = 0; state < count; ++state) {
    auto& names = result.before_state[state];
    for (Mask mask = before[state] & bank; mask; mask &= mask - 1U) {
      const auto index = static_cast<std::size_t>(std::countr_zero(mask));
      names.emplace_hint(names.end(), 1U, physical_names[index]);
    }
    if (before[state] & local) {
      const auto& extra = *transfers[state].extra;
      for (const auto& reg : extra.must_defs)
        if (!bit(reg) && !extra.uses.contains(reg)) names.insert(reg);
    }
  }
  result.proved = true;
  return result;
}

RegisterEffects register_effects(const IrOp& op) {
  switch (op.kind) {
  case IrKind::Store:
    return RegisterEffects{.must_defs = RegisterValueSet{op.register_name}};
  case IrKind::Recall:
    return RegisterEffects{.uses = RegisterValueSet{op.register_name}};
  case IrKind::IndirectRecall: {
    if (op.meta.discarded_indirect_recall_value) {
      RegisterEffects effects{.uses = RegisterValueSet{op.register_name}};
      add_indirect_selector_definition(effects, op);
      return effects;
    }
    const std::optional<std::set<std::string>> targets = known_indirect_memory_targets(op);
    RegisterEffects effects{
        .uses = RegisterValueSet{op.register_name},
        .uses_all_registers = !targets.has_value(),
    };
    if (targets.has_value())
      effects.uses.insert(targets->begin(), targets->end());
    add_indirect_selector_definition(effects, op);
    return effects;
  }
  case IrKind::IndirectStore: {
    const std::optional<std::set<std::string>> targets = known_indirect_memory_targets(op);
    RegisterEffects effects{.uses = RegisterValueSet{op.register_name}};
    if (!targets.has_value()) {
      effects.may_define_any_register = true;
    } else if (targets->size() == 1U) {
      effects.must_defs = *targets;
    } else {
      effects.may_defs = *targets;
    }
    add_indirect_selector_definition(effects, op);
    return effects;
  }
  case IrKind::IndirectJump:
  case IrKind::IndirectCall:
  case IrKind::IndirectCondJump: {
    RegisterEffects effects{.uses = RegisterValueSet{op.register_name}};
    add_indirect_selector_definition(effects, op);
    return effects;
  }
  case IrKind::Loop: {
    const std::string counter =
        op.meta.logical_register_analysis && op.meta.logical_register_name.has_value()
            ? *op.meta.logical_register_name
            : loop_counter_register(op.counter);
    if (counter.empty())
      return RegisterEffects{};
    return RegisterEffects{
        .uses = RegisterValueSet{counter},
        .must_defs = RegisterValueSet{counter},
    };
  }
  case IrKind::Label:
  case IrKind::Jump:
  case IrKind::CondJump:
  case IrKind::Call:
  case IrKind::Return:
  case IrKind::Stop:
  case IrKind::Plain:
  case IrKind::OrphanAddress:
    return RegisterEffects{};
  }
  return RegisterEffects{};
}

LivenessInfo compute_liveness(const std::vector<IrOp>& ops, LivenessOptions options) {
  if (std::optional<LivenessInfo> matched = matched_call_liveness(ops, options))
    return std::move(*matched);

  if (!options.equal_entry_value_classes.empty() &&
      std::getenv("MKPRO_NATIVE_TRACE_GUARDED_LIFETIMES") != nullptr)
    std::cerr << "[guarded-register-lifetime] context fallback, ops=" << ops.size()
              << " calls=" << std::count_if(ops.begin(), ops.end(), [](const IrOp& op) {
                   return op.kind == IrKind::Call || op.kind == IrKind::IndirectCall;
                 }) << '\n';

  const ControlFlowGraph graph = build_control_flow_graph(
      ops, BuildCfgOptions{
               .indirect_call_fallthrough = true,
               .unknown_indirect_flow_to_all = options.unknown_indirect_flow_to_all,
               .unresolved_direct_flow_to_all = options.unresolved_direct_flow_to_all,
               .terminal_stop_fallthrough = false,
           });
  const std::size_t size = ops.size();
  std::vector<std::vector<int>> successors(size);
  std::vector<std::vector<int>> predecessors(size);
  for (std::size_t source = 0; source < graph.edges.size(); ++source) {
    for (const CfgEdge& edge : graph.edges.at(source)) {
      if (edge.target < 0 || edge.target >= static_cast<int>(size))
        continue;
      successors.at(source).push_back(edge.target);
      predecessors.at(static_cast<std::size_t>(edge.target)).push_back(static_cast<int>(source));
    }
  }

  std::vector<RegisterEffects> effects;
  effects.reserve(size);
  for (const IrOp& op : ops)
    effects.push_back(register_effects(op));
  const RegisterValueSet universe =
      register_universe(ops, effects, options.include_physical_register_universe);

  std::set<int> conservative_sources;
  for (const CfgUncertainty& uncertainty : graph.uncertainties)
    conservative_sources.insert(uncertainty.source);
  for (std::size_t index = 0; index < effects.size(); ++index) {
    RegisterEffects& op_effects = effects.at(index);
    if (op_effects.uses_all_registers || conservative_sources.contains(static_cast<int>(index))) {
      op_effects.uses.insert(universe.begin(), universe.end());
    }
    if (op_effects.may_define_any_register)
      op_effects.may_defs.insert(universe.begin(), universe.end());
  }

  auto [live_in, live_out] = solve_live_sets(universe, effects, successors, predecessors,
      [](std::size_t id) { return id; });

  return LivenessInfo{
      .live_in = std::move(live_in),
      .live_out = std::move(live_out),
      .control_flow_targets_are_exact = graph.targets_are_exact(),
      .conservative_flow_sources =
          std::vector<int>(conservative_sources.begin(), conservative_sources.end()),
      .includes_physical_register_universe = options.include_physical_register_universe,
  };
}

bool RegisterInterferenceGraph::interferes(const std::string& left,
                                           const std::string& right) const {
  if (left == right)
    return false;
  const auto found = neighbors.find(left);
  return found != neighbors.end() && found->second.contains(right);
}

RegisterInterferenceGraph build_register_interference_graph(const std::vector<IrOp>& ops,
                                                            const LivenessInfo& liveness) {
  if (liveness.live_in.size() != ops.size() || liveness.live_out.size() != ops.size())
    return build_register_interference_graph(ops);

  RegisterInterferenceGraph graph;
  std::vector<RegisterEffects> effects;
  effects.reserve(ops.size());

  bool needs_physical_universe = !liveness.conservative_flow_sources.empty();
  for (const IrOp& op : ops) {
    RegisterEffects op_effects = register_effects(op);
    needs_physical_universe = needs_physical_universe || op_effects.uses_all_registers ||
                              op_effects.may_define_any_register;
    for (const std::string& reg : op_effects.uses)
      graph.neighbors.try_emplace(reg);
    for (const std::string& reg : op_effects.must_defs)
      graph.neighbors.try_emplace(reg);
    for (const std::string& reg : op_effects.may_defs)
      graph.neighbors.try_emplace(reg);
    effects.push_back(std::move(op_effects));
  }
  for (const RegisterValueSet& live : liveness.live_in) {
    for (const std::string& reg : live)
      graph.neighbors.try_emplace(reg);
  }
  for (const RegisterValueSet& live : liveness.live_out) {
    for (const std::string& reg : live)
      graph.neighbors.try_emplace(reg);
  }
  if (needs_physical_universe && liveness.includes_physical_register_universe) {
    for (const std::string& reg : physical_register_universe())
      graph.neighbors.try_emplace(reg);
  }

  RegisterValueSet graph_universe;
  for (const auto& [reg, unused_neighbors] : graph.neighbors) {
    (void)unused_neighbors;
    graph_universe.insert(reg);
  }

  // Contributions are the two cliques IN + definitions and OUT +
  // definitions, never IN + OUT. Accumulate their adjacency masks before
  // allocating tree nodes; preserve the sparse path for wide logical banks.
  using Mask = std::uint64_t;
  std::array<Mask, 64> adjacency{};
  std::array<const std::string*, 64> names{};
  std::map<std::string, Mask> bits;
  if (graph_universe.size() <= names.size() && !graph_universe.contains("")) {
    std::size_t index = 0;
    for (const auto& reg : graph_universe) {
      names[index] = &reg;
      bits.emplace(reg, Mask{1} << index);
      ++index;
    }
  }
  const auto encode = [&](const RegisterValueSet& registers, Mask& mask) {
    for (const auto& reg : registers) {
      const auto found = bits.find(reg);
      if (found == bits.end()) return false;
      mask |= found->second;
    }
    return true;
  };
  const auto clique = [&](Mask members) {
    for (auto row = members; row; row &= row - 1U)
      adjacency[static_cast<std::size_t>(std::countr_zero(row))] |= members;
  };
  const auto contribute = [&](std::size_t index, const RegisterValueSet& live_in,
                              const RegisterValueSet& live_out) {
    if (!bits.empty()) {
      const auto& effect = effects.at(index);
      Mask inputs = 0, outputs = 0, defs = 0;
      if (encode(live_in, inputs) && encode(live_out, outputs) &&
          encode(effect.must_defs, defs) && encode(effect.may_defs, defs) &&
          (!effect.may_define_any_register || encode(graph_universe, defs))) {
        clique(inputs | defs);
        clique(outputs | defs);
        return;
      }
    }
    add_clique(graph, live_in);
    add_clique(graph, live_out);
    RegisterValueSet definitions = effects.at(index).must_defs;
    definitions.insert(effects.at(index).may_defs.begin(), effects.at(index).may_defs.end());
    if (effects.at(index).may_define_any_register)
      definitions.insert(graph_universe.begin(), graph_universe.end());

    RegisterValueSet live_at_definition = live_in;
    live_at_definition.insert(live_out.begin(), live_out.end());
    add_clique(graph, definitions);
    for (const std::string& definition : definitions) {
      graph.neighbors.try_emplace(definition);
      for (const std::string& live : live_at_definition)
        add_interference(graph, definition, live);
    }
  };

  std::set<std::size_t> covered_context_instructions;
  for (const CallContextLifetime& row : liveness.call_context_lifetimes)
    covered_context_instructions.insert(row.instruction);
  const bool complete_contexts =
      liveness.matched_call_contexts && covered_context_instructions.size() == ops.size() &&
      (ops.empty() || *covered_context_instructions.rbegin() < ops.size());
  if (complete_contexts) {
    for (const CallContextLifetime& row : liveness.call_context_lifetimes)
      contribute(row.instruction, row.live_in, row.live_out);
  } else {
    for (std::size_t index = 0; index < ops.size(); ++index)
      contribute(index, liveness.live_in.at(index), liveness.live_out.at(index));
  }

  for (std::size_t i = 0; i < bits.size(); ++i) {
    auto& neighbors = graph.neighbors.at(*names[i]);
    for (auto row = adjacency[i] & ~(Mask{1} << i); row; row &= row - 1U)
      neighbors.insert(neighbors.end(), *names[static_cast<std::size_t>(std::countr_zero(row))]);
  }

  for (const auto& [left, right] : liveness.guarded_disjoint_pairs) {
    graph.neighbors[left].erase(right);
    graph.neighbors[right].erase(left);
  }
  return graph;
}

RegisterInterferenceGraph build_register_interference_graph(const std::vector<IrOp>& ops) {
  return build_register_interference_graph(ops, compute_liveness(ops));
}

// Only the default analysis is a pure fact of the IR. Guarded entry
// assumptions and runtime preload environments deliberately bypass it.
std::shared_ptr<const LivenessInfo> shared_default_liveness(const std::vector<IrOp>& ops) {
  const auto facts = IrAnalysisScope::for_input(ops);
  if (facts->default_liveness) return facts->default_liveness;
  auto result = std::make_shared<const LivenessInfo>(compute_liveness(ops));
  if (result->call_context_lifetimes.size() <= 512U) facts->default_liveness = result;
  return result;
}

std::pair<std::shared_ptr<const LivenessInfo>, std::shared_ptr<const RegisterInterferenceGraph>>
shared_default_interference(const std::vector<IrOp>& ops) {
  const auto facts = IrAnalysisScope::for_input(ops);
  auto live = facts->default_liveness ? facts->default_liveness : shared_default_liveness(ops);
  if (!facts->default_interference)
    facts->default_interference = std::make_shared<const RegisterInterferenceGraph>(
        build_register_interference_graph(ops, *live));
  return {std::move(live), facts->default_interference};
}

} // namespace mkpro::core::passes
