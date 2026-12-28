#include "mkpro/core/passes/hardware_representations.hpp"

#include "../ms_affine.hpp"
#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"
#include "mkpro/core/stack_value_equivalence.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace mkpro::core::passes {
namespace {

using Items = std::vector<MachineItem>;
using Index = std::size_t;
constexpr std::array loops{0x5d, 0x5b, 0x58, 0x5a};
constexpr std::int64_t largest_word = 99999999;
bool recall(int op) { return op >= 0x60 && op <= 0x6e; }
bool digit(int op) { return op >= 0 && op <= 9; }
bool branch(int op) { return op == 0x57 || op == 0x59 || op == 0x5c || op == 0x5e; }

// This tier relocates symbolic direct edges only. In particular a return
// with an empty stack, an executable operand or a formal counter must not be
// reinterpreted as a label. No insertion between a label and its command.
bool relocatable(const Items& items) {
  bool operand = false;
  for (const auto& m : items) {
    if (m.raw || m.compiler_scheduled || m.manual_interaction || !m.roles.empty() ||
        m.procedure_boundary || m.formal_opcode || m.indirect_memory_targets ||
        m.indirect_flow_targets || m.indirect_flow_formal_targets ||
        m.logical_register_name || m.logical_indirect_memory_targets ||
        !m.semantic_call_origins.empty() || m.discarded_indirect_recall_value ||
        m.borrowed_entry_phase_selector) return false;
    if (operand) {
      if (m.kind != MachineItemKind::Address || !std::holds_alternative<std::string>(m.target))
        return false;
      operand = false;
      continue;
    }
    if (m.kind == MachineItemKind::Label) continue;
    if (m.kind != MachineItemKind::Op || m.opcode < 0 || m.opcode > 0x6e ||
        m.opcode == 0x4f || m.opcode == 0x52 || m.opcode == 0x53 ||
        m.opcode == 0x5f || m.opcode == 0x3b) return false;
    if (m.stop_disposition != StopDisposition::Unknown && m.opcode != 0x50)
      return false;
    operand = opcode_by_code(m.opcode).takes_address;
  }
  return !operand;
}

StackValueEqualityState unrelated() {
  StackValueEqualityState state;
  state.stack_equal.fill(false);
  state.x1_equal = state.x2_equal = false;
  return state;
}

// Work in the original execution graph. A different X is allowed at a
// predicate only after its branch partition has separately been proved.
// No undefined read, stop, or unproved loop may hide a differing word.
bool restored(const Items& items, const AuthoritativePostLayoutControlFlow& flow,
              Index id, StackValueEqualityState state) {
  for (Index steps = 0; steps < 48; ++steps) {
    const auto& m = items[flow.execution_states[id].item_index];
    const int op = m.opcode;
    if (op != 0x51 && op != 0x54) {
      auto kind = StackValueEqualityStepKind::Plain;
      if (recall(op)) kind = StackValueEqualityStepKind::Recall;
      else if (op >= 0x40 && op <= 0x4e) kind = StackValueEqualityStepKind::Store;
      else if (op != 0x10 && op != 0x11 && op != 0x12 && op != 0x14 &&
               op != 0x31 && op != 0x32 && op != 0x34 && op != 0x35)
        return false;
      const auto step = transfer_stack_value_equality(state, op, kind);
      if (step == StackValueEqualityTransfer::Rejected) return false;
      if (step == StackValueEqualityTransfer::Converged) return true;
    }
    const auto& edges = flow.execution_edges.at(id);
    if (edges.size() != 1) return false;
    id = edges.front().target_state;
  }
  return false;
}

class Planner {
  const CompileResult& program;
  const Items& code;
  const AuthoritativePostLayoutControlFlow& flow;
  const std::vector<bool>& lift;
  std::map<Index, Index> states;
  std::optional<PostLayoutNumericRangeProof> numbers;
  std::vector<HardwareRewrite> winners;

  int op(Index i) const {
    return i < code.size() && code[i].kind == MachineItemKind::Op ? code[i].opcode : -1;
  }

  bool lifts(Index i) const {
    const auto where = states.find(i);
    return where != states.end() && lift.at(where->second);
  }

  std::optional<OrdinaryNumericRange> range(Index i) {
    if (!numbers) {
      std::vector<Index> demand;
      for (const auto& [at, id] : states) {
        (void)id;
        demand.push_back(at);
      }
      numbers = prove_post_layout_numeric_ranges(code, flow, lift, demand, &program.preloads,
          50000, NumericRangeInputPolicy::ValidatedRegisterTransport);
    }
    if (numbers->exhausted || !numbers->x_before.contains(i)) return {};
    return numbers->x_before.at(i);
  }

  bool compatible(Index end, StackValueEqualityState state) const {
    if (!states.contains(end)) return false;
    const auto& edges = flow.execution_edges[states.at(end)];
    if (edges.empty()) return false;
    for (const auto& edge : edges) {
      if (!restored(code, flow, edge.target_state, state)) return false;
    }
    return true;
  }

  // Check that all paths to this instruction execute the same straight
  // prefix exactly once. A backedge to a label before the cut invalidates it.
  bool once(Index end) const {
    for (Index i = 0; i < end; ++i) {
      if (code[i].kind == MachineItemKind::Label) continue;
      if (op(i) < 0 || opcode_by_code(op(i)).takes_address || op(i) == 0x50) return false;
    }
    for (const auto& entry : flow.external_entries)
      if (entry.entry.item_index <= end && entry.kind != ExternalEntryKind::Main) return false;
    for (Index id = 0; id < flow.execution_states.size(); ++id) {
      for (const auto& edge : flow.execution_edges[id]) {
        if (flow.execution_states[edge.target_state].item_index <= end &&
            edge.kind != PostLayoutExecutionEdgeKind::Fallthrough) return false;
      }
    }
    return true;
  }

  void offer(std::string name, std::string proof, Index start, Index stop,
             const std::vector<int>& replacement,
             std::optional<ManualStartupSequenceReport> startup = {}) {
    if (stop <= start + replacement.size() || stop > code.size()) return;
    const auto saved = stop - start - replacement.size();
    if (startup && program.steps.size() > 105U + saved) return;
    Items out;
    out.reserve(code.size() - saved);
    out.insert(out.end(), code.begin(), code.begin() + static_cast<std::ptrdiff_t>(start));
    for (int byte : replacement) {
      auto m = MachineItem::op(byte, opcode_by_code(byte).name);
      m.source_line = code[start].source_line;
      out.push_back(std::move(m));
    }
    out.insert(out.end(), code.begin() + static_cast<std::ptrdiff_t>(stop), code.end());
    if (!build_post_layout_control_flow(out).proved) return;
    winners.push_back({std::move(name), std::move(proof), std::move(out), saved, std::move(startup)});
  }

  // Replace repeated pushes of a reduction operand by three initial copies.
  // After each binary pop T is replicated, so Y, Z and T all supply the next
  // operand. Use exact nonnegative integers to justify exchanging the order
  // of the two operands. No assumption about the old stack or its last X.
  void broadcast(Index i) {
    const int seed = op(i);
    const int operand = op(i + 1);
    if (!recall(seed) || !(recall(operand) || (digit(operand) && lifts(i)))) return;
    Index end = i + 1;
    while (op(end) == operand && (op(end + 1) == 0x10 || op(end + 1) == 0x12) &&
           (!digit(operand) || lifts(end))) end += 2;
    if (end < i + 9) return;
    const auto x = range(i + 1);
    const auto y = range(i + 2);
    if (!x || !y || !x->integral || !y->integral || x->lower < 0 || y->lower < 0 ||
        x->upper > largest_word || y->upper > largest_word) return;
    std::int64_t high = x->upper;
    std::vector<int> reduced{operand, 0x0e, 0x0e, seed};
    for (Index at = i + 2; at < end; at += 2) {
      high = op(at) == 0x10 ? high + y->upper : high * y->upper;
      if (high > largest_word) return;
      reduced.push_back(op(at));
    }
    auto same = unrelated();
    same.stack_equal[0] = true;
    if (!compatible(end - 1, same)) return;
    offer("stack-t-broadcast", "Seeded a repeated operand through T for " +
          std::to_string((end - i - 1) / 2) +
          " exact binary pops; all displaced stack words die before observation.",
          i, end, reduced);
  }

  // The MK-61's logarithm has a zero at one. Use the sign partition, not
  // an approximate equality of two different numeric results. Bound its
  // domain to the ROM-tested positive integer / exact decimal lattice.
  bool logarithm_domain(Index i) {
    const auto x = range(i);
    if (x && x->integral && x->lower >= 1 && x->upper <= 99) return true;
    if (i < 2 || op(i - 1) != 0x13 || !lifts(i - 2)) return false;
    const auto divisor = op(i - 2);
    if (divisor != 2 && divisor != 4 && divisor != 5 && divisor != 8) return false;
    const auto numerator = range(i - 2);
    return numerator && numerator->integral && numerator->lower >= 1 && numerator->upper <= 99;
  }

  void monotone(Index i) {
    if (op(i) != 1 || op(i + 1) != 0x11 || !branch(op(i + 2)) ||
        !lifts(i) || !logarithm_domain(i)) return;
    auto same = unrelated();
    // Pushing a new literal and then popping it may also displace T.
    same.stack_equal[1] = same.stack_equal[2] = true;
    if (!compatible(i + 2, same)) return;
    offer("monotone-zero-branch",
          "F lg partitions the proved positive inputs at one; both continuations erase "
          "the numerical difference, X1, X2 and any displaced T.",
          i, i + 2, {0x17});
  }

  // FL decrements the eight mantissa digits, not a signed mathematical
  // integer. On a negative full-width word it therefore adds one. Retaining
  // eight digits after the step prevents a noncanonical leading zero.
  void signed_step(Index i) {
    const int home = op(i) - 0x60;
    if (home < 0 || home >= 4 || op(i + 1) != 1 ||
        (op(i + 2) != 0x10 && op(i + 2) != 0x11) ||
        op(i + 3) != 0x40 + home || op(i + 4) != 0x51 ||
        !lifts(i + 1) || !compatible(i + 4, unrelated())) return;
    auto word = range(i + 1);
    const bool increment = op(i + 2) == 0x10;
    // The value after recall is not in general a certificate of the raw
    // memory mantissa. Require a canonical literal or a memory-load proof.
    if (!word || !numbers->canonical_memory_load_states.contains(states.at(i))) {
      if (!once(i)) return;
      for (Index j = 0; j < i; ++j) if (op(j) == 0x40 + home) return;
      const PreloadReport* charge = nullptr;
      for (const auto& p : program.preloads) {
        if (p.register_name != std::to_string(home)) continue;
        if (charge || p.setup_expression || !p.setup_input_values.empty()) return;
        charge = &p;
      }
      if (!charge) return;
      std::int64_t n = 0;
      const auto& text = charge->value;
      const auto parsed = std::from_chars(text.data(), text.data() + text.size(), n);
      if (parsed.ec != std::errc{} || text != std::to_string(n)) return;
      word = OrdinaryNumericRange{n, n, true};
    }
    if (!word->integral || (increment
        ? (word->lower < -largest_word || word->upper > -10000001)
        : (word->lower < 10000001 || word->upper > largest_word))) return;
    offer("fl-signed-mantissa-step",
          increment ? "FL increments a proved eight-digit negative word and always jumps."
                    : "FL decrements a proved eight-digit positive word and always jumps.",
          i, i + 5, {loops[static_cast<Index>(home)]});
  }

  // Timed entry creates U, but the F-marker access itself is destructive.
  // Read U through the repeatable scalar ABI (docs/24), with a single
  // relocated helper and balanced calls. It returns X, not a stack push.
  void pool_ms_word() {
    for (const auto& charge : program.preloads) {
      if (charge.register_name == "1" || charge.register_name == "7") return;
    }
    for (const auto& [name, home] : program.registers) {
      (void)name;
      if (home == "1" || home == "7") return;
    }
    for (const auto& m : code) {
      if (m.kind != MachineItemKind::Op) continue;
      if (m.opcode == 0x61 || m.opcode == 0x41 || m.opcode == 0x67 ||
          m.opcode == 0x47 || m.opcode == loops[1]) return;
    }
    if (flow.external_entries.empty()) return;
    for (const auto& entry : flow.external_entries) {
      if (entry.kind != ExternalEntryKind::Main) continue;
      if (!states.contains(entry.entry.item_index) ||
          !restored(code, flow, states.at(entry.entry.item_index), unrelated())) return;
    }

    std::map<std::string, std::vector<Index>> groups;
    for (Index i = 0; i < code.size();) {
      if (!digit(op(i))) { ++i; continue; }
      const auto begin = i;
      std::string number;
      while (digit(op(i))) number += std::to_string(op(i++));
      const auto whole = number.size();
      if (op(i) == 0x0a) {
        number += '.';
        ++i;
        if (!digit(op(i))) continue;
        while (digit(op(i))) number += std::to_string(op(i++));
      }
      const auto digits = number.size() - (whole < number.size() ? 1U : 0U);
      if (op(i) == 0x0b) {
        number.insert(number.begin(), '-');
        ++i;
      }
      // One charged key and one original cell per character, including
      // the decimal point and trailing sign change. Reject partial entry,
      // signed zero, noncanonical leading zeros and implicit rounding.
      if (number.size() < 4 || digits > 8 ||
          number.find_first_of("123456789") == std::string::npos ||
          (whole > 1 && op(begin) == 0) ||
          (begin && (op(begin - 1) == 0x0a || op(begin - 1) == 0x0c)) ||
          !lifts(begin) || op(i) < 0x40 || op(i) > 0x4e) continue;
      auto same = unrelated();
      same.stack_equal[0] = true;
      if (compatible(i - 1, same)) groups[number].push_back(begin);
    }

    // Reuse a non-fallthrough boundary wherever possible. Otherwise jump over
    // the reader from 00. All inserted alignment and branch cells are charged.
    constexpr Index reader = 6;
    constexpr std::array read_u{0x0d, 0x3a, 0x35, 0x25, 0x00, 0x10, 0x52};
    Index cut = 0, occupied = 2, pc = 0;
    for (Index i = 0; i < code.size() && pc < reader; ++i) {
      if (code[i].kind == MachineItemKind::Label) continue;
      ++pc;
      if (pc >= occupied && i > 0 && op(i - 1) == 0x51 &&
          code[i].kind == MachineItemKind::Address) {
        occupied = pc;
        cut = i + 1;
      }
    }
    const auto overhead = (cut ? 0U : 2U) + reader - occupied + read_u.size();
    const auto label = [&](std::string value) {
      while (std::any_of(code.begin(), code.end(), [&](const auto& m) {
        return m.kind == MachineItemKind::Label && m.name == value;
      })) value += "_";
      return value;
    };
    const auto sub = label("__read_ms_word"), main = label("__after_ms_word");
    for (const auto& [word, sites] : groups) {
      const auto gain = sites.size() * (word.size() - 2);
      if (gain <= overhead || sites.front() < cut ||
          program.steps.size() + overhead > 105 + gain) continue;
      Items out;
      const auto emit = [&](int byte) {
        out.push_back(MachineItem::op(byte, opcode_by_code(byte).name));
      };
      for (Index i = 0; i < code.size();) {
        if (i == cut) {
          if (!cut) {
            emit(0x51);
            out.push_back(MachineItem::address(main));
          }
          for (Index j = occupied; j < reader; ++j) emit(0x54);
          out.push_back(MachineItem::label(sub));
          for (const int byte : read_u) emit(byte);
          if (!cut) out.push_back(MachineItem::label(main));
        }
        if (std::binary_search(sites.begin(), sites.end(), i)) {
          emit(0x53);
          out.push_back(MachineItem::address(sub));
          i += word.size();
        } else {
          out.push_back(code[i++]);
        }
      }
      const auto proof = shared_post_layout_control_flow(out);
      if (!proof->proved || proof->maximum_observed_return_depth != 1) continue;
      ManualStartupSequenceReport startup;
      startup.steps = MsConstant{word}.startup_keys();
      startup.reason = "Experimental Ms: after setup and loading the main program, phase 1. "
                       "Press each key for one frame, release for two; @N waits N frames. "
                       "Start with В/О С/П.";
      winners.push_back({"ms-repeated-scalar",
          "Read U=" + word + " at " + std::to_string(sites.size()) +
          " independent stores via ПП 06. Charged " + std::to_string(overhead) +
          " helper and alignment cells; return depth one.", std::move(out),
          gain - overhead, std::move(startup)});
    }
  }

  // With no calls or returns, the return script is dead. Its exponent can
  // instead select the initial PC. For 2*10^(200+10*d), the reciprocal has
  // normalized mantissa 5 and selects 79-d. The fixed nonunit mantissa avoids
  // the different exponent carry at an exact power of ten.
  void startup_pc() {
    Index start = 0;
    while (start < code.size() && code[start].kind == MachineItemKind::Label) ++start;
    if (op(start) != 0x51 || !states.contains(start) || !once(start)) return;
    const auto& edges = flow.execution_edges.at(states.at(start));
    if (edges.size() != 1) return;
    const auto target = edges.front().target_state;
    const int pc = flow.execution_states.at(target).address - 2;
    const bool inverse = pc >= 70 && pc <= 79;
    if (!inverse && (pc < 20 || pc > 29)) return;
    if (!restored(code, flow, target, unrelated())) return;
    // Do not relocate another branch to the removed entry, even an
    // unreachable symbolic use. All other edges keep the same label identity.
    for (const auto& m : code) {
      if (m.kind != MachineItemKind::Address) continue;
      for (Index j = 0; j < start; ++j)
        if (std::get<std::string>(m.target) == code[j].name) return;
    }
    const int d = inverse ? 79 - pc : pc - 20;
    ManualStartupSequenceReport startup;
    auto& keys = startup.steps;
    keys = {"Сx", "1", "ВП"};
    for (const char c : std::to_string(2 + 10 * d)) keys.emplace_back(1, c);
    keys.insert(keys.end(), {"В↑", "2", "ВП", "9", "9", "В↑", "1", "ВП", "9", "9",
                             "×", "×"});
    if (inverse) keys.insert(keys.end(), {"F", "/"});
    keys.insert(keys.end(), {"F", ",", "С/П"});
    startup.reason = "After setup and loading the main program, charge the entry PC " +
        std::to_string(pc) + " and start directly. Do not reset the PC with В/О.";
    offer(inverse ? "long-monster-entry" : "zggog-entry",
          "Removed the entry jump: manually selected PC " + std::to_string(pc) +
          "; no return-stack access and the incoming stack is dead.",
          start, start + 2, {}, std::move(startup));
  }

public:
  Planner(const CompileResult& input, const AuthoritativePostLayoutControlFlow& graph,
          const std::vector<bool>& automatic_lift)
      : program(input), code(input.items), flow(graph), lift(automatic_lift) {}

  std::vector<HardwareRewrite> run(const CompileOptions& options) {
    for (Index id = 0; id < flow.execution_states.size(); ++id) {
      const auto& s = flow.execution_states[id];
      if (!s.return_stack.empty() || !states.emplace(s.item_index, id).second) return {};
    }
    for (const auto& [i, id] : states) {
      (void)id;
      broadcast(i);
      monotone(i);
      signed_step(i);
    }
    if (program.manual_setup_inputs.empty() && !program.manual_startup_sequence &&
        (options.output == OutputFormat::Listing || options.output == OutputFormat::All ||
         options.output == OutputFormat::Json)) {
      if (options.allow_ms) pool_ms_word();
      if (options.return_stack_script && !options.disable_return_stack_script) startup_pc();
    }
    std::stable_sort(winners.begin(), winners.end(), [](const auto& a, const auto& b) {
      if (a.saved != b.saved) return a.saved > b.saved;
      return !a.startup && b.startup;
    });
    return std::move(winners);
  }
};

} // namespace

std::vector<HardwareRewrite> hardware_representations(
    const CompileResult& program, const CompileOptions& options) {
  const auto& items = program.items;
  if (program.feature_profile != FeatureProfile::Standard ||
      options.feature_profile != FeatureProfile::Standard ||
      program.manual_startup_sequence || items.empty() || !relocatable(items)) return {};
  const auto graph = shared_post_layout_control_flow(items);
  if (!graph || !graph->proved) return {};
  auto lift = analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(
      items, *graph, 50000);
  if (!lift) return {};
  return Planner(program, *graph, *lift).run(options);
}

} // namespace mkpro::core::passes
