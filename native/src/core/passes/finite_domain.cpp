#include "mkpro/core/passes/finite_domain.hpp"

#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/passes/helpers.hpp"
#include "mkpro/core/stack_value_equivalence.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"

#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace mkpro::core::passes {
namespace {

using Rows = std::vector<std::string>;
using Constants = std::map<int, std::string>;
constexpr std::size_t max_rows = 16;
constexpr std::size_t max_window = 4;
constexpr std::array arithmetic{0x10, 0x11, 0x12, 0x13, 0x22, 0x31, 0x32, 0x23, 0x34, 0x35};

bool alu(int op) {
  return std::find(arithmetic.begin(), arithmetic.end(), op) != arithmetic.end();
}

// Deliberately use a subset of exact decimals. A rounded intermediate can
// invalidate a later identity even if the final value fits in eight digits.
bool small_decimal(const std::string& value) {
  const auto start = value.starts_with('-') ? 1U : 0U;
  const auto point = value.find('.');
  const auto whole = (point == std::string::npos ? value.size() : point) - start;
  return whole >= 1 && whole <= 4 &&
      (point == std::string::npos || (value.size() - point <= 5 &&
          value.find('.', point + 1) == std::string::npos)) &&
      value.find_first_not_of("0123456789.", start) == std::string::npos;
}

std::optional<std::string> exact(int op, const std::string& y, const std::string& x) {
  auto value = op <= 0x13 ? concrete_decimal_binary_value(op, y, x)
                          : concrete_decimal_unary_value(op, x);
  if (!value || !small_decimal(*value)) return std::nullopt;
  // Do not admit division on the strength of a rounded quotient.
  if (op == 0x13 && (x == "0" || concrete_decimal_binary_value(0x12, *value, x) != y))
    return std::nullopt;
  if (op == 0x23 && (x == "0" || concrete_decimal_binary_value(0x12, *value, x) != "1"))
    return std::nullopt;
  return value;
}

// Two open intervals, not numeric representatives. A reciprocal of a small
// integer of magnitude >= 2 is between 1/9999 and 1/2 in magnitude. Even
// rounding the last BCD digit cannot cross 0 or 1. Only operations constant
// on the interval, or those mapping it into another such interval, are safe.
enum class UnitFraction { Negative, Positive };
using Scalar = std::variant<std::string, UnitFraction>;
using Column = std::vector<Scalar>;

std::optional<Scalar> evaluate_scalar(int op, const Scalar& y, const Scalar& x) {
  if (const auto* unit = std::get_if<UnitFraction>(&x)) {
    switch (op) {
      case 0x31: return UnitFraction::Positive;
      case 0x32: return std::string(*unit == UnitFraction::Negative ? "-1" : "1");
      case 0x34: return std::string("0");
      case 0x35: return *unit;
      default: return std::nullopt;
    }
  }
  const auto* lhs = std::get_if<std::string>(&y);
  if (!lhs) return std::nullopt;
  const auto& rhs = std::get<std::string>(x);
  if (auto result = exact(op, *lhs, rhs)) return std::move(*result);
  if (op != 0x23 || !small_decimal(rhs) || rhs.find('.') != std::string::npos)
    return std::nullopt;
  const auto magnitude = rhs.substr(rhs.starts_with('-') ? 1U : 0U);
  const auto first = magnitude.find_first_not_of('0');
  if (first == std::string::npos || (first + 1 == magnitude.size() && magnitude[first] == '1'))
    return std::nullopt;
  return rhs.starts_with('-') ? UnitFraction::Negative : UnitFraction::Positive;
}

enum class Entry { Unknown, Lift, Replace, Digit };

// Nonnegative IDs are interned columns over the SAME ordered input rows.
// Negative IDs stand for distinct, unconstrained incoming words. Moving a
// symbol is legal; doing arithmetic on it is not.
struct State {
  std::array<int, 5> stack{0, -1, -2, -3, -4}; // X Y Z T X1
  Entry entry = Entry::Unknown;
  bool touches_x2 = false;
  auto operator<=>(const State&) const = default;
};

// Same lane numbering as stack_value_equality_key. X (and the entry mode)
// always agree at a replacement boundary, including before a control edge.
using Live = unsigned;
constexpr Live x_bit = 1U, x2_bit = 16U, x1_bit = 32U, all_live = 63U;

Live differences(const State& a, const State& b) {
  if (a.entry != Entry::Lift || b.entry != Entry::Lift) return all_live;
  Live mask = (a.touches_x2 || b.touches_x2) ? x2_bit : 0U;
  for (std::size_t i = 0; i < 4; ++i)
    if (a.stack[i] != b.stack[i]) mask |= 1U << i;
  if (a.stack[4] != b.stack[4]) mask |= x1_bit;
  return mask;
}

struct Sequence {
  std::vector<int> code;
  Live changed = 0;
};
struct Work {
  std::size_t limit;
  std::size_t used = 0;
  bool exhausted = false;
  bool charge(std::size_t n) {
    if (n > limit - used) exhausted = true;
    if (!exhausted) used += n;
    return !exhausted;
  }
};

// The memo never crosses an image, domain, or register assignment. Value
// equivalence alone cannot merge states with different stack/entry effects.
class Search {
  Work& work;
  std::vector<Column> columns;
  std::map<Column, int> ids;
  std::vector<bool> has_interval;
  std::map<int, int> operands;
  std::map<std::tuple<int, int, int>, std::optional<int>> memo;

  int intern(Column values) {
    const auto [it, fresh] = ids.try_emplace(values, static_cast<int>(columns.size()));
    if (fresh) {
      has_interval.push_back(std::any_of(values.begin(), values.end(), [](const Scalar& value) {
        return std::holds_alternative<UnitFraction>(value);
      }));
      columns.push_back(std::move(values));
    }
    return it->second;
  }

  int intern(const Rows& values) { return intern(Column(values.begin(), values.end())); }

  // Sharing an abstract column is useful for search, never a proof that
  // two concrete words agree. A live interval must first become a point.
  Live changed_lanes(const State& goal, const State& candidate) const {
    Live mask = differences(goal, candidate);
    for (std::size_t i = 0; i < goal.stack.size(); ++i) {
      const auto id = goal.stack[i];
      if (id >= 0 && has_interval[static_cast<std::size_t>(id)])
        mask |= i == 4 ? x1_bit : 1U << i;
    }
    return mask;
  }

  std::optional<int> evaluate(int op, int y, int x) {
    if (x < 0 || (op <= 0x13 && y < 0)) return std::nullopt;
    if (op > 0x13) y = x;
    auto [it, fresh] = memo.try_emplace({op, y, x});
    if (fresh && work.charge(columns.front().size())) {
      Column out;
      for (std::size_t i = 0; i < columns.front().size(); ++i) {
        auto result = evaluate_scalar(op, columns.at(static_cast<std::size_t>(y))[i],
                                      columns.at(static_cast<std::size_t>(x))[i]);
        if (!result) return std::nullopt;
        out.push_back(std::move(*result));
      }
      it->second = intern(std::move(out));
    }
    return it->second;
  }

  // A binary pop and a unary operation differ below X, but neither
  // depends on the arithmetic result there. Use the same transfer when
  // pruning a last step as when executing it.
  static State arithmetic_stack(State state, bool binary, int result) {
    const auto [x, y, z, t, x1] = state.stack;
    state.stack = binary ? std::array{result, z, t, t, x}
                         : std::array{result, y, z, t, x};
    state.entry = Entry::Lift;
    return state;
  }

  std::optional<State> step(State state, int op) {
    if (!work.charge(1)) return std::nullopt;
    const auto [x, y, z, t, x1] = state.stack;
    if (op == 0x0e) {
      state.stack = {x, x, y, z, x1};
      state.entry = Entry::Replace;
      state.touches_x2 = true;
    } else if (const auto it = operands.find(op); it != operands.end()) {
      if (op < 10 && state.entry != Entry::Lift && state.entry != Entry::Replace)
        return std::nullopt;
      if (op < 10 && state.entry == Entry::Replace)
        state.stack[0] = it->second;
      else
        state.stack = {it->second, x, y, z, x1};
      state.entry = op < 10 ? Entry::Digit : Entry::Lift;
      state.touches_x2 = true;
    } else if (alu(op)) {
      const auto result = evaluate(op, y, x);
      if (!result) return std::nullopt;
      state = arithmetic_stack(state, op <= 0x13, *result);
      state.touches_x2 |= opcode_by_code(op).x2_effect != X2Effect::Preserves;
    } else {
      return std::nullopt;
    }
    return state;
  }

public:
  Search(Work& meter, const Rows& input, const Constants& constants, const Rows& y = {}) : work(meter) {
    intern(input);
    if (!y.empty()) initial_y = intern(y);
    for (int i = 0; i < 10; ++i)
      operands.emplace(i, intern(Rows(input.size(), std::to_string(i))));
    for (const auto& [op, value] : constants)
      operands.emplace(op, intern(Rows(input.size(), value)));
  }

  Sequence shorter(const std::vector<int>& program, bool lift, Live live) {
    State initial;
    initial.stack[1] = initial_y;
    if (lift) initial.entry = Entry::Lift;
    State goal = initial;
    for (int op : program) {
      const auto next = step(goal, op);
      if (!next) return {};
      goal = *next;
    }
    if ((live & x2_bit) && goal.touches_x2) return {};
    // Wider input windows get a bounded search of unary compositions.
    // No operand fanout: even a long expression can depend on X alone,
    // possibly retaining an intermediate in Y for its continuation.
    const bool wide = program.size() > max_window;
    std::vector<int> alphabet;
    for (const int op : arithmetic)
      if (!wide || op > 0x13) alphabet.push_back(op);
    alphabet.push_back(0x0e);
    if (!wide)
      for (const auto& operand : operands) alphabet.push_back(operand.first);

    using Prefix = std::pair<State, std::vector<int>>;
    std::vector<Prefix> layer{{initial, {}}};
    std::set<State> seen{initial};
    const auto limit = std::min(max_window, program.size() - 1U);
    // At the last depth there is no successor search: only an ALU
    // instruction can win. Reject prefixes whose non-result lanes already
    // disagree. Among survivors an identical operand tuple has the same
    // result for every row and opcode. Its first visit either returns the
    // winner or rules out that entire tuple. Never merge interior states.
    std::set<int> final_unary;
    std::set<std::pair<int, int>> final_binary;
    for (std::size_t length = 1; length <= limit; ++length) {
      std::vector<Prefix> next;
      for (const auto& [before, code] : layer) {
        bool unary = true;
        bool binary = true;
        if (length == limit) {
          const int x = before.stack[0], y = before.stack[1];
          if (x < 0) continue;
          const auto possible = [&](bool pop) {
            return !(live & changed_lanes(goal, arithmetic_stack(before, pop, goal.stack[0])));
          };
          unary = possible(false) && final_unary.insert(x).second;
          binary = !wide && y >= 0 && possible(true) && final_binary.emplace(y, x).second;
          if (!unary && !binary) continue;
        }
        for (int op : alphabet) {
          if (length == limit) {
            if (!alu(op)) break;
            if (!(op <= 0x13 ? binary : unary)) continue;
          }
          const auto after = step(before, op);
          if (work.exhausted) return {};
          if (!after) continue;
          const auto changed = changed_lanes(goal, *after);
          if (alu(op) && !(changed & live)) {
            auto winner = code;
            winner.push_back(op);
            return {std::move(winner), changed};
          }
          if (length < limit && seen.insert(*after).second) {
            next.emplace_back(*after, code);
            next.back().second.push_back(op);
          }
        }
      }
      layer = std::move(next);
    }
    return {};
  }

private:
  int initial_y = -1;
};

// Keep executable operands as typed addresses in the published image, but
// analyze the actual bytes that can be entered as commands. With unchanged
// preloads no contraction may slide an indirect target or an absolute word.
struct Image {
  PostLayoutByteImage bytes;
  AuthoritativePostLayoutControlFlow flow;
  std::vector<bool> lift;
  int pinned_through = 0;
  std::vector<std::pair<int, int>> overlays;
};

std::optional<Image> prepare(const std::vector<MachineItem>& items,
                             bool preserve_raw_nop = false) {
  auto bytes = materialize_post_layout_byte_image(items, {.empty_return_target = 1});
  if (!bytes) return std::nullopt;
  Image image{.bytes = std::move(*bytes)};
  auto& ops = image.bytes.items;
  int pc = 0;
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto& item = items[i];
    // A byte-locked NOP can remain in the graph for a comparison proof.
    // Keep its raw flag: it is neither a candidate nor a continuation
    // through which we can propagate a stack or input fact.
    if (item.manual_interaction ||
        (item.raw && !(preserve_raw_nop && item.kind == MachineItemKind::Op &&
                       item.opcode == 0x54 && !item.formal_opcode && item.roles.empty())))
      return std::nullopt;
    if (item.kind == MachineItemKind::Label) continue;
    if (item.kind == MachineItemKind::Address) {
      if (const auto* target = std::get_if<int>(&item.target))
        image.pinned_through = std::max(image.pinned_through, *target);
      if (ops[i].kind == MachineItemKind::Op) {
        image.overlays.emplace_back(pc, ops[i].opcode);
        image.pinned_through = std::max({image.pinned_through, pc, code_to_address(ops[i].opcode)});
      }
    }
    ++pc;
  }
  image.flow = build_post_layout_control_flow(ops, image.bytes.options);
  if (!image.flow.proved) return std::nullopt;
  for (const auto& [site, targets] : image.flow.indirect_flow_targets) {
    (void)site;
    for (const auto& target : targets)
      image.pinned_through = std::max(image.pinned_through, target.address);
  }
  for (const auto& state : image.flow.execution_states)
    if (has_noncanonical_post_layout_counter(state, image.flow.address_space_model))
      return std::nullopt;
  auto lift = analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(
      ops, image.flow, 100000);
  if (!lift) return std::nullopt;
  image.lift = std::move(*lift);
  return image;
}

bool plain(const MachineItem& it) {
  return it.kind == MachineItemKind::Op && !it.raw && !it.compiler_scheduled &&
      !it.procedure_boundary && !it.manual_interaction && it.roles.empty() &&
      !it.formal_opcode && !it.indirect_memory_targets && !it.indirect_flow_targets &&
      !it.indirect_flow_formal_targets &&
      !it.logical_register_name && !it.logical_indirect_memory_targets &&
      !it.discarded_indirect_recall_value && !it.borrowed_entry_phase_selector &&
      it.semantic_call_origins.empty() && it.stop_disposition == StopDisposition::Unknown;
}

// Treat one incoming lane at a time as different. A lane can be discarded
// only if no transfer reads it and all its descendants are killed on EVERY
// labelled continuation. Unknown effects, input, traps and exits observe all.
Live live_on_edge(int op, bool lifted, PostLayoutExecutionEdgeKind edge, Live next) {
  const auto& info = opcode_by_code(op);
  const int family = op & 0xf0;
  const bool indirect = op >= 0x70 && op <= 0xee && (op & 15) != 15;
  if (info.takes_address || op == 0x52 || op == 0x54 ||
      (indirect && family != 0xb0 && family != 0xd0)) {
    if (info.conditional_x2_effect) {
      const auto effect = edge == PostLayoutExecutionEdgeKind::Fallthrough
          ? info.conditional_x2_effect->fallthrough : info.conditional_x2_effect->jump;
      if (effect == X2Effect::Affects) next &= ~x2_bit;
      else if (effect != X2Effect::Preserves) next |= x2_bit;
    }
    // Never use a call or return as an implicit kill of the entry shadow.
    return next | x_bit;
  }

  auto kind = StackValueEqualityStepKind::Plain;
  if ((op >= 0x60 && op <= 0x6e) || (indirect && family == 0xd0))
    kind = StackValueEqualityStepKind::Recall;
  else if ((op >= 0x40 && op <= 0x4e) || (indirect && family == 0xb0))
    kind = StackValueEqualityStepKind::Store;
  else if (!(op >= 0 && op <= 9 && lifted) && op != 0x0d && op != 0x0e &&
           op != 0x0f && op != 0x14 && op != 0x20 && op != 0x25 &&
           !(alu(op) && op != 0x13 && op != 0x23))
    return all_live;

  Live result = x_bit;
  for (Live lane = 2U; lane <= x1_bit; lane <<= 1U) {
    StackValueEqualityState state;
    for (std::size_t i = 0; i < 4; ++i) state.stack_equal[i] = lane != (1U << i);
    state.x1_equal = lane != x1_bit;
    state.x2_equal = lane != x2_bit;
    const auto step = op <= 9 ? transfer_decimal_digit_equality(state, false)
                             : transfer_stack_value_equality(state, op, kind);
    if (step == StackValueEqualityTransfer::Rejected ||
        (next & ~static_cast<Live>(stack_value_equality_key(state))))
      result |= lane;
  }
  return result;
}

std::vector<Live> continuation_liveness(const Image& image) {
  const auto& flow = image.flow;
  const std::size_t n = flow.execution_states.size();
  std::vector<std::vector<std::size_t>> parents(n);
  std::vector<Live> before(n, all_live);
  std::vector<bool> queued(n, true);
  std::deque<std::size_t> queue;
  for (std::size_t i = 0; i < n; ++i) {
    queue.push_back(n - 1U - i);
    for (const auto& edge : flow.execution_edges[i]) parents[edge.target_state].push_back(i);
  }
  // Greatest live fixed point: an unbroken cycle is not a witnessed kill.
  while (!queue.empty()) {
    const auto id = queue.front();
    queue.pop_front();
    queued[id] = false;
    const auto& op = image.bytes.items[flow.execution_states[id].item_index];
    if (op.raw || op.manual_interaction || op.compiler_scheduled ||
        flow.execution_edges[id].empty()) continue;
    Live live = 0;
    for (const auto& edge : flow.execution_edges[id]) {
      live |= live_on_edge(op.opcode, image.lift[id], edge.kind, before[edge.target_state]);
      if (live == all_live) break;
    }
    if (live == before[id]) continue;
    before[id] = live;
    for (const auto parent : parents[id]) {
      if (queued[parent]) continue;
      queued[parent] = true;
      queue.push_back(parent);
    }
  }
  // Keep matched return contexts distinct until the final per-site union.
  std::vector<Live> after(image.bytes.items.size());
  for (std::size_t id = 0; id < n; ++id) {
    auto& mask = after[flow.execution_states[id].item_index];
    if (flow.execution_edges[id].empty()) mask = all_live;
    for (const auto& edge : flow.execution_edges[id]) mask |= before[edge.target_state];
  }
  for (auto& mask : after) if (!mask) mask = all_live;
  return after;
}

// Project every replaced interval to one vertex. An entry, operand,
// branch or return frame in the interior cannot be transported.
struct Span {
  int start, length;
};
using Vertex = std::pair<int, std::vector<int>>;
struct Graph {
  std::set<std::pair<ExternalEntryKind, Vertex>> roots;
  std::map<Vertex, std::set<std::tuple<PostLayoutExecutionEdgeKind, Vertex,
                                       std::optional<int>>>> edges;
  bool operator==(const Graph&) const = default;
};

std::optional<Graph> contract(const AuthoritativePostLayoutControlFlow& flow,
                              const std::vector<Span>& spans) {
  const auto project = [&](int pc) {
    int delta = 0;
    for (const auto& span : spans) {
      if (pc <= span.start) break;
      if (pc < span.start + span.length) return -1;
      delta += span.length - 1;
    }
    return pc - delta;
  };
  Graph result;
  for (const auto& entry : flow.external_entries) {
    Vertex root{project(entry.entry.address), {}};
    if (root.first < 0) return std::nullopt;
    for (const auto& frame : entry.return_stack) {
      if (project(frame.address) < 0) return std::nullopt;
      root.second.push_back(project(frame.address));
    }
    result.roots.emplace(entry.kind, std::move(root));
  }
  const auto vertex = [&](std::size_t id) -> std::optional<Vertex> {
    const auto& state = flow.execution_states.at(id);
    Vertex key{project(state.address), {}};
    if (key.first < 0) return std::nullopt;
    for (const int frame : state.return_stack) {
      if (project(frame) < 0) return std::nullopt;
      key.second.push_back(project(frame));
    }
    return key;
  };
  for (std::size_t id = 0; id < flow.execution_states.size(); ++id) {
    const auto start = flow.execution_states[id].address;
    if (project(start) < 0) continue;
    const auto from = vertex(id);
    if (!from) return std::nullopt;
    auto& out = result.edges[*from];
    auto last = id;
    for (const auto& span : spans) {
      if (span.start != start) continue;
      for (int i = 1; i < span.length; ++i) {
        const auto& edges = flow.execution_edges.at(last);
        if (edges.size() != 1 || edges.front().kind != PostLayoutExecutionEdgeKind::Fallthrough)
          return std::nullopt;
        last = edges.front().target_state;
        if (flow.execution_states.at(last).address != start + i) return std::nullopt;
      }
    }
    for (const auto& edge : flow.execution_edges.at(last)) {
      const auto to = vertex(edge.target_state);
      if (!to) return std::nullopt;
      out.emplace(edge.kind, *to, edge.indirect_formal_opcode);
    }
  }
  return result;
}

struct Inputs {
  bool lift = true;
  int address = -1;
  std::vector<std::size_t> states;
};

// An exact point enclosure in *each* context is sufficient even for
// registers assigned after setup. Never take a union of guessed literals.
Constants available(const PostLayoutRegisterNumericProof& proof, const Inputs& input) {
  Constants constants;
  if (proof.exhausted || input.states.empty()) return constants;
  for (int reg = 0; reg < 15; ++reg) {
    std::optional<std::int64_t> point;
    for (const auto id : input.states) {
      const auto state = proof.values.find(id);
      if (state == proof.values.end()) { point.reset(); break; }
      const auto found = state->second.find(reg);
      if (found == state->second.end() || !found->second.ordinary ||
          !found->second.enclosure) { point.reset(); break; }
      const auto& bound = *found->second.enclosure;
      if (bound.lower != bound.upper || (point && *point != bound.lower)) {
        point.reset();
        break;
      }
      point = bound.lower;
    }
    if (!point) continue;
    const auto value = concrete_decimal_binary_value(0x13, std::to_string(*point),
        std::to_string(OrdinaryDecimalEnclosure::scale));
    if (value && small_decimal(*value)) constants.emplace(0x60 + reg, *value);
  }
  return constants;
}

Rows integers(const PostLayoutNumericRangeProof& proof, std::size_t index) {
  const auto found = proof.x_before.find(index);
  if (found == proof.x_before.end()) return {};
  const auto& [low, high, integral] = found->second;
  if (!integral || low < -9999 || high > 9999 || low > high ||
      high - low >= static_cast<std::int64_t>(max_rows)) return {};
  Rows result;
  for (auto v = low; v <= high; ++v) result.push_back(std::to_string(v));
  return result;
}

// Recover fractional images, not fractional intervals. Walk back only
// through unique, uninterrupted fallthrough predecessors. In particular
// never import a definition past a second caller or an external entry.
Rows inputs_at(const std::vector<MachineItem>& image, const std::vector<Inputs>& inputs,
               const PostLayoutNumericRangeProof& proof,
               const std::vector<std::optional<std::size_t>>& previous, std::size_t at) {
  if (auto rows = integers(proof, at); !rows.empty()) {
    // previous exists only for a unique fallthrough across ALL contexts,
    // never a target, resume or other external entry. Refine the joined
    // integer hull by the actual test; physical adjacency proves nothing.
    if (previous[at]) {
      const auto& test = image[*previous[at]];
      if (test.kind == MachineItemKind::Op && !test.raw) {
        std::erase_if(rows, [&](const std::string& value) {
          switch (test.opcode) {
            case 0x57: return value == "0";        // F x != 0
            case 0x59: return value.starts_with('-'); // F x >= 0
            case 0x5c: return !value.starts_with('-'); // F x < 0
            case 0x5e: return value != "0";        // F x = 0
            default: return false;
          }
        });
      }
    }
    return rows;
  }
  std::vector<std::pair<int, int>> path;
  for (std::size_t i = 0; i < max_window && previous[at]; ++i) {
    const auto source = *previous[at];
    const int op = image[source].opcode;
    if (!plain(image[source]) || !alu(op)) break;
    at = source;
    int digit = 0;
    if (op <= 0x13) {
      if (!previous[at]) break;
      at = *previous[at];
      digit = image[at].opcode;
      if (!plain(image[at]) || digit < 0 || digit > 9 || !inputs[at].lift) break;
    }
    path.emplace_back(op, digit);
    auto rows = integers(proof, at);
    if (rows.empty()) continue;
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
      for (auto& v : rows) {
        const auto value = exact(it->first, v, it->first <= 0x13 ? std::to_string(it->second) : v);
        if (!value) return {};
        v = *value;
      }
    }
    return rows;
  }
  return {};
}

// If a binary window also consumes an incoming Y, prove its finite
// enclosure in every caller. Cartesian rows deliberately assume no X/Y
// correlation. An omitted or overly wide Y stays an independent symbol.
Rows expand_second_operand(const PostLayoutNumericRangeProof& proof, const Inputs& entry, Rows& xs) {
  if (proof.exhausted || entry.states.empty()) return {};
  std::set<std::int64_t> values;
  for (const auto id : entry.states) {
    const auto found = proof.stack_before_state.find(id);
    if (found == proof.stack_before_state.end()) return {};
    const auto& y = found->second[1];
    if (!y.ordinary || !y.range || !y.range->integral || y.range->lower < -9999 ||
        y.range->upper > 9999 || y.range->lower > y.range->upper) return {};
    for (auto v = y.range->lower; v <= y.range->upper; ++v) {
      values.insert(v);
      if (values.size() * xs.size() > max_rows) return {};
    }
  }
  Rows product, ys;
  for (auto y : values)
    for (const auto& x : xs) {
      product.push_back(x);
      ys.push_back(std::to_string(y));
    }
  xs = std::move(product);
  return ys;
}

struct Window {
  std::size_t start, length;
};

std::vector<Window> windows(const std::vector<MachineItem>& items) {
  std::vector<Window> result;
  for (std::size_t length = 2 * max_window; length >= 2; --length) {
    for (std::size_t end = length; end < items.size(); ++end) {
      if (!alu(items[end - 1].opcode)) continue;
      const auto& first = items[end - length];
      bool eligible = true;
      for (auto i = end - length; i < end; ++i) {
        const auto& item = items[i];
        const int op = item.opcode;
        if (!plain(item) || item.procedure_name != first.procedure_name ||
            item.hidden != first.hidden || (!alu(op) &&
                !(op == 0x0e || (op >= 0 && op <= 9) || (op >= 0x60 && op <= 0x6e)))) {
          eligible = false;
          break;
        }
      }
      if (eligible) result.push_back({end - length, length});
    }
  }
  return result;
}

struct Rewrite {
  Window window;
  int address;
  Sequence sequence;
  std::size_t rows;
  bool retain_store = false;

  std::size_t saving() const { return window.length - sequence.code.size(); }
};

struct Schedule {
  std::size_t saved = 0;
  std::vector<std::size_t> chosen;
  std::set<std::size_t> excluded;
  bool operator<(const Schedule& other) const {
    if (saved != other.saved) return saved < other.saved;
    return chosen > other.chosen;
  }
};

// Weighted interval scheduling in item space, including labels. Recompute
// only when a final control or liveness certificate excludes a combination.
Schedule schedule(const std::vector<Rewrite>& choices, std::size_t size,
                  std::set<std::size_t> excluded) {
  std::vector<std::size_t> score(size + 1U), take(size, choices.size());
  auto next = choices.size();
  for (std::size_t at = size; at-- > 0;) {
    score[at] = score[at + 1U];
    while (next && choices[next - 1U].window.start == at) {
      const auto id = --next;
      if (excluded.contains(id)) continue;
      const auto& choice = choices[id];
      const auto value = choice.saving() + score[at + choice.window.length];
      if (value >= score[at]) {
        score[at] = value;
        take[at] = id;
      }
    }
  }
  Schedule result{.saved = score.front(), .excluded = std::move(excluded)};
  for (std::size_t i = 0; i < size;) {
    if (take[i] == choices.size()) { ++i; continue; }
    result.chosen.push_back(take[i]);
    i += choices[take[i]].window.length;
  }
  return result;
}

std::optional<FiniteDomainProposal> compose(const std::vector<MachineItem>& image,
    const Image& original, const std::vector<Rewrite>& choices, const Schedule& plan) {
  FiniteDomainProposal proposal{.saved = plan.saved};
  std::vector<Span> before, after;
  std::vector<std::pair<std::size_t, Live>> exits;
  std::size_t cursor = 0;
  int removed = 0;
  auto& candidate = proposal.items;
  candidate.reserve(image.size() - plan.saved);
  for (const auto id : plan.chosen) {
    const auto& edit = choices[id];
    const auto [start, length] = edit.window;
    while (cursor < start) candidate.push_back(image[cursor++]);
    before.push_back({edit.address, static_cast<int>(length)});
    after.push_back({edit.address - removed, static_cast<int>(edit.sequence.code.size())});
    if (edit.retain_store) {
      candidate.push_back(image[start + length - 1U]);
    } else {
      for (const int op : edit.sequence.code) {
        auto inst = MachineItem::op(op, opcode_by_code(op).name);
        inst.procedure_name = image[start].procedure_name;
        inst.hidden = image[start].hidden;
        inst.source_line = image[start].source_line;
        inst.comment = "finite-domain arithmetic";
        candidate.push_back(std::move(inst));
      }
    }
    exits.emplace_back(candidate.size() - 1U, edit.sequence.changed);
    removed += static_cast<int>(edit.saving());
    cursor = start + length;
    proposal.rows = std::max(proposal.rows, edit.rows);
    if (!proposal.reason.empty()) proposal.reason += "; ";
    proposal.reason += "At " + format_address(edit.address) + ", ";
    if (edit.retain_store)
      proposal.reason += "forwarded the unique incoming word to the store";
    else
      proposal.reason += std::to_string(length) + " -> " +
          std::to_string(edit.sequence.code.size()) + " cells over " +
          std::to_string(edit.rows) + " exhaustive decimal rows";
  }
  while (cursor < image.size()) candidate.push_back(image[cursor++]);
  const auto contracted = contract(original.flow, before);
  if (!contracted) return std::nullopt;
  const auto delivered = prepare(candidate);
  if (!delivered || delivered->overlays != original.overlays ||
      contract(delivered->flow, after) != contracted) return std::nullopt;

  // A second rewrite may remove the very kill used to admit the first.
  // Discharge every outstanding difference against the DELIVERED suffix,
  // not against independently shortened copies of the original program.
  const auto live = continuation_liveness(*delivered);
  for (const auto& [last, changed] : exits)
    if (live[last] & changed) return std::nullopt;
  proposal.reason += "; live stack, entry, X2 and return-context graph proved.";
  return proposal;
}

std::optional<FiniteDomainProposal> select_schedule(
    const std::vector<MachineItem>& image, const Image& original, std::vector<Rewrite>& choices) {
  std::stable_sort(choices.begin(), choices.end(), [](const auto& a, const auto& b) {
    return a.window.start < b.window.start;
  });
  std::priority_queue<Schedule> pending;
  pending.push(schedule(choices, image.size(), {}));
  std::set<std::set<std::size_t>> visited;
  std::set<std::vector<std::size_t>> attempted;
  // Every alternative to a failed optimum omits at least one of its edits.
  // Bound the exclusion search independently of scalar synthesis, preserving
  // a standalone fallback even on a highly connected graph.
  constexpr std::size_t max_schedules = 32;
  while (!pending.empty() && attempted.size() < max_schedules) {
    auto plan = pending.top();
    pending.pop();
    if (attempted.insert(plan.chosen).second)
      if (auto result = compose(image, original, choices, plan)) return result;
    for (auto id : plan.chosen) {
      if (visited.size() >= max_schedules * 4U) break;
      auto skip = plan.excluded;
      skip.insert(id);
      if (!visited.insert(skip).second) continue;
      auto next = schedule(choices, image.size(), std::move(skip));
      if (next.saved) pending.push(std::move(next));
    }
  }
  const auto best = std::max_element(choices.begin(), choices.end(),
      [](const auto& a, const auto& b) { return a.saving() < b.saving(); });
  if (best == choices.end()) return std::nullopt;
  return compose(image, original, choices, {.saved = best->saving(),
      .chosen = {static_cast<std::size_t>(best - choices.begin())}});
}

// A word is either a canonical one-digit number, another ordinary
// magnitude, or an opaque representation. A comparison alone cannot turn
// an arbitrary input word (including a noncanonical zero) into a literal.
using Words = unsigned;
constexpr Words digit_word(int n) { return 1U << n; }
constexpr Words negative_word = 1U << 10;
constexpr Words larger_word = 1U << 11;
constexpr Words opaque_word = larger_word << 1;
constexpr Words numeric_words = opaque_word - 1U;

Words transfer_words(const MachineItem& item, Words in, bool lift,
                     PostLayoutExecutionEdgeKind edge) {
  if (item.kind != MachineItemKind::Op || item.raw || item.manual_interaction ||
      item.compiler_scheduled || item.formal_opcode) return opaque_word;
  const auto op = item.opcode;
  if (op == 0x32) return negative_word | digit_word(0) | digit_word(1);
  if (op == 0x11) return numeric_words;
  if (op >= 0 && op <= 9 && lift) return digit_word(op);
  if ((op >= 0x40 && op <= 0x4e) || (op >= 0x51 && op <= 0x54)) return in;

  // Direct tests fall through on true. Filter only normalized words,
  // transporting opaque inputs along both continuations.
  if (edge != PostLayoutExecutionEdgeKind::DirectTarget &&
      edge != PostLayoutExecutionEdgeKind::Fallthrough) return opaque_word;
  Words yes;
  switch (op) {
    case 0x57: yes = numeric_words ^ digit_word(0); break;
    case 0x5e: yes = digit_word(0); break;
    case 0x59: yes = numeric_words ^ negative_word; break;
    case 0x5c: yes = negative_word; break;
    default: return opaque_word;
  }
  return in & (opaque_word | (edge == PostLayoutExecutionEdgeKind::Fallthrough
      ? yes : numeric_words ^ yes));
}

// Keep call strings distinct until the final per-instruction union. A
// backedge can only add words; no conclusion is used before convergence.
std::vector<Words> incoming_words(const Image& image) {
  const auto& graph = image.flow;
  const auto& ops = image.bytes.items;
  std::vector<Words> before(graph.execution_states.size()), at(ops.size());
  std::vector<bool> external(ops.size()), queued(before.size());
  std::deque<std::size_t> pending;
  for (const auto& entry : graph.external_entries) external[entry.entry.item_index] = true;
  const auto merge = [&](std::size_t id, Words additions) {
    if (!(additions & ~before[id])) return;
    before[id] |= additions;
    if (!queued[id]) pending.push_back(id);
    queued[id] = true;
  };
  for (std::size_t id = 0; id < before.size(); ++id)
    if (id == 0 || external[graph.execution_states[id].item_index]) merge(id, opaque_word);
  while (!pending.empty()) {
    const auto id = pending.front();
    pending.pop_front();
    queued[id] = false;
    const auto i = graph.execution_states[id].item_index;
    at[i] |= before[id];
    for (const auto& edge : graph.execution_edges[id])
      merge(edge.target_state, transfer_words(ops[i], before[id], image.lift[id], edge.kind));
  }
  return at;
}

std::vector<MachineItem> with_memory_aliases(const std::vector<MachineItem>& items) {
  auto image = items;
  for (auto& item : image) {
    if (item.kind != MachineItemKind::Op || item.indirect_memory_targets) continue;
    if ((item.opcode >= 0xd0 && item.opcode <= 0xde) ||
        (item.opcode >= 0xb0 && item.opcode <= 0xbe)) {
      // An unknown store may clobber any home, just as a read can see any
      // home. Never infer control targets this way or edit the incumbent.
      item.indirect_memory_targets.emplace();
      for (int reg = 0; reg < 15; ++reg) item.indirect_memory_targets->push_back(reg);
    }
  }
  return image;
}

// Recover a small positive integer at one matched execution point. This
// complements the normal range proof for non-deterministic producers: keep
// the identity of a duplicated value through the stack, not just its hull.
// A join, a fresh entry or an unmodelled effect loses all earlier facts.
bool positive_lattice_suffix(const Image& image, std::size_t id,
                             const std::vector<std::size_t>& predecessor) {
  const auto& flow = image.flow;
  std::vector<std::size_t> path;
  for (auto prev = predecessor[id]; prev < predecessor.size() && path.size() < 64U;
       prev = predecessor[prev])
    path.push_back(prev);
  struct Bound {
    int lo = 0, hi = 0;
    bool integral = false;
    std::size_t producer = 0, fractional_of = 0;
  };
  using Slot = std::optional<Bound>;
  std::array<Slot, 4> lanes{};
  std::size_t serial = 0;
  bool after_random = false;
  for (auto it = path.rbegin(); it != path.rend(); ++it) {
    const auto at = flow.execution_states[*it].item_index;
    const auto& m = image.bytes.items[at];
    const int op = m.opcode;
    ++serial;
    // The global lift proof is conservative for K random. The very
    // next digit does lift its fraction (also with a pending entry).
    // Only the immediate successor on this unique path can use that fact.
    const bool fresh_digit = after_random || image.lift[*it];
    after_random = false;
    if (m.kind != MachineItemKind::Op || m.raw || m.manual_interaction || m.formal_opcode) {
      lanes = {};
    } else if (op == 0x3b) {
      // K random returns an ordinary fraction. Ignore all older lanes.
      lanes = {};
      lanes[0] = Bound{0, 1, false, serial};
      after_random = true;
    } else if (op >= 0 && op <= 9 && fresh_digit) {
      lanes = {Bound{op, op, true, serial}, lanes[0], lanes[1], lanes[2]};
    } else if (op == 0x0e) {
      lanes = {lanes[0], lanes[0], lanes[1], lanes[2]};
    } else if (op == 0x14) {
      std::swap(lanes[0], lanes[1]);
    } else if (op == 0x25) {
      std::rotate(lanes.begin(), lanes.begin() + 1, lanes.end());
    } else if (op == 0x35 && lanes[0]) {
      lanes[0] = Bound{0, 1, false, serial, lanes[0]->producer};
    } else if (op == 0x34 && lanes[0]) {
      lanes[0] = Bound{lanes[0]->lo, lanes[0]->hi, true, serial};
    } else if (op >= 0x10 && op <= 0x12) {
      const auto x = lanes[0], y = lanes[1];
      lanes = {std::nullopt, lanes[2], lanes[3], lanes[3]};
      if (!x || !y) continue;
      if (op == 0x11 && x->fractional_of == y->producer) {
        lanes[0] = Bound{y->lo, y->hi, true, serial};
        continue;
      }
      const auto calc = [&](int a, int b) {
        return op == 0x10 ? a + b : op == 0x11 ? a - b : a * b;
      };
      const int lo = calc(y->lo, op == 0x11 ? x->hi : x->lo);
      const int hi = calc(y->hi, op == 0x11 ? x->lo : x->hi);
      if (lo >= 0 && hi <= 99)
        lanes[0] = Bound{lo, hi, x->integral && y->integral, serial};
    } else if (!((op >= 0x40 && op <= 0x4e) || (op >= 0x51 && op <= 0x54))) {
      lanes = {};
    }
  }
  return lanes[0] && lanes[0]->integral && lanes[0]->lo >= 1 && lanes[0]->hi <= 99;
}

// A changed comparison is not a changed numeric result for the rest
// of the program. Follow each actual outgoing edge with its return stack.
// The only equal-result edge claimed here is lg(1) == 1-1 == 0, with
// old X saved as 1 in X1 in both executions.
bool comparison_killed(const Image& image, std::size_t test,
                       const std::set<int>& nonzero_divisors) {
  const auto& graph = image.flow;
  const auto& ops = image.bytes.items;
  const auto condition = ops[test].opcode;
  bool reached = false;
  for (std::size_t id = 0; id < graph.execution_states.size(); ++id) {
    if (graph.execution_states[id].item_index != test) continue;
    reached = true;
    if (graph.execution_edges[id].empty()) return false;
    for (const auto& edge : graph.execution_edges[id]) {
      const bool fall = edge.kind == PostLayoutExecutionEdgeKind::Fallthrough;
      const bool zero = (condition == 0x57 && !fall) || (condition == 0x5e && fall);
      StackValueEqualityState state{.stack_equal = {zero, true, true, false},
                                    .x2_equal = false, .x1_equal = zero};
      auto next = edge.target_state;
      int previous = -1;
      for (std::size_t n = 0; ; ++n) {
        if (n == 64U) return false;
        const auto& step = graph.execution_states[next];
        const auto& m = ops.at(step.item_index);
        const int op = m.opcode;
        if (m.kind != MachineItemKind::Op || m.raw || m.formal_opcode ||
            m.manual_interaction || m.compiler_scheduled) return false;
        auto transfer = StackValueEqualityTransfer::Continue;
        if (op >= 0 && op <= 9 && image.lift[next]) {
          transfer = transfer_decimal_digit_equality(state, false);
        } else if (op == 0x51 || op == 0x53 || op == 0x54 ||
                   (op == 0x52 && !step.return_stack.empty())) {
          state.x2_equal = false;
        } else {
          auto kind = StackValueEqualityStepKind::Plain;
          if ((op >= 0x60 && op <= 0x6e) || (op >= 0xd0 && op <= 0xde))
            kind = StackValueEqualityStepKind::Recall;
          else if (op >= 0x40 && op <= 0x4e) kind = StackValueEqualityStepKind::Store;
          else if (op != 0x10 && op != 0x11 && op != 0x12 && op != 0x14 &&
                   op != 0x0e && op != 0x25 && op != 0x31 && op != 0x32 &&
                   op != 0x34 && op != 0x35 &&
                   !(op == 0x13 && nonzero_divisors.contains(previous))) return false;
          transfer = transfer_stack_value_equality(state, op, kind);
        }
        if (transfer == StackValueEqualityTransfer::Rejected) return false;
        if (transfer == StackValueEqualityTransfer::Converged) break;
        if (graph.execution_edges[next].size() != 1U) return false;
        previous = op;
        next = graph.execution_edges[next].front().target_state;
      }
    }
  }
  return reached;
}

// Only immutable, ordinary high registers qualify. A control selector
// above R6 is stable, but any possible indirect store is still a write.
std::set<int> constant_divisors(const Image& image, const std::vector<PreloadReport>& preloads) {
  std::set<int> result;
  for (int reg = 7; reg < 15; ++reg) {
    const std::string name(1, "0123456789abcde"[reg]);
    const PreloadReport* source = nullptr;
    for (const auto& p : preloads) {
      if (p.register_name != name) continue;
      if (source) { source = nullptr; break; }
      source = &p;
    }
    if (!source || source->setup_expression || source->setup_target_name || !source->setup_input_values.empty() ||
        source->value.empty() || source->value.size() > 8U || source->value.front() == '0' ||
        source->value.find_first_not_of("0123456789") != std::string::npos) continue;
    result.insert(reg + 0x60);
  }
  for (const auto& m : image.bytes.items) {
    if (m.kind != MachineItemKind::Op) continue;
    if (m.opcode >= 0x47 && m.opcode <= 0x4e) result.erase(m.opcode + 0x20);
    if ((m.opcode & 0xf0) == 0xb0 || m.opcode == 0x4f) return {};
  }
  return result;
}

} // namespace

FiniteDomainProposal finite_monotone_tests(
    const std::vector<MachineItem>& items, const std::vector<PreloadReport>& preloads) {
  std::vector<std::size_t> sites;
  for (std::size_t at = 0; at + 2U < items.size(); ++at) {
    const int op = items[at + 2U].opcode;
    if (items[at].opcode == 1 && items[at + 1U].opcode == 0x11 &&
        (op == 0x57 || op == 0x5e || op == 0x59 || op == 0x5c) &&
        plain(items[at]) && plain(items[at + 1U]) && plain(items[at + 2U]) &&
        items[at].procedure_name == items[at + 1U].procedure_name &&
        items[at].hidden == items[at + 1U].hidden) sites.push_back(at);
  }
  if (sites.empty()) return {};
  const auto input = with_memory_aliases(items);
  const auto original = prepare(input, true);
  if (!original) return {};
  const auto& flow = original->flow;
  const auto count = flow.execution_states.size();
  std::vector<std::size_t> predecessor(count, count);
  std::set<std::size_t> external;
  for (const auto& entry : flow.external_entries) external.insert(entry.entry.item_index);
  for (std::size_t id = 0; id < count; ++id) {
    for (const auto& edge : flow.execution_edges[id]) {
      auto& slot = predecessor[edge.target_state];
      const auto target = flow.execution_states[edge.target_state].item_index;
      slot = slot != count || external.contains(target) ||
             edge.kind == PostLayoutExecutionEdgeKind::Resume ? count + 1U : id;
    }
  }
  const auto divisors = constant_divisors(*original, preloads);
  std::optional<PostLayoutNumericRangeProof> ranges;
  std::vector<Span> old_spans, new_spans;
  std::vector<std::size_t> tests;
  auto code = input;
  for (const auto at : sites) {
    if (!comparison_killed(*original, at + 2U, divisors)) continue;
    int address = -1;
    bool safe = true;
    for (std::size_t id = 0; id < count; ++id) {
      const auto& state = flow.execution_states[id];
      if (state.item_index != at) continue;
      address = state.address;
      if (!original->lift[id] || address < original->pinned_through) { safe = false; break; }
      if (positive_lattice_suffix(*original, id, predecessor)) continue;
      if (!ranges)
        ranges = prove_post_layout_numeric_ranges(original->bytes.items, flow, original->lift,
            sites, &preloads, 50000, NumericRangeInputPolicy::ValidatedRegisterTransport);
      const auto value = ranges->x_before.find(at);
      if (ranges->exhausted || value == ranges->x_before.end() || !value->second.integral ||
          value->second.lower < 1 || value->second.upper > 99) { safe = false; break; }
    }
    if (!safe || address < 0) continue;
    const auto position = at - tests.size();
    old_spans.push_back({address, 2});
    new_spans.push_back({address - static_cast<int>(tests.size()), 1});
    auto& inst = code[position];
    inst.opcode = 0x17;
    inst.mnemonic = opcode_by_code(inst.opcode).name;
    inst.comment = "positive comparison at one";
    code.erase(code.begin() + static_cast<std::ptrdiff_t>(position + 1U));
    tests.push_back(position + 1U);
  }
  if (tests.empty()) return {};
  const auto before = contract(flow, old_spans);
  const auto after = prepare(code, true);
  if (!before || !after || original->overlays != after->overlays ||
      contract(after->flow, new_spans) != before) return {};
  for (const auto test : tests)
    if (!comparison_killed(*after, test, divisors)) return {};
  return {.items = std::move(code), .saved = tests.size(),
          .reason = "Proved the partition at one in every call context; both "
                    "continuations converge on the final graph."};
}

FiniteDomainProposal finite_predicate_stores(const std::vector<MachineItem>& items) {
  std::vector<std::size_t> sites;
  for (std::size_t i = 1; i + 1U < items.size(); ++i) {
    const auto& load = items[i];
    const auto& store = items[i + 1U];
    if (load.opcode >= 0 && load.opcode <= 9 && store.opcode >= 0x40 &&
        store.opcode <= 0x4e && plain(load) && plain(store) &&
        load.procedure_name == store.procedure_name && load.hidden == store.hidden)
      sites.push_back(i);
  }
  if (sites.empty()) return {};
  const auto image = with_memory_aliases(items);
  const auto original = prepare(image);
  if (!original) return {};
  const auto words = incoming_words(*original);
  const auto live = continuation_liveness(*original);
  struct Site {
    int address = -1;
    bool lift = true;
  };
  std::vector<Site> inputs(items.size());
  for (std::size_t id = 0; id < original->flow.execution_states.size(); ++id) {
    const auto& state = original->flow.execution_states[id];
    auto& input = inputs[state.item_index];
    input.address = state.address;
    input.lift &= original->lift[id];
  }
  std::vector<Rewrite> choices;
  // A direct store closes digit entry. Only its X and destination are
  // proved equal here; every other lane must die in the final graph.
  constexpr auto displaced = all_live ^ x_bit;
  for (const auto at : sites) {
    const auto& input = inputs[at];
    if (!input.lift || input.address < std::max(1, original->pinned_through) ||
        words[at] != digit_word(items[at].opcode) || (live[at + 1U] & displaced)) continue;
    choices.push_back({{at, 2}, input.address, {{items[at + 1U].opcode}, displaced}, 1, true});
  }
  if (!choices.empty())
    if (auto result = select_schedule(image, *original, choices)) return std::move(*result);
  return {};
}

FiniteDomainProposal finite_domain_superoptimizer(
    const std::vector<MachineItem>& items, const std::vector<PreloadReport>& preloads,
    std::size_t budget) {
  const auto candidates = windows(items);
  if (candidates.empty()) return {.reason = "No eligible arithmetic window."};
  auto image = with_memory_aliases(items);
  const auto original = prepare(image);
  if (!original) return {.reason = "No closed control graph for arithmetic relocation."};
  const auto* graph = &original->flow;
  const auto& ops = original->bytes.items;
  const auto& lift = original->lift;
  const auto live = continuation_liveness(*original);

  std::vector<Inputs> inputs(items.size());
  std::vector<std::set<std::size_t>> incoming(items.size());
  std::vector<bool> boundary(items.size());
  for (const auto& entry : graph->external_entries) boundary.at(entry.entry.item_index) = true;
  for (std::size_t id = 0; id < graph->execution_states.size(); ++id) {
    const auto& state = graph->execution_states[id];
    auto& entry = inputs.at(state.item_index);
    entry.address = state.address;
    entry.lift &= lift.at(id);
    entry.states.push_back(id);
    for (const auto& edge : graph->execution_edges.at(id)) {
      const auto to = graph->execution_states.at(edge.target_state).item_index;
      if (edge.kind != PostLayoutExecutionEdgeKind::Fallthrough) boundary.at(to) = true;
      incoming.at(to).insert(state.item_index);
    }
  }
  std::vector<std::optional<std::size_t>> previous(items.size());
  std::vector<std::size_t> queries;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (!boundary[i] && incoming[i].size() == 1) previous[i] = *incoming[i].begin();
    if (!inputs[i].states.empty() && plain(image[i])) queries.push_back(i);
  }
  constexpr auto policy = NumericRangeInputPolicy::ValidatedRegisterTransport;
  const auto ranges = prove_post_layout_numeric_ranges(
      ops, *graph, lift, queries, &preloads, 100000, policy);
  if (ranges.exhausted)
    return {.reason = "Numeric proof budget exhausted; kept original.", .exhausted = true};

  std::map<std::size_t, Rows> domains;
  std::map<std::size_t, std::vector<int>> requests;
  for (const auto& window : candidates) {
    const auto at = window.start;
    if (inputs[at].address < std::max(1, original->pinned_through) || domains.contains(at)) continue;
    auto rows = inputs_at(image, inputs, ranges, previous, at);
    if (rows.empty()) continue;
    domains.emplace(at, std::move(rows));
    for (int r = 0; r < 15; ++r) requests[at].push_back(r);
  }
  if (domains.empty()) return {.reason = "No exhaustive small decimal input domain."};
  const auto memory = prove_post_layout_register_numeric_values(
      ops, *graph, lift, requests, &preloads, 100000, policy);
  if (memory.exhausted)
    return {.reason = "Register proof budget exhausted; kept original.", .exhausted = true};

  Work work{budget};
  std::vector<Rewrite> choices;
  std::map<std::size_t, Search> searches;
  std::optional<PostLayoutNumericRangeProof> stack;
  for (const auto& window : candidates) {
    const auto [start, length] = window;
    if (!domains.contains(start)) continue;
    const auto mask = live[start + length - 1U];
    std::vector<int> code;
    for (std::size_t i = start; i < start + length; ++i) code.push_back(items[i].opcode);
    if ((mask & x2_bit) && std::any_of(code.begin(), code.end(), [](int op) {
          return opcode_by_code(op).x2_effect != X2Effect::Preserves;
        })) continue;

    if (!searches.contains(start)) {
      auto xs = domains.at(start);
      Rows ys;
      if (alu(code.front()) && code.front() <= 0x13) {
        if (!stack)
          stack = prove_post_layout_stack_numeric_values(
              ops, *graph, lift, queries, &preloads, 100000, policy);
        if (stack->exhausted)
          return {.work = work.used, .reason = "Stack proof budget exhausted; kept original.",
                  .alternatives = choices.size(), .exhausted = true};
        ys = expand_second_operand(*stack, inputs[start], xs);
      }
      domains.at(start) = xs;
      searches.try_emplace(start, work, xs, available(memory, inputs[start]), ys);
    }
    auto sequence = searches.at(start).shorter(code, inputs[start].lift, mask);
    // The limit applies to the whole search, not to each window. Publishing
    // an earlier hit would make the result depend on the enumeration prefix.
    if (work.exhausted)
      return {.work = work.used, .reason = "Arithmetic search budget exhausted; kept original.",
              .alternatives = choices.size(), .exhausted = true};
    if (sequence.code.empty()) continue;
    choices.push_back({window, inputs[start].address, std::move(sequence), domains.at(start).size()});
  }
  if (!choices.empty()) {
    if (auto result = select_schedule(image, *original, choices)) {
      result->work = work.used;
      result->alternatives = choices.size();
      return std::move(*result);
    }
  }
  return {.work = work.used, .reason = choices.empty()
      ? "No shorter sequence with the same live effects."
      : "No combination preserved the final graph, address overlays and live effects.",
      .alternatives = choices.size()};
}

} // namespace mkpro::core::passes
