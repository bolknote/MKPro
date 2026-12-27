#include "mkpro/core/passes/finite_domain.hpp"

#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/passes/helpers.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"

#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace mkpro::core::passes {
namespace {

using Rows = std::vector<std::string>;
using Constants = std::map<int, std::string>;
constexpr std::size_t max_rows = 16;
constexpr std::size_t max_window = 4;
constexpr std::array arithmetic{0x10, 0x11, 0x12, 0x13, 0x22, 0x31, 0x32};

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
  return value;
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

struct Live {
  bool t = true;
  bool x1 = true;
  bool x2 = true;
};

bool agrees(const State& a, const State& b, Live live) {
  return a.entry == b.entry && a.entry == Entry::Lift &&
      std::equal(a.stack.begin(), a.stack.begin() + 3, b.stack.begin()) &&
      (!live.t || a.stack[3] == b.stack[3]) &&
      (!live.x1 || a.stack[4] == b.stack[4]) &&
      (!live.x2 || (!a.touches_x2 && !b.touches_x2));
}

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
  std::vector<Rows> columns;
  std::map<Rows, int> ids;
  std::map<int, int> operands;
  std::map<std::tuple<int, int, int>, std::optional<int>> memo;

  int intern(Rows values) {
    const auto [it, fresh] = ids.try_emplace(values, static_cast<int>(columns.size()));
    if (fresh) columns.push_back(std::move(values));
    return it->second;
  }

  std::optional<int> evaluate(int op, int y, int x) {
    if (x < 0 || (op <= 0x13 && y < 0)) return std::nullopt;
    if (op > 0x13) y = x;
    auto [it, fresh] = memo.try_emplace({op, y, x});
    if (fresh && work.charge(columns.front().size())) {
      Rows out;
      for (std::size_t i = 0; i < columns.front().size(); ++i) {
        auto result = exact(op, columns.at(static_cast<std::size_t>(y))[i],
                            columns.at(static_cast<std::size_t>(x))[i]);
        if (!result) return std::nullopt;
        out.push_back(std::move(*result));
      }
      it->second = intern(std::move(out));
    }
    return it->second;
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
      state.stack = op <= 0x13 ? std::array{*result, z, t, t, x}
                               : std::array{*result, y, z, t, x};
      state.entry = Entry::Lift;
      state.touches_x2 |= opcode_by_code(op).x2_effect != X2Effect::Preserves;
    } else {
      return std::nullopt;
    }
    return state;
  }

public:
  Search(Work& meter, const Rows& input, const Constants& constants) : work(meter) {
    intern(input);
    for (int i = 0; i < 10; ++i)
      operands.emplace(i, intern(Rows(input.size(), std::to_string(i))));
    for (const auto& [op, value] : constants)
      operands.emplace(op, intern(Rows(input.size(), value)));
  }

  std::vector<int> shorter(const std::vector<int>& program, bool lift, Live live) {
    State initial;
    if (lift) initial.entry = Entry::Lift;
    State goal = initial;
    for (int op : program) {
      const auto next = step(goal, op);
      if (!next) return {};
      goal = *next;
    }
    if (live.x2 && goal.touches_x2) return {};
    std::vector<int> alphabet(arithmetic.begin(), arithmetic.end());
    alphabet.push_back(0x0e);
    for (const auto& operand : operands) alphabet.push_back(operand.first);

    using Prefix = std::pair<State, std::vector<int>>;
    std::vector<Prefix> layer{{initial, {}}};
    std::set<State> seen{initial};
    for (std::size_t length = 1; length < program.size(); ++length) {
      std::vector<Prefix> next;
      for (const auto& [before, code] : layer) {
        for (int op : alphabet) {
          if (length + 1 == program.size() && !alu(op)) break;
          const auto after = step(before, op);
          if (work.exhausted) return {};
          if (!after) continue;
          if (alu(op) && agrees(goal, *after, live)) {
            auto winner = code;
            winner.push_back(op);
            return winner;
          }
          if (length + 1 < program.size() && seen.insert(*after).second) {
            next.emplace_back(*after, code);
            next.back().second.push_back(op);
          }
        }
      }
      layer = std::move(next);
    }
    return {};
  }
};

// No relinking of computed addresses, phase-dependent entries, or overlays.
// For a pure indirect read with no selector facts the whole stock register
// file is a sound alias set. Publish this same set with a proved rewrite;
// never add speculative facts to the incumbent.
std::optional<AuthoritativePostLayoutControlFlow> ordinary_flow(
    std::vector<MachineItem>& image) {
  if (image.empty() || has_executable_address_words(image)) return std::nullopt;
  for (auto& item : image) {
    if (item.raw || item.manual_interaction || item.formal_opcode ||
        item.indirect_flow_targets || item.indirect_flow_formal_targets)
      return std::nullopt;
    if (item.kind == MachineItemKind::Address && !std::holds_alternative<std::string>(item.target))
      return std::nullopt;
    if (item.kind != MachineItemKind::Op) continue;
    if (item.opcode >= 0x70 && (item.opcode < 0xd0 || item.opcode > 0xde))
      return std::nullopt;
    if (item.opcode >= 0xd0 && !item.indirect_memory_targets) {
      item.indirect_memory_targets.emplace();
      for (int i = 0; i < 15; ++i) item.indirect_memory_targets->push_back(i);
    }
  }
  auto graph = build_post_layout_control_flow(image, {.empty_return_target = 1});
  if (!graph.proved) return std::nullopt;
  for (const auto& state : graph.execution_states)
    if (has_noncanonical_post_layout_counter(state, graph.address_space_model))
      return std::nullopt;
  return graph;
}

bool plain(const MachineItem& it) {
  return it.kind == MachineItemKind::Op && !it.raw && !it.compiler_scheduled &&
      !it.procedure_boundary && !it.manual_interaction && it.roles.empty() &&
      !it.formal_opcode && !it.indirect_memory_targets && !it.indirect_flow_targets &&
      !it.logical_register_name && !it.logical_indirect_memory_targets &&
      !it.discarded_indirect_recall_value && !it.borrowed_entry_phase_selector &&
      it.semantic_call_origins.empty() && it.stop_disposition == StopDisposition::Unknown;
}

// Only count definite kills in an uninterrupted prefix of the continuation.
// K[x] preserves X2; a following VP, F Bx, stop, label or unknown instruction
// ends the proof, not the lifetime. All other stack words must match exactly.
Live continuation(const std::vector<MachineItem>& image, std::size_t next) {
  Live live;
  for (; next < image.size() && plain(image[next]); ++next) {
    const int op = image[next].opcode;
    if (op == 0x0e || (op >= 0x60 && op <= 0x6e)) {
      live.t = false;
      live.x2 = false;
      if (op != 0x0e) break;
    } else if (op == 0x22 || op == 0x31 || op == 0x32 || op == 0x34 || op == 0x35) {
      live.x1 = false;
      if (opcode_by_code(op).x2_effect == X2Effect::Affects) live.x2 = false;
    } else {
      break;
    }
  }
  return live;
}


// Compare the complete labelled control graphs modulo a single pure,
// straight-line block. The return stack is part of each vertex. A resume,
// call frame or branch into a removed instruction has no projection.
using Vertex = std::pair<int, std::vector<int>>;
using Graph = std::map<Vertex, std::set<std::pair<PostLayoutExecutionEdgeKind, Vertex>>>;

std::optional<Graph> contract(const AuthoritativePostLayoutControlFlow& flow,
                              int start, int length) {
  const auto project = [=](int pc) {
    if (pc <= start) return pc;
    return pc < start + length ? -1 : pc - length + 1;
  };
  if (start < 1) return std::nullopt;
  for (const auto& entry : flow.external_entries)
    if (project(entry.entry.address) < 0) return std::nullopt;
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
  Graph result;
  for (std::size_t id = 0; id < flow.execution_states.size(); ++id) {
    if (project(flow.execution_states[id].address) < 0) continue;
    const auto from = vertex(id);
    if (!from) return std::nullopt;
    auto& out = result[*from];
    auto last = id;
    if (from->first == start) {
      for (int i = 1; i < length; ++i) {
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
      out.emplace(edge.kind, *to);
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
  if (auto rows = integers(proof, at); !rows.empty()) return rows;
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

struct Window {
  std::size_t start, length;
  Live live;
};

std::vector<Window> windows(const std::vector<MachineItem>& items) {
  std::vector<Window> result;
  for (std::size_t length = max_window; length >= 2; --length) {
    for (std::size_t end = length; end < items.size(); ++end) {
      if (!alu(items[end - 1].opcode)) continue;
      const Live live = continuation(items, end);
      const auto& first = items[end - length];
      bool eligible = true;
      for (auto i = end - length; i < end; ++i) {
        const auto& item = items[i];
        const int op = item.opcode;
        if (!plain(item) || item.procedure_name != first.procedure_name ||
            item.hidden != first.hidden || (!alu(op) &&
                !(op == 0x0e || (op >= 0 && op <= 9) || (op >= 0x60 && op <= 0x6e))) ||
            (live.x2 && opcode_by_code(op).x2_effect != X2Effect::Preserves)) {
          eligible = false;
          break;
        }
      }
      if (eligible) result.push_back({end - length, length, live});
    }
  }
  return result;
}

} // namespace

FiniteDomainProposal finite_domain_superoptimizer(
    const std::vector<MachineItem>& items, const std::vector<PreloadReport>& preloads,
    std::size_t budget) {
  const auto candidates = windows(items);
  if (candidates.empty()) return {};
  auto image = items;
  const auto graph = ordinary_flow(image);
  if (!graph) return {.reason = "No closed direct-control graph for arithmetic relocation."};
  const auto lift = analyze_post_layout_automatic_entry_lift(image, *graph);
  if (!lift) return {.reason = "Unproved arithmetic entry mode."};

  std::vector<Inputs> inputs(items.size());
  std::vector<std::set<std::size_t>> incoming(items.size());
  std::vector<bool> boundary(items.size());
  for (const auto& entry : graph->external_entries) boundary.at(entry.entry.item_index) = true;
  for (std::size_t id = 0; id < graph->execution_states.size(); ++id) {
    const auto& state = graph->execution_states[id];
    auto& entry = inputs.at(state.item_index);
    entry.address = state.address;
    entry.lift &= lift->at(id);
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
      image, *graph, *lift, queries, &preloads, 100000, policy);
  if (ranges.exhausted) return {.reason = "Numeric proof budget exhausted."};

  std::map<std::size_t, Rows> domains;
  std::map<std::size_t, std::vector<int>> requests;
  for (const auto& window : candidates) {
    const auto at = window.start;
    if (inputs[at].address < 1 || domains.contains(at)) continue;
    auto rows = inputs_at(image, inputs, ranges, previous, at);
    if (rows.empty()) continue;
    domains.emplace(at, std::move(rows));
    for (int r = 0; r < 15; ++r) requests[at].push_back(r);
  }
  if (domains.empty()) return {.reason = "No exhaustive small decimal input domain."};
  const auto memory = prove_post_layout_register_numeric_values(
      image, *graph, *lift, requests, &preloads, 100000, policy);
  if (memory.exhausted) return {.reason = "Register proof budget exhausted."};

  Work work{budget};
  FiniteDomainProposal best{.reason = "No shorter sequence with the same live effects."};
  std::map<std::size_t, Search> searches;
  for (const auto& [at, rows] : domains)
    searches.try_emplace(at, work, rows, available(memory, inputs[at]));
  for (const auto& [start, length, live] : candidates) {
    if (length <= best.saved + 1 || !domains.contains(start)) continue;
    std::vector<int> original;
    for (std::size_t i = start; i < start + length; ++i) original.push_back(items[i].opcode);
    const auto replacement = searches.at(start).shorter(original, inputs[start].lift, live);
    if (work.exhausted)
      return {.work = work.used, .reason = "Arithmetic search budget exhausted; kept original."};
    if (replacement.empty() || replacement.size() + best.saved >= length) continue;
    const int address = inputs[start].address;
    const auto before = contract(*graph, address, static_cast<int>(length));
    if (!before) continue;
    std::vector<MachineItem> candidate;
    for (std::size_t i = 0; i < items.size(); ++i) {
      if (i != start) {
        candidate.push_back(items[i]);
        continue;
      }
      for (int op : replacement) {
        auto inst = MachineItem::op(op, opcode_by_code(op).name);
        inst.procedure_name = items[i].procedure_name;
        inst.hidden = items[i].hidden;
        inst.source_line = items[i].source_line;
        inst.comment = "finite-domain arithmetic";
        candidate.push_back(std::move(inst));
      }
      i += length - 1;
    }
    const auto after = ordinary_flow(candidate);
    if (!after || contract(*after, address, static_cast<int>(replacement.size())) != before)
      continue;
    best.items = std::move(candidate);
    best.saved = length - replacement.size();
    best.rows = domains.at(start).size();
    best.reason = "At " + format_address(address) + ", " + std::to_string(length) +
        " -> " + std::to_string(replacement.size()) + " cells over " +
        std::to_string(best.rows) + " exhaustive decimal rows; live stack, entry, "
        "X2 and return-context graph proved.";
  }
  best.work = work.used;
  return best;
}

} // namespace mkpro::core::passes
