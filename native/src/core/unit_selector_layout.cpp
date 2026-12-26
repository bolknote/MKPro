#include "mkpro/core/unit_selector_layout.hpp"

#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/detail/cell_provenance.hpp"
#include "mkpro/core/detail/guarded_selection.hpp"
#include "mkpro/core/detail/indexed_value_flow.hpp"
#include "mkpro/core/detail/phase_value_flow.hpp"
#include "mkpro/core/detail/straight_line_values.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/multirole_word_synthesis.hpp"
#include "mkpro/core/raw_bcd_word.hpp"
#include "mkpro/core/natural_target_component_layout.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/emit/lowering/expr.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"
#include "mkpro/core/post_layout_progress_bounds.hpp"
#include "mkpro/core/shared_helper_dual_mode_layout.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <numeric>
#include <set>
#include <string_view>
#include <tuple>

namespace mkpro::core {
namespace {

using Items = std::vector<MachineItem>;
using Graph = AuthoritativePostLayoutControlFlow;
using Id = std::size_t;
using Edge = PostLayoutExecutionEdgeKind;
using Model = AddressSpaceModel;

bool tagged(const MachineItem& it, const std::string& tag) {
  return std::find(it.roles.begin(), it.roles.end(), tag) != it.roles.end();
}

std::string reg(int r) {
  return std::string(1, "0123456789abcdef"[r]);
}

// All placement variables refer to original cell identities. Empty labels
// move with their following instruction, including aliases at inner entries.
struct Image {
  const Items& code;
  std::map<std::string, int> labels;
  std::vector<Id> start, command;
  std::vector<int> address;
  bool valid = true;

  explicit Image(const Items& input) : code(input) {
    Id begin = 0;
    for (Id i = 0; i < code.size(); ++i) {
      const auto& it = code[i];
      address.push_back(static_cast<int>(command.size()));
      if (it.kind == MachineItemKind::Label) {
        if (!labels.emplace(it.name, address.back()).second)
          valid = false;
        continue;
      }
      if (it.raw || it.indirect_flow_formal_targets)
        valid = false;
      start.push_back(begin);
      command.push_back(i);
      begin = i + 1;
    }
    start.push_back(begin);
  }
  int size() const {
    return static_cast<int>(command.size());
  }
  Id index(int p) const {
    return command.at(static_cast<Id>(p));
  }
  const MachineItem& at(int p) const {
    return code[index(p)];
  }
  int op(int p) const {
    return p >= 0 && p < size() && at(p).kind == MachineItemKind::Op ? at(p).opcode : -1;
  }
  int label(const IrTarget& t) const {
    const auto* name = std::get_if<std::string>(&t);
    return name && labels.contains(*name) ? labels.at(*name) : -1;
  }
  int dest(int p) const {
    const auto& t = at(p).indirect_flow_targets;
    return t && t->size() == 1 ? label(t->front()) : -1;
  }
  bool unlabelled(int p) const {
    return start.at(static_cast<Id>(p)) == index(p);
  }
};

bool stable_word(int r, std::string word, int target, Model model) {
  if (r < 7 || r > 14)
    return false;
  // Stable flow can still denormalize a word, notably a negative integer.
  // Require a fixed point, not just the first destination.
  for (int step = 0; step < 3; ++step) {
    const auto e = evaluate_indirect_address(reg(r), word, IndirectOperationKind::Flow, model);
    if (!e || !e->result_value || e->actual_flow_target != target || e->super_dark ||
        noncanonical_indirect_flow_entries(e).has_value())
      return false;
    if (*e->result_value == word)
      return true;
    word = *e->result_value;
  }
  return false;
}

// On a fixed DEG machine these are exact ROM words, not approximations
// computed with host libm. The digit scale also identifies the input domain:
// equal opcodes at different scales do not encode the same continuation.
enum class Amplitude { Unit, Tenth };
struct ProjectionInput {
  Amplitude amplitude;
  bool positive = false;
  bool negative = false;
};

struct UnitProjection {
  int opcode;
  const char* positive;
  const char* negative;
  Amplitude input = Amplitude::Unit;
};

// Keep both ROM words. Even odd functions can round asymmetrically, and
// short negative integers acquire sign-filled addresses on writeback.
// A null arm means that the operation is not total for that input.
constexpr std::array<UnitProjection, 18> projections{{
    {0x19, "90", "-90"},
    {0x1b, "45.000002", "-45.000002"},
    {0x1e, "1.7455064E-2", "-1.7455064E-2"},
    {0x1d, "9.9984769E-1", "9.9984769E-1"},
    {0x1c, "1.7452405E-2", "-1.7452405E-2"},
    {0x15, "10", "1E-1"},
    {0x16, "2.7182818", "3.6787944E-1"},
    {0x1a, "0", "180"},
    {0x1c, "1.7453283E-3", "-1.7453283E-3", Amplitude::Tenth},
    {0x1d, "9.9999848E-1", "9.9999848E-1", Amplitude::Tenth},
    {0x1e, "1.7453309E-3", "-1.7453309E-3", Amplitude::Tenth},
    {0x23, "10", "-10", Amplitude::Tenth},
    {0x19, "5.7391704", "-5.739171", Amplitude::Tenth},
    {0x1a, "84.260829", "95.73917", Amplitude::Tenth},
    {0x15, "1.2589254", "7.9432824E-1", Amplitude::Tenth},
    {0x16, "1.1051709", "9.0483743E-1", Amplitude::Tenth},
    {0x21, "3.1622776E-1", nullptr, Amplitude::Tenth},
    {0x17, "-1", nullptr, Amplitude::Tenth},
}};

std::optional<int> projected_address(const UnitProjection& op, ProjectionInput input,
                                     int selector, Model model) {
  if (input.amplitude != op.input || (!input.positive && !input.negative))
    return {};
  std::optional<int> target;
  for (const bool negative : {false, true}) {
    if (!(negative ? input.negative : input.positive))
      continue;
    const auto* word = negative ? op.negative : op.positive;
    if (!word)
      return {};
    if (!target) {
      const auto e =
          evaluate_indirect_address(reg(selector), word, IndirectOperationKind::Flow, model);
      if (!e || !e->actual_flow_target)
        return {};
      target = e->actual_flow_target;
    }
    if (!stable_word(selector, word, *target, model))
      return {};
  }
  return target;
}

std::optional<ProjectionInput> amplitude_before(const Graph& flow,
                                                const PostLayoutNumericRangeProof& range, int pc) {
  std::optional<ProjectionInput> common;
  for (Id s = 0; s < flow.execution_states.size(); ++s) {
    if (flow.execution_states[s].address != pc)
      continue;
    const auto it = range.x_before_state.find(s);
    Amplitude current;
    bool negative;
    if (it != range.x_before_state.end() && it->second.integral &&
        it->second.lower == it->second.upper && (it->second.lower == -1 || it->second.lower == 1)) {
      current = Amplitude::Unit;
      negative = it->second.lower < 0;
    } else {
      const auto stack = range.stack_before_state.find(s);
      if (stack == range.stack_before_state.end() || !stack->second[0].ordinary)
        return {};
      const auto& exact = stack->second[0].enclosure;
      constexpr auto tenth = OrdinaryDecimalEnclosure::scale / 10;
      if (!exact || exact->lower != exact->upper ||
          (exact->lower != -tenth && exact->lower != tenth))
        return {};
      current = Amplitude::Tenth;
      negative = exact->lower < 0;
    }
    if (common && common->amplitude != current)
      return {};
    if (!common)
      common = ProjectionInput{current};
    if (negative)
      common->negative = true;
    else
      common->positive = true;
  }
  return common;
}

bool plain_recall(int c) {
  return c >= 0x60 && c <= 0x6e;
}
bool plain_store(int c) {
  return c >= 0x40 && c <= 0x4e;
}
bool indirect_condition(int c) {
  return c >= 0x70 && (c >> 4 == 7 || c >> 4 == 9 || c >> 4 == 12 || c >> 4 == 14);
}
int complemented(int c) {
  switch (c >> 4) {
  case 7:
    return 0x5e;
  case 9:
    return 0x5c;
  case 12:
    return 0x59;
  case 14:
    return 0x57;
  default:
    return -1;
  }
}

// Values below the displayed pair are private only when no instruction
// can recover a hidden value and every stop has a typed XY contract.
bool private_scratch(const Image& img, bool sign_result = false) {
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (c < 0)
      continue;
    if (c == 0x50 && !tagged(img.at(p), kTypedDisplayObservationRole))
      return false;
    if ((c == 0x0b && !plain_recall(img.op(p - 1)) &&
         !(sign_result && img.op(p - 1) == 0x32)) || c == 0x0f || c == 0x0c || c == 0x3b ||
        c == 0x25 || (c > 9 && c != 0x0b && opcode_by_code(c).x2_effect == X2Effect::Restores))
      return false;
  }
  return true;
}

bool exclusive_interior(const Image& img, const Graph& graph, int first, int last) {
  for (int p = first + 1; p <= last; ++p)
    if (!img.unlabelled(p) || img.at(p).manual_interaction)
      return false;
  for (const auto& entry : graph.external_entries)
    if (entry.entry.address > first && entry.entry.address <= last)
      return false;
  for (Id s = 0; s < graph.execution_states.size(); ++s)
    for (const auto& edge : graph.execution_edges[s]) {
      const int to = graph.execution_states[edge.target_state].address;
      if (to > first && to <= last &&
          (edge.kind != Edge::Fallthrough || graph.execution_states[s].address != to - 1))
        return false;
    }
  return true;
}

// The original digits pushed a stack word, the new projection replaces X.
// Track the common top prefix until the complete stack agrees. The selector
// is private: flow reads are checked by the separate word/target proof.
bool discarded_input(const Image& img, const Graph& flow, const std::vector<bool>& lift, int high,
                     int projected_target = -1) {
  const int last = high + (projected_target < 0 ? 1 : 0);
  const int selector = img.op(last + 1) & 15;
  std::deque<std::pair<Id, int>> queue;
  std::vector<int> known(flow.execution_states.size(), 5);
  for (Id s = 0; s < known.size(); ++s) {
    if (flow.execution_states[s].address != last)
      continue;
    for (const auto& e : flow.execution_edges[s])
      queue.emplace_back(e.target_state, 0);
  }
  if (queue.empty())
    return false;
  while (!queue.empty()) {
    const auto [s, prefix] = queue.front();
    queue.pop_front();
    if (prefix >= 4 || known[s] <= prefix)
      continue;
    known[s] = prefix;
    const auto& state = flow.execution_states[s];
    const int p = state.address, c = img.op(p);
    int equal = prefix;
    if (p == last + 1) {
      if (!plain_store(c))
        return false;
    } else if (plain_recall(c) ||
               (c == 0x6f && flow.address_space_model == Model::Mk61SMiniExpanded)) {
      ++equal;
    } else if (c >= 0 && c <= 9) {
      if (lift.at(s))
        ++equal;
      else if (!equal)
        return false;
    } else if (plain_store(c) || (c >= 0xb0 && c <= 0xbe) || indirect_condition(c) || c == 0x57 ||
               c == 0x59 || c == 0x5c || c == 0x5e) {
      if (!equal)
        return false;
    } else if (c == 0x50) {
      if (equal < 2 || img.at(p).stop_disposition != StopDisposition::Terminal)
        return false;
    } else if (c == 0x51 || c == 0x52 || c == 0x53 || (c >= 0x87 && c <= 0x8e) ||
               (c >= 0xa7 && c <= 0xae)) {
      // Neither arm inspects an operand.
    } else if (c == 0x14) {
      if (equal < 2)
        return false;
    } else if (c == 0x0e) {
      if (!equal)
        return false;
      ++equal;
    } else if (c >= 0) {
      switch (opcode_by_code(c).stack_effect) {
      case StackEffect::Preserves:
        if (!equal)
          return false;
        break;
      case StackEffect::ConsumeYDrop:
        if (equal < 2)
          return false;
        --equal;
        break;
      case StackEffect::ConsumeYKeep:
        if (equal < 2)
          return false;
        break;
      default:
        return false;
      }
    } else
      return false;
    const bool projected_call =
        projected_target >= 0 && (c == 0xa0 + selector || c == 0x80 + selector);
    bool next = false;
    for (const auto& e : flow.execution_edges[s]) {
      if (projected_call && flow.execution_states[e.target_state].address != projected_target)
        continue;
      queue.emplace_back(e.target_state, equal);
      next = true;
    }
    if (projected_call && !next)
      return false;
  }
  return true;
}

struct Source {
  const Image& img;
  const Graph& full;
  const Graph& flow;
  const std::vector<bool>& lift;
  const PostLayoutNumericRangeProof& range;
  Model model;
  std::optional<ProjectionInput> projectable_input(int high) const {
    const auto input = amplitude_before(flow, range, high);
    if (!input || !exclusive_interior(img, full, high, high + 1))
      return {};
    for (Id s = 0; s < flow.execution_states.size(); ++s)
      if (flow.execution_states[s].address == high && !lift.at(s))
        return {};
    return discarded_input(img, flow, lift, high) ? input : std::nullopt;
  }
};

bool visible_restart(const Image& img, int entry) {
  int p = entry;
  while (plain_recall(img.op(p)))
    ++p;
  return p - entry >= 2 && img.op(p) == 0x50 && tagged(img.at(p), kTypedDisplayObservationRole) &&
         (img.at(p).stop_disposition == StopDisposition::Terminal ||
          (img.at(p).manual_interaction &&
           img.at(p).manual_interaction->kind == ManualInteractionAnchorKind::PromptStop));
}

// Prove the old empty continuation, not a byte signature. The speculative
// selector is zero on this arm, so each of its indirect calls invokes the
// empty procedure. Other helper calls must be immutable and all arithmetic
// on the actually selected path must be ordinary and total.
bool empty_path(const Source& src, int branch, int selector, int restart) {
  const auto& [img, full, f, lift, ranges, model] = src;
  if (img.op(0) != 0x52 || !visible_restart(img, restart) ||
      !tagged(img.at(branch), "zero-underflow-conditional-return") || img.op(branch) < 0x70 ||
      img.op(branch) > 0x73 || img.op(branch - 1) != 0x40 + (img.op(branch) & 15) ||
      img.op(branch - 2) != 0x40 + selector || !exclusive_interior(img, full, branch - 2, branch))
    return false;
  bool found = false;
  for (Id b = 0; b < f.execution_states.size(); ++b) {
    if (f.execution_states[b].address != branch)
      continue;
    if (!f.execution_states[b].return_stack.empty())
      return false;
    for (const auto& entry : f.execution_edges[b]) {
      if (entry.kind != Edge::IndirectTarget)
        continue;
      found = true;
      std::set<Id> visited;
      Id s = entry.target_state;
      while (f.execution_states[s].address != restart) {
        const auto& st = f.execution_states[s];
        const int p = st.address, c = img.op(p);
        if (!visited.insert(s).second || has_noncanonical_post_layout_counter(st, model) ||
            img.at(p).manual_interaction || c < 0)
          return false;
        const bool null_call = c == 0xa0 + selector || c == 0x80 + selector;
        if (c >= 0x10 && c <= 0x13) {
          const auto it = ranges.stack_before_state.find(s);
          if (it == ranges.stack_before_state.end())
            return false;
          const auto& x = it->second[0].range;
          const auto& y = it->second[1].range;
          if (!x || !y || (c == 0x13 && x->lower <= 0 && x->upper >= 0))
            return false;
        } else if (c == 0x0b || c == 0x34 || c == 0x35) {
          const auto it = ranges.stack_before_state.find(s);
          if (it == ranges.stack_before_state.end() || !it->second[0].ordinary)
            return false;
        } else if (!plain_recall(c) && c > 9 && c != 0x52 && c != 0x53 && c != 0x51 && !null_call &&
                   !(c >= 0xa7 && c <= 0xae && img.dest(p) >= 0))
          return false;
        std::optional<Id> next;
        for (const auto& e : f.execution_edges[s]) {
          if (null_call && f.execution_states[e.target_state].address != 0)
            continue;
          if (next)
            return false;
          next = e.target_state;
        }
        if (!next)
          return false;
        s = *next;
      }
      if (!f.execution_states[s].return_stack.empty())
        return false;
    }
  }
  return found;
}

// A pinned zero branch may instead enter *any* total, memory-neutral
// suffix. Interpret a very small exact domain, not the host FP result.
// Once an inexact bounded operation occurs, only total, nonbranching
// instructions may follow. Entry is always the canonical zero word.
bool zero_suffix(const Image& img, int entry, const std::set<int>& stable) {
  std::set<int> seen;
  bool zero = true, have_y = false, digit = false;
  int p = entry;
  // Bound even the deliberately pessimistic sequence of repeated *9.
  while (seen.size() < 64 && p >= 0 && p < img.size() && seen.insert(p).second) {
    const int c = img.op(p);
    if (img.at(p).manual_interaction)
      return false;
    if (c == 0x52)
      return true;
    if (c == 0x34 || c == 0x35 || c == 0x0b) {
      if (digit && c == 0x0b)
        return false;
      digit = false;
    } else if (c >= 0x77 && c <= 0x7e && zero && stable.contains(c & 15)) {
      p = img.dest(p);
      continue;
    } else if (c >= 0x87 && c <= 0x8e && stable.contains(c & 15)) {
      p = img.dest(p);
      continue;
    } else if (c >= 1 && c <= 9) {
      if (digit || p == entry ||
          (img.op(p - 1) != 0x34 && img.op(p - 1) != 0x35 &&
           (img.op(p - 1) < 0x10 || img.op(p - 1) > 0x13)))
        return false;
      digit = true;
      zero = false;
      have_y = true;
    } else if (c >= 0x10 && c <= 0x13 && have_y && digit) {
      // Operations by a single positive digit cannot overflow for this
      // bounded suffix. We do not infer equality from a rounded value.
      have_y = false;
      digit = false;
      zero = false;
    } else
      return false;
    ++p;
  }
  return false;
}

struct Home {
  Id preload;
  int number, target;
};

// Partition the read-only address bank into words and uses. A register
// cannot be rented if there is any store (even through memory indirection).
struct Bank {
  std::vector<Home> homes;
  std::set<int> stable;
  std::map<int, int> target_by_use;
  std::map<std::pair<int, int>, std::optional<std::string>> cache;
  bool collect(const Source& src, const LayoutSearchArtifact& root, int dynamic) {
    const auto& img = src.img;
    std::set<int> writes, reads;
    for (const auto& [i, targets] : src.full.indirect_memory_targets) {
      if (targets.empty())
        return false;
      for (int r : targets) {
        if (r == dynamic)
          return false;
        (img.code[i].opcode >= 0xd0 ? reads : writes).insert(r);
      }
    }
    for (int p = 0; p < img.size(); ++p) {
      const auto& item = img.at(p);
      const int c = img.op(p);
      if (plain_store(c))
        writes.insert(c & 15);
      if (plain_recall(c) || item.indirect_memory_targets)
        reads.insert(c & 15);
      if (item.kind == MachineItemKind::Address && img.label(item.target) < 0)
        return false;
      if (!item.indirect_flow_targets)
        continue;
      if ((c & 15) == dynamic) {
        if (!tagged(item, "late-decimal-selector-consumer") || (c >> 4 != 10 && c >> 4 != 8))
          return false;
        continue;
      }
      if (c < 0 || img.dest(p) < 0)
        return false;
      if ((c & 15) < 7)
        continue;
      target_by_use[p] = img.dest(p);
    }
    if (reads.contains(dynamic))
      return false;
    for (const auto& [pc, destination] : target_by_use) {
      const int r = img.op(pc) & 15;
      if (writes.contains(r))
        return false;
      if (stable.contains(r)) {
        const auto it =
            std::find_if(homes.begin(), homes.end(), [&](const auto& h) { return h.number == r; });
        if (it == homes.end() || it->target != destination)
          return false;
        continue;
      }
      std::optional<Id> index;
      for (Id j = 0; j < root.preloads.size(); ++j)
        if (root.preloads[j].register_name == reg(r)) {
          if (index)
            return false;
          index = j;
        }
      if (!index || !stable_word(r, root.preloads[*index].value, destination, src.model))
        return false;
      if (reads.contains(r)) {
        const auto& word = root.preloads[*index].value;
        const auto eval =
            evaluate_indirect_address(reg(r), word, IndirectOperationKind::Flow, src.model);
        if (!eval || !indirect_writeback_preserves_literal_word(*eval, word))
          return false;
      }
      stable.insert(r);
      homes.push_back({*index, r, destination});
    }
    return true;
  }
};

// A failed guard and a no-change update may arrive through different return
// instructions. Compare states in the matched product, not just numeric PCs.
std::optional<Id> continuation(const Source& src, Id state) {
  const auto& f = src.full;
  for (Id n = 0; n < f.execution_states.size(); ++n) {
    const auto& at = f.execution_states[state];
    const int c = src.img.op(at.address);
    if (has_noncanonical_post_layout_counter(at, src.model) ||
        src.img.at(at.address).manual_interaction)
      return {};
    if (c != 0x51 && c != 0x52)
      return state;
    if (f.execution_edges[state].size() != 1 || (c == 0x52 && at.return_stack.empty()))
      return {};
    state = f.execution_edges[state].front().target_state;
  }
  return {};
}

// A value recalled on the newly enabled path must be safe to write back,
// not merely numerically equal after recall normalization. Walk definitions
// backwards; an unknown entry, a dirty alias or an ungrounded cycle fails.
bool positive_accumulator(const Source& src, const LayoutSearchArtifact& root, int pc, int r) {
  const auto& flow = src.flow;
  auto entries = resolve_post_layout_external_entry_contexts(flow);
  if (!entries)
    return false;
  std::vector<std::vector<Id>> predecessors(flow.execution_states.size());
  std::vector<Id> todo;
  for (Id i = 0; i < flow.execution_states.size(); ++i) {
    if (flow.execution_states[i].address == pc) {
      const auto x = src.range.x_before_state.find(i);
      if (x == src.range.x_before_state.end() || !x->second.integral ||
          x->second.lower < -99999999 || x->second.upper > 99999999)
        return false;
      todo.push_back(i);
    }
    for (const auto& e : flow.execution_edges[i])
      predecessors[e.target_state].push_back(i);
  }
  std::set<Id> seen;
  bool grounded = false;
  while (!todo.empty()) {
    const Id s = todo.back();
    todo.pop_back();
    if (!seen.insert(s).second)
      continue;
    const auto& st = flow.execution_states[s];
    const int c = src.img.op(st.address);
    if (c == 0x40 + r) {
      const auto x = src.range.x_before_state.find(s);
      if (!src.range.canonical_small_integer_states.contains(s) ||
          x == src.range.x_before_state.end() || x->second.lower <= 0)
        return false;
      grounded = true;
      continue;
    }
    constexpr std::array<int, 4> fl{0x5d, 0x5b, 0x58, 0x5a};
    if (c < 0 || c == 0x50 || has_noncanonical_post_layout_counter(st, src.model) ||
        (r < 4 && c == fl[static_cast<Id>(r)]) || (c >= 0x70 && (c & 15) == r))
      return false;
    if ((c & 0xf0) == 0xb0) {
      const auto targets = flow.indirect_memory_targets.find(st.item_index);
      if (targets == flow.indirect_memory_targets.end() || targets->second.empty() ||
          std::find(targets->second.begin(), targets->second.end(), r) != targets->second.end())
        return false;
    }
    if (entries->external[s]) {
      if (!entries->main[s])
        return false;
      bool found = false;
      for (const auto& word : root.preloads) {
        if (word.register_name != reg(r))
          continue;
        if (found || word.setup_expression || !word.setup_input_values.empty() ||
            word.value.empty() || word.value.size() > 8 || word.value[0] == '0' ||
            word.value.find_first_not_of("0123456789") != std::string::npos)
          return false;
        found = true;
      }
      if (!found)
        return false;
      grounded = true;
    } else if (predecessors[s].empty())
      return false;
    todo.insert(todo.end(), predecessors[s].begin(), predecessors[s].end());
  }
  return grounded;
}

struct Omission {
  int first = -1, count = 0;
  bool contains(int p) const {
    return p >= first && p < first + count;
  }
};

bool removable(const Image& img, int p) {
  const auto& it = img.at(p);
  return img.unlabelled(p) && !it.manual_interaction && !it.procedure_boundary &&
         !it.formal_opcode && !it.hidden && !it.borrowed_entry_phase_selector &&
         !it.indirect_memory_targets && it.semantic_call_origins.empty() &&
         std::all_of(it.roles.begin(), it.roles.end(), detail::is_cell_origin_provenance);
}

// P candidate; reject-negative; [call] P acc; P candidate; max; ST acc;
// [return] subtract; reject-zero. On the new path max(positive, negative)
// selects the old accumulator, Y is retained, and the difference is exactly
// zero. Do not extrapolate this identity to K max with a zero operand.
std::optional<Omission> fold_empty_update(const Source& src, const LayoutSearchArtifact& root,
                                          const Bank& bank, int read) {
  const auto& img = src.img;
  const auto& f = src.full;
  const int sample = img.op(read), test = img.op(read + 1);
  if (!plain_recall(sample) || bank.stable.contains(sample & 15) ||
      !(test == 0x59 || ((test >> 4) == 9 && bank.target_by_use.contains(read + 1))))
    return {};
  const int begin = read + (test == 0x59 ? 3 : 2);
  if (begin >= img.size() || !exclusive_interior(img, f, read, begin - 1))
    return {};
  for (int p = read; p < begin; ++p)
    if (!removable(img, p))
      return {};
  const bool called =
      img.op(begin) == 0x53 || ((img.op(begin) >> 4) == 10 && bank.target_by_use.contains(begin));
  const int body = !called ? begin
                   : img.op(begin) == 0x53
                       ? (begin + 1 < img.size() ? img.label(img.at(begin + 1).target) : -1)
                       : img.dest(begin);
  const int acc = img.op(body);
  const int sub = !called ? body + 4 : begin + (img.op(begin) == 0x53 ? 2 : 1);
  const int check = img.op(sub + 1);
  if (!plain_recall(acc) || acc == sample || bank.stable.contains(acc & 15) ||
      img.op(body + 1) != sample || img.op(body + 2) != 0x36 || img.op(body + 3) != acc - 0x20 ||
      (called && img.op(body + 4) != 0x52) || img.op(sub) != 0x11 ||
      !(check == 0x57 || ((check >> 4) == 7 && bank.target_by_use.contains(sub + 1))) ||
      !positive_accumulator(src, root, read + 1, acc & 15))
    return {};

  const auto arms = [&](Id s, Id& fall, Id& taken) {
    bool a = false, b = false;
    if (f.execution_edges[s].size() != 2)
      return false;
    for (const auto& e : f.execution_edges[s]) {
      if (e.kind == Edge::Fallthrough) {
        fall = e.target_state;
        a = true;
      } else if (e.kind == Edge::DirectTarget || e.kind == Edge::IndirectTarget) {
        taken = e.target_state;
        b = true;
      }
    }
    return a && b;
  };
  std::set<Id> exits;
  for (Id i = 0; i < f.execution_states.size(); ++i) {
    if (f.execution_states[i].address != read + 1)
      continue;
    Id state = 0, cold = 0;
    if (!arms(i, state, cold))
      return {};
    const auto step = [&](int expected) {
      const auto& st = f.execution_states[state];
      if (st.address != expected || has_noncanonical_post_layout_counter(st, src.model) ||
          img.at(expected).manual_interaction || f.execution_edges[state].size() != 1)
        return false;
      state = f.execution_edges[state].front().target_state;
      return true;
    };
    if (called && !step(begin))
      return {};
    for (int p = body; p < body + (called ? 5 : 4); ++p)
      if (!step(p))
        return {};
    Id changed = 0, unchanged = 0;
    if (!step(sub) || f.execution_states[state].address != sub + 1 ||
        img.at(sub + 1).manual_interaction || !arms(state, changed, unchanged))
      return {};
    const auto failure = continuation(src, cold);
    if (!failure || failure != continuation(src, unchanged))
      return {};
    exits.insert(*failure);
    exits.insert(changed);
  }
  if (exits.empty() ||
      !prove_post_layout_stack_state_equality(img.code, f, {exits.begin(), exits.end()},
                                              {{false, false, false, false}, false, false},
                                              {.refine_runtime_selectors = false,
                                               .numeric_entry_closed = true,
                                               .transport_closed_entry_through_control = true,
                                               .use_indirect_store_entry_facts = true,
                                               .maximum_work = 200000}))
    return {};
  return Omission{read, begin - read};
}

// Reconstruct every definition that can reach a callback, using matched
// return contexts. The other entry may supply a score as well as an address:
// only the transaction's proved integer-translation interval licenses a move.
struct Charges {
  int high = -1, target = -1, selector = -1;
  ProjectionInput input_domain{Amplitude::Unit};
  int bypass = -1, shared = -1;
  std::map<int, int> literals;
  std::set<int> consumers;
  std::optional<PayloadSeedDomain> translation;

  bool collect(const Source& src, const LateBoundDecimalSelectorResult& bound,
               const LateBoundDecimalSelectorProof& focus,
               const std::optional<PayloadSeedDomain>& domain, int restart) {
    const auto& img = src.img;
    high = focus.high_cell_address;
    target = focus.target_address;
    if (high + 2 >= img.size() || !plain_store(img.op(high + 2)))
      return false;
    selector = img.op(high + 2) & 15;
    shared = high + 2;
    if (selector < 7 || selector > 14 || img.op(high) != target / 10 ||
        img.op(high + 1) != target % 10 ||
        !tagged(img.at(high), "late-decimal-selector-register:" + reg(selector)) ||
        img.at(high).manual_interaction)
      return false;
    const auto input = src.projectable_input(high);
    if (!input)
      return false;
    input_domain = *input;
    const auto& store = img.at(shared);
    if (!tagged(store, "late-decimal-selector-store"))
      return false;
    if (tagged(store, "selector-sunk-literal-coalesced")) {
      if (!domain || !tagged(store, "selector-sunk-literal-id:" + domain->family))
        return false;
      translation = domain;
    }
    for (const auto& charge : bound.proofs) {
      if (charge.single_cell || !tagged(img.at(charge.high_cell_address),
                                        "late-decimal-selector-register:" + reg(selector)))
        return false;
      if (charge.high_cell_address == high)
        continue;
      const int p = charge.high_cell_address;
      if (img.op(p) != charge.target_address / 10 || img.op(p + 1) != charge.target_address % 10 ||
          img.op(p + 2) != 0x53 || p + 3 >= img.size() || img.at(p + 3).formal_opcode ||
          img.label(img.at(p + 3).target) != shared || !exclusive_interior(img, src.full, p, p + 2))
        return false;
      if (translation &&
          (!tagged(img.at(p), "selector-sunk-literal-source:" + translation->family) ||
           !tagged(store, "selector-sunk-literal-value:" + std::to_string(charge.target_address))))
        return false;
      literals.emplace(p, charge.target_address);
    }
    if (translation && literals.size() != 1)
      return false;
    for (int p = 0; p < img.size(); ++p) {
      if (img.op(p) == 0x40 + selector && p != shared) {
        if (bypass >= 0 || p + 2 >= img.size() || !empty_path(src, p + 2, selector, restart))
          return false;
        bypass = p + 2;
      }
      if (img.at(p).indirect_flow_targets && (img.op(p) & 15) == selector) {
        std::set<int> allowed{target};
        if (bypass >= 0)
          allowed.insert(0);
        for (const auto& pair : literals)
          allowed.insert(pair.second);
        std::set<int> actual;
        for (const auto& to : *img.at(p).indirect_flow_targets)
          actual.insert(img.label(to));
        if (allowed != actual)
          return false;
        consumers.insert(p);
      }
    }
    if (consumers.empty())
      return false;
    for (const auto& e : src.full.external_entries)
      if (e.entry.address == shared)
        return false;
    // The early speculative store must not be used by the normal arm.
    // In the empty arm the only observed word was the null callback.
    std::deque<Id> todo;
    std::set<Id> seen;
    const auto& f = src.full;
    for (Id i = 0; i < f.execution_states.size(); ++i) {
      const auto& st = f.execution_states[i];
      if (st.address == bypass) {
        for (const auto& e : f.execution_edges[i])
          if (e.kind == Edge::Fallthrough)
            todo.push_back(e.target_state);
      }
      for (const auto& e : f.execution_edges[i]) {
        if (f.execution_states[e.target_state].address != shared)
          continue;
        if (e.kind == Edge::Fallthrough && st.address == high + 1)
          continue;
        if (e.kind == Edge::DirectTarget && literals.contains(st.address - 2))
          continue;
        return false;
      }
    }
    while (!todo.empty()) {
      const Id s = todo.front();
      todo.pop_front();
      if (!seen.insert(s).second)
        continue;
      const int p = f.execution_states[s].address;
      if (p == shared || p == bypass - 2)
        continue;
      if (consumers.contains(p))
        return false;
      for (const auto& e : f.execution_edges[s])
        todo.push_back(e.target_state);
    }
    return true;
  }
};

struct Segment {
  int first, last;
}; // half-open
using Order = std::vector<Segment>;

bool barrier(const Image& img, int p) {
  const int c = img.op(p);
  return c == 0x52 || (c >= 0x80 && c <= 0x8e) ||
         (img.at(p).kind == MachineItemKind::Address && img.op(p - 1) == 0x51) ||
         (c == 0x50 && img.at(p).stop_disposition == StopDisposition::Terminal);
}

// A constant can supply both a decimal weight and the input to a selector.
// Move one decade into the private preload only if *all* its data reads
// admit the same representation. Integral powers in this range are exact
// on the ROM. Fractional exponents cannot use the same rounding argument.
struct WeightScale {
  Id preload = 0;
  std::string word;
  std::set<int> products;

  bool removed(int p) const {
    return products.contains(p - 1) || products.contains(p - 2);
  }
};

std::optional<WeightScale> scaled_weight(const Source& src, const LayoutSearchArtifact& root,
                                         const Charges& family, int pinned) {
  const auto& img = src.img;
  const int input = family.high - 1;
  const int recall = img.op(input);
  if (family.input_domain.amplitude != Amplitude::Unit || recall < 0x67 || recall > 0x6e ||
      !exclusive_interior(img, src.full, input, family.high))
    return {};
  const int r = recall & 15;
  WeightScale scale;
  for (Id i = 0; i < root.preloads.size(); ++i) {
    const auto& word = root.preloads[i];
    if (word.register_name != reg(r))
      continue;
    if (!scale.word.empty() || (word.value != "1" && word.value != "-1") ||
        word.setup_source_line || word.setup_target_name || word.setup_expression ||
        word.setup_expression_text || !word.setup_input_values.empty() ||
        word.transposed_setup_home || word.retunable_natural_fractional_prefix)
      return {};
    scale.preload = i;
    scale.word = word.value == "1" ? "0.1" : "-0.1";
  }
  if (scale.word.empty())
    return {};
  for (const auto& entry : src.full.external_entries)
    if (entry.kind != ExternalEntryKind::Main)
      return {};
  std::set<Id> phase_exits;
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (c == 0x40 + r || (c >= 0x70 && (c & 15) == r))
      return {};
    if ((c & 0xf0) == 0xb0 || (c & 0xf0) == 0xd0) {
      auto alias = src.full.indirect_memory_targets.find(img.index(p));
      if (alias == src.full.indirect_memory_targets.end() || alias->second.empty() ||
          std::find(alias->second.begin(), alias->second.end(), r) != alias->second.end())
        return {};
    }
    if (p == input || c != recall)
      continue;
    if (img.at(p).manual_interaction || img.at(p).hidden)
      return {};
    // A phase test observes sign/zero, not magnitude. Its successors
    // must discard the changed X before reading it, including on a return.
    const int next = img.op(p + 1);
    if ((next == 0x57 || next == 0x59 || next == 0x5c || next == 0x5e ||
         (indirect_condition(next) && (next & 15) >= 7)) &&
        exclusive_interior(img, src.full, p, p + 1) && p > pinned) {
      bool seen = false;
      for (Id s = 0; s < src.full.execution_states.size(); ++s) {
        if (src.full.execution_states[s].address != p + 1)
          continue;
        if (src.full.execution_edges[s].size() != 2)
          return {};
        for (const auto& edge : src.full.execution_edges[s])
          phase_exits.insert(edge.target_state);
        seen = true;
      }
      if (!seen)
        return {};
      continue;
    }
    const int first = p - 3;
    if (first <= pinned || img.op(first) != 1 || img.op(first + 1) != 0x11 ||
        img.op(first + 2) != 0x15 || img.op(p + 1) != 0x12 ||
        !exclusive_interior(img, src.full, first, p + 1) || !removable(img, first + 1) ||
        !removable(img, first + 2) || img.at(first).hidden || img.at(first).procedure_boundary ||
        !std::all_of(img.at(first).roles.begin(), img.at(first).roles.end(),
                     detail::is_cell_origin_provenance))
      return {};
    bool proved = false;
    for (Id s = 0; s < src.flow.execution_states.size(); ++s) {
      if (src.flow.execution_states[s].address != first)
        continue;
      const auto x = src.range.x_before_state.find(s);
      if (!src.lift.at(s) || x == src.range.x_before_state.end() || !x->second.integral ||
          x->second.lower < -6 || x->second.upper > 7)
        return {};
      proved = true;
    }
    if (!proved)
      return {};
    scale.products.insert(first);
  }
  if (scale.products.empty())
    return {};
  if (!phase_exits.empty() && !prove_post_layout_stack_state_equality(
                                  img.code, src.full, {phase_exits.begin(), phase_exits.end()},
                                  {{false, true, true, true}, false, false},
                                  {.refine_runtime_selectors = false,
                                   .numeric_entry_closed = true,
                                   .transport_closed_entry_through_control = true,
                                   .use_indirect_store_entry_facts = true,
                                   .maximum_work = 200000}))
    return {};
  return scale;
}

struct Geometry {
  std::vector<int> location, origin;
  int guard = -1;
  Omission empty, link;
  const WeightScale* scale = nullptr;
  std::set<int> shorten;
  bool removed(int p) const {
    return empty.contains(p) || link.contains(p) || (scale && scale->removed(p));
  }
  bool place(const Image& img, const Charges& family, const Order& parts,
             const std::vector<Id>& order, int fixed) {
    location.assign(static_cast<Id>(img.size()), -1);
    auto append = [&](int p) {
      if (p == family.high + 1 || shorten.contains(p - 1) || removed(p))
        return;
      location[static_cast<Id>(p)] = static_cast<int>(origin.size());
      origin.push_back(p);
      if (p == guard)
        origin.push_back(-1);
    };
    for (int p = 0; p < fixed; ++p)
      append(p);
    for (Id k : order)
      for (int p = parts[k].first; p < parts[k].last; ++p)
        append(p);
    if (origin.size() > location.size() ||
        (guard >= 0 && (removed(guard) || removed(guard + 1) ||
                        location.at(static_cast<Id>(guard)) + 2 !=
                            location.at(static_cast<Id>(img.dest(guard))))))
      return false;
    if (link.count) {
      const int dest =
          link.count == 1 ? img.dest(link.first) : img.label(img.at(link.first + 1).target);
      if (dest < 0 || dest >= img.size() || location.at(static_cast<Id>(link.first - 1)) < 0 ||
          location.at(static_cast<Id>(link.first - 1)) + 1 != location.at(static_cast<Id>(dest)))
        return false;
    }
    for (const int call : shorten)
      if (removed(call) || removed(call + 1))
        return false;
    for (const auto& [pc, target] : family.literals) {
      const int next = location.at(static_cast<Id>(target));
      if (next == target)
        continue;
      if (!family.translation || next < family.translation->minimum ||
          next < family.translation->original || next > family.translation->maximum)
        return false;
      (void)pc;
    }
    return true;
  }
};

// Solve a small bipartite allocation. Domains belong to the ORIGINAL word,
// not its proposed use. In particular a fractional data/address constant can
// change banks only when the normal rebind proof permits the new low digits.
struct Assignment {
  std::map<int, int> by_destination;
  std::map<int, std::string> values;
};
std::optional<Assignment> allocate(const Source& src, const LayoutSearchArtifact& root, Bank& bank,
                                   const Geometry& g) {
  std::set<int> need;
  for (const auto& [use, old] : bank.target_by_use)
    if (use != g.guard && !g.removed(use))
      need.insert(g.location.at(static_cast<Id>(old)));
  for (const int call : g.shorten)
    need.insert(g.location.at(static_cast<Id>(src.img.label(src.img.at(call + 1).target))));
  if (need.size() > bank.homes.size() || need.size() > 8)
    return {};
  std::vector<std::vector<std::pair<int, std::string>>> choices(bank.homes.size());
  for (Id i = 0; i < bank.homes.size(); ++i) {
    const auto& h = bank.homes[i];
    for (int pc : need) {
      if (pc < 0 || pc >= official_program_step_limit(src.model))
        return {};
      const auto key = std::pair{h.number, pc};
      if (!bank.cache.contains(key)) {
        auto word = rebind_stable_preloaded_indirect_flow_selector(
            src.img.code, root.preloads[h.preload], src.full, h.target, pc, src.model,
            &root.preloads);
        if (word && !stable_word(h.number, *word, pc, src.model))
          word.reset();
        bank.cache.emplace(key, std::move(word));
      }
      if (const auto& word = bank.cache.at(key))
        choices[i].emplace_back(pc, *word);
    }
    if (choices[i].empty() && need.size() == bank.homes.size())
      return {};
  }
  Assignment used;
  const auto solve = [&](auto&& self, Id row) -> bool {
    if (used.by_destination.size() == need.size())
      return true;
    if (choices.size() - row < need.size() - used.by_destination.size())
      return false;
    const int r = bank.homes[row].number;
    for (const auto& [target, word] : choices[row]) {
      if (!used.by_destination.emplace(target, r).second)
        continue;
      used.values[r] = word;
      if (self(self, row + 1))
        return true;
      used.by_destination.erase(target);
      used.values.erase(r);
    }
    return self(self, row + 1);
  };
  if (!solve(solve, 0))
    return {};
  return used;
}

void replace_opcode(MachineItem& it, int c) {
  it.opcode = c;
  it.mnemonic = opcode_by_code(c).name;
  it.comment.reset();
}

std::optional<LayoutSearchArtifact> emit_layout(const LayoutSearchArtifact& root, const Source& src,
                                                const Charges& family, const Geometry& g,
                                                Bank& bank,
                                                const PostLayoutControlFlowOptions& control,
                                                const UnitProjection& project) {
  const auto& img = src.img;
  const int marker = g.location.at(static_cast<Id>(family.target));
  int replay = -1;
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (c < 0 || !img.at(p).indirect_flow_targets || (c & 15) >= 7)
      continue;
    const int old = img.dest(p);
    if (old < 0 || old >= static_cast<int>(g.origin.size()))
      return {};
    if (g.location.at(static_cast<Id>(old)) == old)
      continue;
    if (p != family.bypass || !zero_suffix(img, g.origin.at(static_cast<Id>(old)), bank.stable))
      return {};
    replay = g.origin.at(static_cast<Id>(old));
  }
  if (family.bypass >= 0 && replay < 0)
    return {};
  const auto assignment = allocate(src, root, bank, g);
  if (!assignment)
    return {};
  LayoutSearchArtifact out{{}, root.preloads, root.optimizations};
  for (const auto& h : bank.homes)
    if (const auto it = assignment->values.find(h.number); it != assignment->values.end())
      out.preloads[h.preload].value = it->second;
  if (g.scale) {
    auto& word = out.preloads[g.scale->preload];
    word.value = g.scale->word;
    if (word.lowered_data_value)
      word.lowered_data_value = word.value;
  }
  std::string alias = "__projected_empty_continuation";
  while (img.labels.contains(alias))
    alias += "_";
  std::string other = "__projected_guard_continuation";
  while (img.labels.contains(other))
    other += "_";
  auto& v = out.items;
  for (int p : g.origin) {
    if (p < 0) {
      v.push_back(MachineItem::address(other));
      continue;
    }
    if (p == replay)
      v.push_back(MachineItem::label(alias));
    if (g.guard >= 0 && p == g.guard + 1)
      v.push_back(MachineItem::label(other));
    for (Id i = img.start[static_cast<Id>(p)]; i < img.index(p); ++i)
      v.push_back(img.code[i]);
    auto it = img.at(p);
    if (g.scale && g.scale->products.contains(p)) {
      it.opcode = 0x15;
      it.mnemonic = opcode_by_code(0x15).name;
    } else if (p == family.high) {
      it = MachineItem::op(project.opcode, opcode_by_code(project.opcode).name);
      it.source_line = img.at(p).source_line;
    } else if (p == g.guard) {
      replace_opcode(it, complemented(it.opcode));
      it.indirect_flow_targets.reset();
    } else if (g.shorten.contains(p)) {
      const auto& label = img.at(p + 1).target;
      const int target = g.location.at(static_cast<Id>(img.label(label)));
      replace_opcode(it, 0xa0 + assignment->by_destination.at(target));
      it.indirect_flow_targets = std::vector<IrTarget>{label};
    } else if (p == family.bypass) {
      it.indirect_flow_targets = std::vector<IrTarget>{alias};
      it.comment.reset();
    } else if (family.consumers.contains(p) && replay >= 0) {
      std::erase_if(*it.indirect_flow_targets,
                    [&](const IrTarget& t) { return img.label(t) == 0; });
      if (it.indirect_flow_targets->empty())
        return {};
      if (it.comment) {
        constexpr std::string_view key = "leaf-targets=";
        const auto start = it.comment->find(key);
        if (start != std::string::npos) {
          const auto begin = start + key.size();
          const auto end = it.comment->find(';', begin);
          std::string names;
          for (const auto& to : *it.indirect_flow_targets) {
            const auto* label = std::get_if<std::string>(&to);
            const int old = img.label(to);
            if (!label || old < 0 || old >= img.size())
              return {};
            if (!names.empty())
              names += ",";
            names += std::to_string(g.location.at(static_cast<Id>(old))) + ":" + *label;
          }
          it.comment->replace(begin, end == std::string::npos ? std::string::npos : end - begin,
                              names);
        }
      }
    } else if (bank.target_by_use.contains(p)) {
      const int target = g.location.at(static_cast<Id>(bank.target_by_use.at(p)));
      const int r = assignment->by_destination.at(target);
      if ((it.manual_interaction || it.borrowed_entry_phase_selector) && (it.opcode & 15) != r)
        return {};
      replace_opcode(it, (it.opcode & 0xf0) + r);
      it.comment = "preloaded R" + reg(r) + "=" + assignment->values.at(r) +
                   " indirect-target=" + std::to_string(target);
    }
    if (p == family.shared && family.translation) {
      const int old = family.literals.begin()->second;
      std::replace(
          it.roles.begin(), it.roles.end(), "selector-sunk-literal-value:" + std::to_string(old),
          "selector-sunk-literal-value:" + std::to_string(g.location.at(static_cast<Id>(old))));
    }
    v.push_back(std::move(it));
  }
  v.insert(v.end(), img.code.begin() + static_cast<std::ptrdiff_t>(img.start.back()),
           img.code.end());
  auto closed = rebind_layout_search_artifact(std::move(out));
  if (!closed || shared_helper_dual_mode_closure_rejection_reason(closed->items, src.model))
    return {};
  const auto graph = shared_post_layout_control_flow(closed->items, control);
  if (!graph || !graph->proved)
    return {};
  const auto selected = shared_selector_consistent_execution_graph(
      closed->items, graph, 20000, SelectorLiteralTransport::ProveStableBranches);
  if (!selected || !selected->proved)
    return {};
  if (replay >= 0 && !zero_suffix(Image(closed->items), img.dest(family.bypass), bank.stable))
    return {};
  if (g.scale)
    closed->optimizations.push_back({"joint-weight-selector-scale",
                                     "Moved a decade from every proved integral exponent "
                                     "into the shared weight and selector input."});
  if (g.empty.count)
    closed->optimizations.push_back(
        {"empty-reduction-idempotent-update",
         "Merged the empty and unchanged outcomes in every caller context; proved accumulator "
         "writeback and stack liveness on both exits."});
  if (g.link.count)
    closed->optimizations.push_back(
        {"joint-continuation-fallthrough",
         "Placed a continuation after its predecessor and reassigned the released address."});
  closed->optimizations.push_back(
      {"joint-unit-selector-layout", "Projected the signed coefficient through " +
                                         opcode_by_code(project.opcode).name +
                                         " into stable selector " + std::to_string(marker) +
                                         "; solved callback placement, continuation entries, "
                                         "data/flow words and calls together."});
  return closed;
}

// Preserve complete chains including implicit continuations. A single
// reversible conditional can split a chain and finance a whole group of calls
// via its released word. Never move a formal fetch footprint or an entry point.
std::optional<LayoutSearchArtifact> search(const LayoutSearchArtifact& root, const Source& src,
                                           const Charges& family,
                                           const PostLayoutControlFlowOptions& control) {
  const Image& img = src.img;
  Bank bank;
  if (!bank.collect(src, root, family.selector))
    return {};
  int pinned = 0;
  for (const auto& e : src.full.external_entries) {
    pinned = std::max(pinned, e.entry.address);
    for (const auto& frame : e.return_stack)
      pinned = std::max(pinned, frame.address);
  }
  for (const auto& st : src.full.execution_states) {
    if (!has_noncanonical_post_layout_counter(st, src.model))
      continue;
    pinned = std::max(pinned, st.address);
    if (st.operand_item_index)
      pinned = std::max(pinned, img.address[*st.operand_item_index]);
    for (const int frame : st.return_stack)
      pinned = std::max(pinned, frame);
  }
  for (int p = 0; p < img.size(); ++p) {
    if (img.at(p).manual_interaction)
      pinned = std::max(pinned, p);
    if (img.at(p).formal_opcode)
      pinned = std::max({pinned, p, img.label(img.at(p).target)});
  }
  const auto weight = scaled_weight(src, root, family, pinned);
  // Decode each word once per family, not once per permutation. Moving
  // a decade into the preload preserves the set of possible signs.
  std::map<std::pair<Amplitude, int>, const UnitProjection*> encodings;
  for (const auto& op : projections) {
    auto input = family.input_domain;
    if (input.amplitude != op.input) {
      if (!weight || op.input != Amplitude::Tenth)
        continue;
      input.amplitude = Amplitude::Tenth;
    }
    if (const auto pc = projected_address(op, input, family.selector, src.model))
      encodings.try_emplace(std::pair{op.input, *pc}, &op);
  }
  if (encodings.empty())
    return {};
  std::vector<Omission> folds{{}}, links{{}};
  for (int p = pinned + 1; p < img.size(); ++p) {
    if (auto fold = fold_empty_update(src, root, bank, p))
      folds.push_back(*fold);
    const int c = img.op(p);
    const bool direct = c == 0x51 && p + 1 < img.size() &&
                        img.at(p + 1).kind == MachineItemKind::Address && removable(img, p + 1);
    if (!(direct || ((c >> 4) == 8 && bank.target_by_use.contains(p))) || !removable(img, p) ||
        !exclusive_interior(img, src.full, p - 1, p) || barrier(img, p - 1))
      continue;
    links.push_back({p, direct ? 2 : 1});
  }
  while (pinned < img.size() && !barrier(img, pinned))
    ++pinned;
  const int fixed = pinned + 1;
  if (fixed > family.high || !barrier(img, img.size() - 1))
    return {};
  std::vector<int> gates{-1};
  std::map<int, std::set<int>> calls_by_entry;
  std::vector<std::set<int>> shorten(1);
  for (int p = fixed; p < img.size(); ++p) {
    const auto& it = img.at(p);
    if (bank.target_by_use.contains(p) && complemented(it.opcode) >= 0 && img.dest(p) >= fixed &&
        barrier(img, img.dest(p) - 1) && p + 1 < img.size() && !it.manual_interaction &&
        !it.borrowed_entry_phase_selector)
      gates.push_back(p);
    if (img.op(p) == 0x53 && p + 1 < img.size() && img.unlabelled(p + 1) &&
        img.at(p + 1).kind == MachineItemKind::Address && !img.at(p + 1).formal_opcode &&
        img.label(img.at(p + 1).target) >= 0 && !family.literals.contains(p - 2) &&
        !it.manual_interaction && !img.at(p + 1).manual_interaction &&
        !img.at(p + 1).procedure_boundary && !it.borrowed_entry_phase_selector) {
      shorten.push_back({p});
      calls_by_entry[img.label(img.at(p + 1).target)].insert(p);
    }
  }
  // An entry may have multiple label aliases. Charge it once, but remove every
  // selected operand before solving addresses, not after checking the first
  // shortening in isolation. Keep singleton trials for tight placements.
  for (const auto& [entry, calls] : calls_by_entry)
    if (calls.size() > 1)
      shorten.push_back(calls);
  std::optional<LayoutSearchArtifact> best;
  int best_size = img.size();
  for (int gate : gates) {
    Order parts;
    int start = fixed;
    for (int p = fixed; p < img.size(); ++p)
      if (p == gate || barrier(img, p)) {
        parts.push_back({start, p + 1});
        start = p + 1;
      }
    if (parts.size() > 6)
      continue;
    std::vector<Id> order(parts.size());
    std::iota(order.begin(), order.end(), Id{0});
    const auto limit = official_program_step_limit(src.model);
    std::vector<const WeightScale*> scales{nullptr};
    if (weight)
      scales.push_back(&*weight);
    do {
      for (const auto& calls : shorten) {
        for (const auto& empty : folds) {
          for (const auto& link : links) {
            for (const auto* scale : scales) {
              const int size = img.size() - 1 + (gate >= 0 ? 1 : 0) -
                               static_cast<int>(calls.size()) - empty.count - link.count -
                               (scale ? static_cast<int>(scale->products.size()) * 2 : 0);
              // Do not discard an otherwise neutral layout before accounting
              // for the physical last-cell -> zero return.
              if (size - (size == limit + 1 ? 1 : 0) >= best_size)
                continue;
              Geometry g;
              g.guard = gate;
              g.shorten = calls;
              g.empty = empty;
              g.link = link;
              g.scale = scale;
              if (!g.place(img, family, parts, order, fixed) ||
                  g.location.at(static_cast<Id>(src.full.empty_return_target->address)) !=
                      src.full.empty_return_target->address)
                continue;
              const auto amplitude = scale ? Amplitude::Tenth : family.input_domain.amplitude;
              const int target = g.location.at(static_cast<Id>(family.target));
              if (const auto it = encodings.find({amplitude, target}); it != encodings.end()) {
                auto next = emit_layout(root, src, family, g, bank, control, *it->second);
                if (!next)
                  continue;
                if (size == limit + 1) {
                  if (auto wrapped = close_wrapping_return(*next, control)) {
                    const auto f = shared_post_layout_control_flow(wrapped->items, control);
                    if (!f || !f->proved)
                      continue;
                    const auto selected = shared_selector_consistent_execution_graph(
                        wrapped->items, f, 20000, SelectorLiteralTransport::ProveStableBranches);
                    if (selected && selected->proved &&
                        !shared_helper_dual_mode_closure_rejection_reason(wrapped->items,
                                                                          src.model))
                      next = std::move(wrapped);
                  }
                }
                const int delivered = Image(next->items).size();
                if (delivered < best_size) {
                  best_size = delivered;
                  best = std::move(next);
                }
              }
            }
          }
        }
      }
    } while (std::next_permutation(order.begin(), order.end()));
  }
  return best;
}

// A sign orbit is different from an immutable selector. It can be observed
// through the data path, but BOTH signs must have the same control image,
// including the write-back caused by every subsequent indirect transfer.
// A transparent step may separate producers, but a label, manual input
// or an independent entry must never get swept into a replacement.
int previous_effect(const Image& img, int pc) {
  if (pc <= 0) return -1;
  --pc;
  while (img.op(pc) == 0x54 && img.unlabelled(pc) && !img.at(pc).manual_interaction)
    --pc;
  return pc;
}

struct SignOrbit {
  int carrier = -1;
  int read = -1;
  int flip = -1;
  int target = -1;
  std::string initial;
};

std::optional<SignOrbit> sign_orbit(const Image &img, const Graph &graph,
                                    const std::vector<PreloadReport> &words, int r) {
  if (!img.valid || !graph.proved || r < 7 || r > 14)
    return {};
  SignOrbit orbit;
  orbit.carrier = r;
  for (const auto &w : words) {
    if (w.register_name != reg(r))
      continue;
    if (!orbit.initial.empty() || w.setup_expression || w.setup_expression_text ||
        w.setup_target_name || w.setup_source_line || w.transposed_setup_home ||
        !w.setup_input_values.empty() || w.retunable_natural_fractional_prefix ||
        w.counts_against_program ||
        (w.value != "-1E-1" && !decode_raw_power10_seed(w.value) &&
         !decode_addressed_decade(w.value)))
      return {};
    orbit.initial = w.value;
  }
  if (orbit.initial.empty())
    return {};
  for (const auto &e : graph.external_entries)
    if (!e.return_stack.empty() ||
        (e.kind != ExternalEntryKind::Main && !img.code[e.entry.item_index].manual_interaction))
      return {};
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (c == 0x40 + r) {
      const int negate = previous_effect(img, p);
      const int read = previous_effect(img, negate);
      if (orbit.flip >= 0 || img.op(negate) != 0x0b || img.op(read) != 0x60 + r ||
          !exclusive_interior(img, graph, read, p) || img.at(read).manual_interaction)
        return {};
      orbit.read = read;
      orbit.flip = p;
    }
    if ((c >> 4) == 11 || (c >> 4) == 13) {
      const auto aliases = graph.indirect_memory_targets.find(img.index(p));
      if ((c & 15) == r || aliases == graph.indirect_memory_targets.end() ||
          aliases->second.empty() ||
          std::find(aliases->second.begin(), aliases->second.end(), r) != aliases->second.end())
        return {};
    }
    if (c < 0x70 || (c & 15) != r)
      continue;
    const auto to = img.dest(p);
    if (to < 0 || (orbit.target >= 0 && orbit.target != to))
      return {};
    orbit.target = to;
  }
  if (orbit.flip < 0 || orbit.target < 0)
    return {};
  for (const auto &word : {orbit.initial, orbit.initial.starts_with('-') ? orbit.initial.substr(1)
                                                                         : "-" + orbit.initial}) {
    const auto decoded = evaluate_indirect_address(reg(r), word, IndirectOperationKind::Flow,
                                                   graph.address_space_model);
    if (!decoded || decoded->actual_flow_target != orbit.target ||
        !indirect_writeback_preserves_literal_value(*decoded, word) ||
        !stable_word(r, word, orbit.target, graph.address_space_model))
      return {};
  }
  return orbit;
}

// Only projections with both a raw-word certificate and an exact ROM
// image on addressed words may participate in a tail exchange.
struct SignedProjection {
  int opcode;
  RawWordControlView view;
  std::optional<std::string> (*addressed)(std::string_view);
};

constexpr std::array<SignedProjection, 2> signed_projections{{
    {0x1e, RawWordControlView::DegreeTangent, addressed_decade_tangent},
    {0x1c, RawWordControlView::DegreeSine, addressed_decade_sine},
}};

const SignedProjection* signed_projection(int opcode) {
  for (const auto& projection : signed_projections)
    if (projection.opcode == opcode) return &projection;
  return nullptr;
}

RawWordSynthesisRequest signed_decade_request(int carrier, int selector, int plain, int derived,
                                              Model model, RawWordControlView view) {
  RawWordSynthesisRequest request;
  for (const int sign : {-1, 1}) {
    auto &mode = request.modes.emplace_back();
    mode.sign = sign;
    mode.control.push_back(
        {RawWordControlView::StoredWord, {"return", reg(carrier), {plain}, model}, sign});
    mode.control.push_back(
        {view, {"leaf", reg(selector), {derived}, model}, {}});
    for (int e = -6; e <= 7; ++e)
      mode.right_products.push_back({e, e - 1, sign});
  }
  request.transitions = {{0, 1}, {1, 0}};
  return request;
}

// The control and arithmetic observations belong to the same word. In
// particular, equal right products do not imply equal logarithms or equal
// dispatch targets. Keep the explicit terminal arm as the fallback.
struct PhaseCharge {
  std::string initial;
  int opcode;
};

bool log_unit(const std::string& initial) {
  // Normalized 10^-1, and its single-A ROM representation. Do not extend
  // this to B..D: the multiplication rule does not hold for F lg.
  return initial == "-1E-1" || initial == "-AE-2";
}

bool decimal_phase_target(int opcode, int selector, int target, Model model) {
  // Only total, bounded images: the charged word is also the bottom
  // carry on a callback path. Both signs have to select the same leaf.
  if (opcode != 0x1c && opcode != 0x1d && opcode != 0x1e)
    return false;
  const ProjectionInput both{Amplitude::Tenth, true, true};
  for (const auto& view : projections)
    if (view.opcode == opcode && projected_address(view, both, selector, model) == target)
      return true;
  return false;
}

bool raw_phase_target(const SignedProjection& projection, int carrier, int selector,
                      const std::string& initial, int plain, int target, Model model) {
  if (!initial.starts_with('-')) return false;
  const auto request = signed_decade_request(carrier, selector, plain, target, model, projection.view);
  return certify_raw_multirole_words({{initial, initial.substr(1)},
                                       {{"return", plain}, {"leaf", target}}}, request);
}

bool addressed_phase_target(const SignedProjection& projection, int selector,
                            const std::string& initial, int target, Model model) {
  if (!initial.starts_with('-')) return false;
  for (const auto& word : {initial, initial.substr(1)}) {
    const auto value = projection.addressed(word);
    if (!value || !stable_word(selector, *value, target, model)) return false;
  }
  return true;
}

std::vector<PhaseCharge> phase_charges(int carrier, int selector, int plain, int leaf, Model model) {
  std::vector<PhaseCharge> choices;
  if (stable_word(carrier, "-1E-1", plain, model) && stable_word(carrier, "1E-1", plain, model)) {
    for (const auto& view : projections)
      if (view.input == Amplitude::Tenth && decimal_phase_target(view.opcode, selector, leaf, model))
        choices.push_back({"-1E-1", view.opcode});
  }
  for (const auto& projection : signed_projections) {
    const auto request = signed_decade_request(carrier, selector, plain, leaf, model, projection.view);
    const auto solutions = synthesize_raw_multirole_words(request);
    if (solutions.exhausted) continue;
    // Keep distinct single-digit carriers: the addressable forms can
    // have different images. Longer seeds have no tail-exchange form.
    bool longer = false;
    for (const auto& encoding : solutions.encodings) {
      const auto& word = encoding.words.front();
      if (!decode_raw_single_hex_word(word)) {
        if (longer) continue;
        longer = true;
      }
      choices.push_back({word, projection.opcode});
    }
  }
  const auto cost = [](const PhaseCharge& c) {
    if (log_unit(c.initial)) return 0;
    return decode_raw_single_hex_word(c.initial) ? 1 : 2;
  };
  std::stable_sort(choices.begin(), choices.end(), [&](const auto& a, const auto& b) {
    return cost(a) < cost(b);
  });
  return choices;
}

// A continuation reached through the zero underflow has Y=0, X=the
// negative phase word. A division is total here, not for an arbitrary entry.
// Only allow the rest of a bounded, memory-neutral decimal accumulator.
// Resolve the two arms from executable edges. A noncanonical counter may
// leave a linear block by its own side exit; it is not an ordinary predecessor.
struct PhaseEdges {
  std::map<int, int> previous, next, taken;
  std::map<int, std::set<int>> callers;
  std::set<int> bare;

  explicit PhaseEdges(const Graph& graph) {
    const auto record = [](auto& table, int from, int to) {
      auto [it, fresh] = table.emplace(from, to);
      if (!fresh && it->second != to)
        it->second = -1;
    };
    for (Id s = 0; s < graph.execution_states.size(); ++s) {
      const auto& state = graph.execution_states[s];
      const int pc = state.address;
      if (state.return_stack.empty())
        bare.insert(pc);
      else
        callers[pc].insert(state.return_stack.back());
      for (const auto& edge : graph.execution_edges[s]) {
        const auto& to = graph.execution_states[edge.target_state];
        if (edge.kind == Edge::Fallthrough && to.address > pc) {
          record(next, pc, to.address);
          record(previous, to.address, pc);
        } else if (edge.kind == Edge::DirectTarget || edge.kind == Edge::IndirectTarget) {
          record(taken, pc, to.address);
        }
      }
    }
  }

  static int get(const std::map<int, int>& table, int pc) {
    const auto it = table.find(pc);
    return it == table.end() ? -1 : it->second;
  }
  int before(int pc) const { return get(previous, pc); }
  int after(int pc) const { return get(next, pc); }
  int target(int pc) const { return get(taken, pc); }

  int input(const Image& img, int pc) const {
    int from = before(pc);
    while (img.op(from) == 0x54 && img.unlabelled(from) && !img.at(from).manual_interaction)
      from = before(from);
    return from;
  }

  int consumer(const Image& img, int pc) const {
    int to = after(pc);
    while (img.op(to) == 0x54 && img.unlabelled(to) && !img.at(to).manual_interaction)
      to = after(to);
    return to;
  }

  int caller(int pc) const {
    const auto it = callers.find(pc);
    return bare.contains(pc) && it != callers.end() && it->second.size() == 1
        ? *it->second.begin() : -1;
  }
};

std::optional<detail::IndexedValueFlow::Debit> indexed_debit(
    const Image& img, const PhaseEdges& edges, int power, int carrier) {
  return detail::IndexedValueFlow::debit(power, carrier, img.size(),
      [&](int p) { return img.op(p) < 0 || img.at(p).manual_interaction ? -1 : img.op(p); },
      [&](int p) { return edges.after(p); });
}

std::optional<detail::MaskedUpdate> masked_update(const Image& img, const PhaseEdges& edges,
                                                   int write, int split) {
  return detail::MaskedUpdate::prove(write, split, img.size(),
      [&](int p) { return img.op(p) < 0 || img.at(p).manual_interaction ? -1 : img.op(p); },
      [&](int p) { return edges.after(p); });
}

// The debit proof supplies the accumulator, coefficient and difference.
// Continue on the actual successor to the indirect store and mask. Both
// the uncharged and addressed forms must expose the same stack effect.
std::optional<detail::MaskedUpdate> masked_debit(const Image& img, const Graph& graph,
                                                 const PhaseEdges& edges, int power,
                                                 int carrier, int split) {
  const auto debit = indexed_debit(img, edges, power, carrier);
  if (!debit) return {};
  const int write = edges.consumer(img, debit->difference);
  if (write <= power || split <= write || !exclusive_interior(img, graph, power, write))
    return {};
  return masked_update(img, edges, write, split);
}

// A negative result falls through to the report store, a zero result
// exits through the conditional. The retry enters the same arithmetic
// after the nonzero divisor has been formed.
struct CallbackJoin {
  int split, report, power, divide;
};

std::optional<CallbackJoin> callback_join(const Image& img, const PhaseEdges& edges, int retry) {
  const int divide = edges.target(retry);
  const int power = edges.before(divide);
  const int report = edges.before(power);
  const int split = edges.before(report);
  if (split < 0 || (img.op(split) >> 4) != 7 || img.op(divide) != 0x13 ||
      img.op(power) != 0x15 || img.op(report) != 0x40 + (img.op(retry) & 15))
    return {};
  return CallbackJoin{split, report, power, divide};
}

// The return is charged by its value and stack effect, not by its spelling.
bool quotient_return(const Image& img, const Graph& graph, int pc, const SignOrbit& orbit,
                     const std::vector<PreloadReport>& words, int& end) {
  namespace values = detail::stack_values;
  const auto read = [&](int r) -> std::optional<values::Value> {
    if (r == orbit.carrier)
      return {};
    std::optional<OrdinaryNumericRange> bound;
    for (const auto& word : words) {
      if (word.register_name != reg(r))
        continue;
      if (word.setup_expression || word.setup_target_name || word.setup_source_line || bound)
        return {};
      bound = bound_ordinary_decimal(word.value);
      if (!bound)
        return {};
    }
    if (!bound || bound->lower < -values::limit / values::scale ||
        bound->upper > values::limit / values::scale)
      return {};
    for (int i = 0; i < img.size(); ++i) {
      const int c = img.op(i);
      if (c == 0x40 + r || (c >= 0x70 && (c & 15) == r && r < 7))
        return {};
      if ((c >> 4) == 11 || (c >> 4) == 13) {
        const auto aliases = graph.indirect_memory_targets.find(img.index(i));
        if (aliases == graph.indirect_memory_targets.end() || aliases->second.empty() ||
            std::find(aliases->second.begin(), aliases->second.end(), r) != aliases->second.end())
          return {};
      }
    }
    return values::Value{values::Kind::Bounded, static_cast<int>(bound->lower) * values::scale,
                          static_cast<int>(bound->upper) * values::scale};
  };
  const int ret = values::bounded_carry(pc, [&](int p) {
    return img.op(p) < 0 || img.at(p).manual_interaction ? -1 : img.op(p);
  }, read);
  if (ret <= pc || !exclusive_interior(img, graph, pc, ret - 1))
    return false;
  end = ret - 1;
  return true;
}


// Prefix equality is stronger than necessary at the end of a charged
// callback. Track a private *bounded* carry instead. Two fresh arguments
// followed by the coefficient push replicate the carry into Z and T.
// A zero return resets it. A nonzero return adds a square to that same
// carry. Thus a nonnegative carry stays nonnegative. It is not necessarily
// ZERO. The bare (non-returning) caller discards the carry at restart.
bool bounded_callback_carry(const Image &img, const Graph &graph, const std::vector<bool> &lift,
                            const PhaseEdges& edges, const SignOrbit &orbit, int projection,
                            int store, int target, int retry, const CallbackJoin& join,
                            int quotient_end) {
  const int selector = img.op(store) & 15;
  if (target < 0 || img.op(join.split) != 0x70 + orbit.carrier ||
      img.dest(join.split) != orbit.target || img.dest(retry) != join.divide ||
      !masked_debit(img, graph, edges, target, orbit.carrier, join.split))
    return false;
  // A carry is a repeated suffix of the stack. The prefix above it
  // consists entirely of operands recomputed from unchanged registers.
  // Stop interpreting an invocation at its matched return. No arithmetic
  // other than the certified leaf may consume any part of the suffix.
  using Frame = std::pair<Id, int>;
  std::deque<Frame> todo;
  std::set<Frame> seen;
  for (Id s = 0; s < graph.execution_states.size(); ++s) {
    const auto &state = graph.execution_states[s];
    if (state.address != projection)
      continue;
    if (!state.return_stack.empty() &&
        (state.return_stack.size() != 1 || state.return_stack.back() != retry))
      return false;
    for (const auto &edge : graph.execution_edges[s])
      todo.emplace_back(edge.target_state, 0);
  }
  bool called = false, tail = false;
  while (!todo.empty()) {
    auto [s, depth] = todo.front();
    todo.pop_front();
    if (!seen.insert({s, depth}).second)
      continue;
    // Apply the proved transfer only to complete runs in this frame.
    // The mask fraction and the updated word still occupy X and Y.
    const int start = graph.execution_states[s].address;
    if (start == target) {
      if (depth != 2) return false;
      while (graph.execution_states[s].address != join.split) {
        const auto& from = graph.execution_states[s];
        const auto& out = graph.execution_edges[s];
        if (from.address >= join.split || out.size() != 1 ||
            out.front().kind != Edge::Fallthrough ||
            has_noncanonical_post_layout_counter(from, graph.address_space_model) ||
            img.at(from.address).manual_interaction)
          return false;
        s = out.front().target_state;
        const auto& to = graph.execution_states[s];
        if (to.address != from.address + 1 || to.return_stack != from.return_stack ||
            to.formal_return_stack != from.formal_return_stack)
          return false;
      }
    } else if (start > target && start <= join.split) {
      return false;
    }
    const auto &st = graph.execution_states[s];
    const int pc = st.address, c = img.op(pc);
    if (pc == retry || pc == 1) {
      if (depth || !st.return_stack.empty())
        return false;
      if (pc == retry)
        called = true;
      else
        tail = true;
      continue;
    }
    if (has_noncanonical_post_layout_counter(st, graph.address_space_model) ||
        img.at(pc).manual_interaction || depth < 0 || depth > 3)
      return false;
    int next = depth;
    const bool consumer = c == 0xa0 + selector || c == 0x80 + selector;
    if (pc == store) {
      if (depth)
        return false;
    } else if (pc == join.split) {
      if (depth != 2) return false;
    } else if (pc == join.divide) {
      // The certified quotient consumes the fresh numerator and divisor
      // before it touches the private carry.
      if (depth != 2) return false;
      next = 0;
    } else if (pc > join.divide && pc <= quotient_end) {
      if (depth)
        return false;
    } else if (plain_recall(c)) {
      next = std::min(3, depth + 1);
    } else if (c >= 0 && c <= 9) {
      if (!lift[s])
        return false;
      next = std::min(3, depth + 1);
    } else if (c == 0x10 || c == 0x11 || c == 0x12 || c == 0x13) {
      if (depth < 2)
        return false;
      next = depth - 1;
    } else if (c == 0x37) {
      if (depth < 2) return false; // Intersection preserves Y.
    } else if (c == 0x0b || c == 0x34 || c == 0x35 || c == 0x15 || plain_store(c) ||
               (c >> 4) == 11) {
      if (!depth)
        return false;
    } else if (c != 0x54 && c != 0x52 && c != 0x53 && c != 0x51 && !(c >= 0xa7 && c <= 0xae) && !consumer)
      return false;
    bool advanced = false;
    for (const auto &edge : graph.execution_edges[s]) {
      const auto &to = graph.execution_states[edge.target_state];
      if (consumer && to.address != target)
        continue;
      int after = next;
      if (pc == join.split && edge.kind == Edge::IndirectTarget)
        after = 0;
      todo.emplace_back(edge.target_state, after);
      advanced = true;
    }
    if (!advanced)
      return false;
  }
  return called && tail;
}

// The nonnegative arm of a signed orbit is strictly positive.  At a
// terminal XY observation, sign; negate; digit 0 is therefore equivalent
// to recall(-1); digit 0.  This is NOT a value substitution at a join:
// recall lifts one more lane, so nothing beyond the displayed pair may
// remain live.  Check real entries, not just lexical label adjacency.
bool isolated_terminal_arm(const Image& img, const Graph& graph, int split, int stop) {
  if (split < 1 || stop != img.size() - 1 || img.op(stop) != 0x50 ||
      img.at(stop).stop_disposition != StopDisposition::Terminal ||
      !tagged(img.at(stop), kTypedDisplayObservationRole) || img.op(stop - 1) != 0)
    return false;
  for (int p = split; p <= stop; ++p)
    if (img.at(p).manual_interaction || img.at(p).formal_opcode ||
        img.at(p).borrowed_entry_phase_selector)
      return false;
  for (const auto& entry : graph.external_entries)
    if (entry.entry.address >= split)
      return false;
  bool returned = false, terminated = false;
  for (Id s = 0; s < graph.execution_states.size(); ++s) {
    const auto& from = graph.execution_states[s];
    if (from.address >= split && has_noncanonical_post_layout_counter(from, graph.address_space_model))
      return false;
    if (from.address == stop) {
      if (!graph.execution_edges[s].empty())
        return false;
      terminated |= from.return_stack.empty();
    }
    for (const auto& edge : graph.execution_edges[s]) {
      const auto& to = graph.execution_states[edge.target_state];
      if (to.address >= split &&
          (edge.kind != Edge::Fallthrough || to.address != from.address + 1 ||
           to.return_stack != from.return_stack))
        return false;
      if (from.address == split && edge.kind == Edge::IndirectTarget &&
          !from.return_stack.empty() && to.address == img.dest(split))
        returned = true;
    }
  }
  return returned && terminated;
}

// Borrow just the initial lifetime of a physical home.  In each matched
// call context a direct store ends that lifetime.  An existing reader
// (including a control selector) needs a store on EVERY incoming path;
// conversely, the new reader must never see a store.  Do not assume a
// restart or an external continuation re-runs the installer.
bool initial_epoch_separated(const Image& img, const Graph& graph, int home, int use) {
  enum : unsigned { installed = 1, replaced = 2 };
  std::vector<unsigned> incoming(graph.execution_states.size());
  std::deque<Id> todo;
  const auto merge = [&](Id s, unsigned epoch) {
    if ((incoming[s] | epoch) != incoming[s]) {
      incoming[s] |= epoch;
      todo.push_back(s);
    }
  };
  for (const auto& entry : graph.external_entries) {
    bool found = false;
    for (Id s = 0; s < graph.execution_states.size(); ++s) {
      const auto& st = graph.execution_states[s];
      if (st.item_index != entry.entry.item_index || !st.return_stack.empty())
        continue;
      found = true;
      merge(s, entry.kind == ExternalEntryKind::Main ? unsigned{installed}
                                                     : unsigned{installed | replaced});
    }
    if (!found || !entry.return_stack.empty())
      return false;
  }
  bool reaches_use = false;
  while (!todo.empty()) {
    const Id s = todo.front();
    todo.pop_front();
    const auto& st = graph.execution_states[s];
    const int pc = st.address, c = img.op(pc);
    if (c < 0 || st.item_index != img.index(pc))
      return false;
    unsigned epoch = incoming[s];
    if (pc == use) {
      if (epoch != installed)
        return false;
      reaches_use = true;
    } else if (c == 0x40 + home) {
      epoch = replaced;
    } else if ((c == 0x60 + home || (c >= 0x70 && (c & 15) == home)) &&
               epoch != replaced) {
      return false;
    }
    for (const auto& edge : graph.execution_edges[s])
      merge(edge.target_state, epoch);
  }
  return reaches_use;
}

// A pending logical image is not evidence that a physical home is free.
// Indexed aliases remain a barrier, even if a direct use appears disjoint.
bool terminal_unit_home(const Image& img, const Graph& graph,
                        const std::vector<PreloadReport>& words, int home, int use,
                        bool installing = false) {
  if (home < 7 || home > (graph.address_space_model == Model::Mk61SMiniExpanded ? 15 : 14))
    return false;
  int loads = 0;
  for (const auto& w : words) {
    if (w.register_name != reg(home))
      continue;
    if (w.value != "-1.0" || w.setup_source_line || w.setup_expression || w.setup_expression_text ||
        w.setup_target_name || w.transposed_setup_home || !w.setup_input_values.empty() ||
        w.retunable_natural_fractional_prefix || w.lowered_data_value || w.counts_against_program)
      return false;
    ++loads;
  }
  if (loads != (installing ? 0 : 1) || use < 0 ||
      img.op(use) != (installing ? 0x32 : 0x60 + home))
    return false;
  bool shared = false;
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (c == 0x40 + home || (c == 0x60 + home && p != use) ||
        (c >= 0x70 && (c & 15) == home)) {
      if (img.at(p).manual_interaction || img.at(p).borrowed_entry_phase_selector ||
          img.at(p).formal_opcode)
        return false;
      shared = true;
    }
    if (c >= 0 && ((c >> 4) == 11 || (c >> 4) == 13)) {
      const auto it = graph.indirect_memory_targets.find(img.index(p));
      if (it == graph.indirect_memory_targets.end() || it->second.empty() ||
          std::find(it->second.begin(), it->second.end(), home) != it->second.end())
        return false;
    }
  }
  return !shared || initial_epoch_separated(img, graph, home, use);
}

// On the taken edge we must keep the original word, not its product or
// sign. On the other edge the value is positive and the terminal observer
// reads just X and Y. F lg(10^-1) produces the negative unit in one cell.
std::optional<LayoutSearchArtifact> fold_terminal_log(
    const LayoutSearchArtifact& root, const Image& img,
    const PostLayoutControlFlowOptions& control) {
  const int split = img.size() - 5;
  if (split < 1 || img.op(split) < 0x97 || img.op(split) > 0x9e ||
      img.op(split - 1) != img.op(split) - 0x30 || img.op(split + 1) != 0x32 ||
      img.op(split + 2) != 0x0b || !img.unlabelled(split + 2) ||
      !removable(img, split + 1) || !removable(img, split + 2) ||
      !control.empty_return_target || !private_scratch(img, true))
    return {};
  const auto flow = shared_post_layout_control_flow(root.items, control);
  if (!flow || !flow->proved || !exclusive_interior(img, *flow, split - 1, split) ||
      !isolated_terminal_arm(img, *flow, split, split + 4))
    return {};
  const int carrier = img.op(split) & 15;
  const auto orbit = sign_orbit(img, *flow, root.preloads, carrier);
  if (!orbit || !log_unit(orbit->initial))
    return {};
  auto out = root;
  replace_opcode(out.items[img.index(split + 1)], 0x17);
  out.items.erase(out.items.begin() + static_cast<std::ptrdiff_t>(img.index(split + 2)));
  const Image next(out.items);
  const auto after = shared_post_layout_control_flow(out.items, control);
  if (!after || !after->proved || !isolated_terminal_arm(next, *after, split, split + 3) ||
      !sign_orbit(next, *after, out.preloads, carrier) ||
      shared_helper_dual_mode_closure_rejection_reason(out.items, control.address_space_model))
    return {};
  const auto projected = shared_selector_consistent_execution_graph(
      out.items, after, 20000, SelectorLiteralTransport::ProveStableBranches);
  if (!projected || !projected->proved)
    return {};
  out.optimizations.push_back({"signed-terminal-log",
      "Used the positive decade of a signed orbit to display -1; retained every return edge."});
  return out;
}

// A counted reduction needs a bounded quantizer with a preserved
// operand below X. Verify the exact signed-remainder identity emitted
// by the decimal remainder pass, not its comment or procedure name.
bool bounded_remainder_at(const Image& img, int pc, int width, int* ret = nullptr) {
  const int exit_pc = detail::stack_values::signed_residue(pc, width, [&](int p) {
    return img.op(p) < 0 || img.at(p).manual_interaction ? -1 : img.op(p);
  });
  if (exit_pc < 0)
    return false;
  if (ret)
    *ret = exit_pc;
  return true;
}

int remainder_width(const Image& img, int pc, int* ret = nullptr) {
  for (int width = 1; width <= 9; ++width)
    if (bounded_remainder_at(img, pc, width, ret))
      return width;
  return 0;
}


// A failed, uncalled update has a different continuation from a failed
// call. The former can expose a retained tuple component via the prompt.
// Reconstruct the component's physical lifetime from the delivered code,
// including the counter latch, the normalization call and all aliases.
struct RetainedComponent {
  int home;
  int coordinate;
  int width;
  int predicate;
};

// An instruction can occur in several call frames. Work on actual states,
// not address intervals: a block placed outside an interval can still kill
// the value and a block in the middle may be unreachable on this path.
struct RetainedFlow {
  const Image& img;
  const Graph& graph;
  std::vector<std::vector<Id>> incoming;
  std::set<Id> external;

  RetainedFlow(const Image& image, const Graph& cfg)
      : img(image), graph(cfg), incoming(cfg.execution_states.size()) {
    for (Id s = 0; s < incoming.size(); ++s)
      for (const auto& edge : cfg.execution_edges[s])
        incoming.at(edge.target_state).push_back(s);
    for (const auto& e : cfg.external_entries)
      external.insert(e.entry.item_index);
  }

  int pc(Id state) const { return graph.execution_states[state].address; }

  // Walk every reaching definition of a displayed home in the execution
  // graph. Different call frames may have different physical definitions.
  std::optional<std::vector<Id>> definitions(int use, int r) const {
    constexpr std::array<int, 4> count{0x5d, 0x5b, 0x58, 0x5a};
    std::vector<Id> todo, stores;
    for (Id s = 0; s < incoming.size(); ++s)
      if (pc(s) == use) todo.push_back(s);
    std::vector<bool> seen(incoming.size());
    while (!todo.empty()) {
      const auto s = todo.back();
      todo.pop_back();
      if (seen[s]) continue;
      seen[s] = true;
      const auto& state = graph.execution_states[s];
      const int c = img.op(state.address);
      if (external.contains(state.item_index) || incoming[s].empty() ||
          has_noncanonical_post_layout_counter(state, graph.address_space_model) ||
          c < 0 || c == 0x50 || (c >= 0x70 && (c & 15) == r) ||
          (r < 4 && c == count[static_cast<Id>(r)]))
        return {};
      if (c == 0x40 + r) {
        stores.push_back(s);
        continue;
      }
      todo.insert(todo.end(), incoming[s].begin(), incoming[s].end());
    }
    if (stores.empty()) return {};
    return stores;
  }

  static bool call(int op) {
    return op == 0x53 || (op >= 0xa7 && op <= 0xae);
  }

  // Follow the matched edge, never the address immediately preceding a
  // continuation. A transparent trampoline neither defines X nor pushes a
  // new frame. A cycle, extra entry or ambiguous producer is not a proof.
  std::optional<Id> producer(Id use) const {
    for (Id n = 0; n < incoming.size(); ++n) {
      if (incoming[use].size() != 1 || external.contains(graph.execution_states[use].item_index))
        return {};
      use = incoming[use].front();
      const int op = img.op(pc(use));
      if (op < 0) return {};
      if (op != 0x54 && op != 0x51) return use;
      if (img.at(pc(use)).manual_interaction || graph.execution_edges[use].size() != 1)
        return {};
    }
    return {};
  }

  // Bind the normalized value written to a register to its real operand.
  // The return instruction must pop the actual suspended continuation,
  // and the entire helper must satisfy the signed-residue stack ABI.
  struct Projection {
    Id invocation;
    int width;
  };
  std::optional<Projection> projection(Id store) const {
    const auto ret = producer(store);
    if (!ret || img.op(pc(*ret)) != 0x52) return {};
    const auto& exit = graph.execution_edges[*ret];
    if (exit.size() != 1 || exit.front().kind != Edge::Return) return {};
    const auto& frames = graph.execution_states[*ret].return_stack;
    if (frames.empty() || frames.back() != pc(exit.front().target_state)) return {};
    Id head = *ret;
    for (int steps = 0; steps < img.size(); ++steps) {
      if (incoming[head].size() != 1 || external.contains(graph.execution_states[head].item_index))
        return {};
      const Id prior = incoming[head].front();
      const auto& state = graph.execution_states[prior];
      if (call(img.op(pc(prior)))) {
        if (state.return_stack != graph.execution_states[store].return_stack ||
            frames.size() != state.return_stack.size() + 1 ||
            graph.execution_edges[prior].size() != 1)
          return {};
        int last = -1;
        const int width = remainder_width(img, pc(head), &last);
        if (!width || last != pc(*ret) || !exclusive_interior(img, graph, pc(head), last - 1))
          return {};
        return Projection{prior, width};
      }
      if (pc(prior) + 1 != pc(head) || state.return_stack != frames ||
          graph.execution_edges[prior].size() != 1)
        return {};
      head = prior;
    }
    return {};
  }

  // Back up across whole invocations and value transports. Stopping at
  // the closest call would confuse the last result with the input value.
  std::optional<Id> argument_source(Id store, int source) const {
    Id at = store;
    for (Id n = 0; n < incoming.size(); ++n) {
      const auto from = producer(at);
      if (!from) return {};
      const int op = img.op(pc(*from));
      if (op == 0x52) {
        const auto result = projection(at);
        if (!result) return {};
        at = result->invocation;
      } else if (op == 0x60 + source || plain_store(op) || detail::StackValueFlow::transport(op)) {
        at = *from;
      } else {
        return from;
      }
    }
    return {};
  }

  struct Arguments {
    int width = 0;
    std::vector<int> calls;
  };

  // Execute each summary only on its actual call edge. Return frames are
  // part of the proof: the same callee may also be entered without a call.
  std::optional<Arguments> arguments(Id at, int source, int input_home,
                                      int end = -1, int source_home = -1) const {
    detail::ProjectedArguments bindings;
    Arguments result;
    for (Id n = 0; n < incoming.size(); ++n) {
      const int p = pc(at);
      if (end < 0 && bindings.binds(source, input_home)) return result;
      if (p == end) {
        if (!bindings.binds(source, input_home, source_home)) return {};
        return result;
      }
      const auto& caller = graph.execution_states[at];
      const auto& out = graph.execution_edges[at];
      if (out.size() != 1 || external.contains(caller.item_index) || img.at(p).manual_interaction ||
          (end >= 0 && p > end))
        return {};
      const int op = img.op(p);
      Id next = out.front().target_state;
      if (!call(op)) {
        if (op == 0x51 && end < 0) {
          if (out.front().kind != Edge::DirectTarget) return {};
        } else if (out.front().kind != Edge::Fallthrough || pc(next) != p + 1 ||
                   !bindings.step(p, op)) {
          return {};
        }
        at = next;
        continue;
      }

      const auto& frames = graph.execution_states[next].return_stack;
      if (frames.size() != caller.return_stack.size() + 1 ||
          frames.back() != p + (op == 0x53 ? 2 : 1))
        return {};
      int last = -1;
      const int width = remainder_width(img, pc(next), &last);
      if (!width || (result.width && result.width != width) ||
          !exclusive_interior(img, graph, pc(next), last - 1))
        return {};
      while (pc(next) != last) {
        const auto& step = graph.execution_edges[next];
        if (step.size() != 1 || step.front().kind != Edge::Fallthrough ||
            pc(step.front().target_state) != pc(next) + 1)
          return {};
        next = step.front().target_state;
      }
      const auto& back = graph.execution_edges[next];
      if (back.size() != 1 || back.front().kind != Edge::Return ||
          graph.execution_states[next].return_stack != frames)
        return {};
      at = back.front().target_state;
      if (pc(at) != frames.back() || graph.execution_states[at].return_stack != caller.return_stack ||
          graph.execution_states[at].formal_return_stack != caller.formal_return_stack ||
          !bindings.project())
        return {};
      result.width = width;
      result.calls.push_back(p);
    }
    return {};
  }

  // On the zero edge the displayed value must be the incoming X. Prove
  // its single write through copies rather than demanding store/recall at
  // two fixed positions. The retry path still needs its own reload.
  bool report_path(Id split, int guard, int display) const {
    using Flow = detail::StackValueFlow;
    std::vector<Id> path;
    Id cursor = split;
    while (path.size() < incoming.size()) {
      if (incoming[cursor].size() != 1 ||
          external.contains(graph.execution_states[cursor].item_index))
        return false;
      const Id from = incoming[cursor].front();
      if (pc(from) == guard) {
        if (!std::ranges::any_of(graph.execution_edges[from], [&](const auto& e) {
              return e.target_state == cursor && e.kind == Edge::DirectTarget;
            })) return false;
        Flow values;
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
          const int op = img.op(pc(*it));
          if (op < 0 || img.at(pc(*it)).manual_interaction) return false;
          if (op == 0x51) continue;
          if ((!plain_recall(op) && !plain_store(op) && !Flow::transport(op)) ||
              !values.step(pc(*it), op))
            return false;
        }
        return values.writes().size() == 1 && values.writes().front().reg == display &&
               values.writes().front().value == Flow::x && values.reads().size() == 1 &&
               values.lanes() == Flow::Lanes{values.reads().front().value, Flow::x, Flow::y, Flow::z};
      }
      if (graph.execution_edges[from].size() != 1) return false;
      path.push_back(from);
      cursor = from;
    }
    return false;
  }

  // Prove the value at every dynamic occurrence of the store. A pure
  // copy arm may be split by direct jumps, and physical order is immaterial.
  std::optional<int> guarded_copy(int put, int source) const {
    if (source < 0 || source > 14 || !plain_store(img.op(put))) return {};
    const int home = img.op(put) & 15;
    std::optional<int> guard;
    const auto transparent = [&](Id s) {
      const auto& state = graph.execution_states[s];
      return !external.contains(state.item_index) &&
             !has_noncanonical_post_layout_counter(state, graph.address_space_model) &&
             !img.at(state.address).manual_interaction;
    };
    const auto jump = [](int op) { return op == 0x51 || (op >= 0x87 && op <= 0x8e); };
    for (Id s = 0; s < incoming.size(); ++s) {
      if (pc(s) != put) continue;
      Id cursor = s;
      std::vector<Id> path;
      std::optional<Id> skip;
      for (;;) {
        if (path.size() >= incoming.size() || incoming[cursor].size() != 1 ||
            !transparent(cursor))
          return {};
        path.push_back(cursor);
        const auto previous = incoming[cursor].front();
        const int c = img.op(pc(previous));
        const auto equality = detail::zero_falls_through(c);
        if (!equality) {
          if (graph.execution_edges[previous].size() != 1) return {};
          cursor = previous;
          continue;
        }
        // The source is the value at the predicate, before any selector
        // writeback. An indirect branch through a mutable source is not pure.
        if ((guard && *guard != pc(previous)) ||
            (c >= 0x70 && (c & 15) == source && source < 7) ||
            img.at(pc(previous)).manual_interaction ||
            has_noncanonical_post_layout_counter(graph.execution_states[previous],
                                                  graph.address_space_model))
          return {};
        guard = pc(previous);
        bool selected = false;
        for (const auto& edge : graph.execution_edges[previous]) {
          if (edge.kind != Edge::Fallthrough && edge.kind != Edge::DirectTarget &&
              edge.kind != Edge::IndirectTarget)
            return {};
          if ((edge.kind == Edge::Fallthrough) == *equality) {
            if (edge.target_state != cursor) return {};
            selected = true;
          } else {
            if (skip && *skip != edge.target_state) return {};
            skip = edge.target_state;
          }
        }
        if (!selected || !skip) return {};
        break;
      }
      // A skip edge can itself contain a transparent trampoline. Meet at
      // an execution state, not just at a PC in a different return frame.
      std::set<Id> joins;
      for (Id at = *skip; joins.insert(at).second;) {
        const auto& out = graph.execution_edges[at];
        const int op = img.op(pc(at));
        if (at == s || at == cursor) return {};
        if (out.size() != 1 || !transparent(at) || (!jump(op) && op != 0x54)) break;
        at = out.front().target_state;
      }
      std::reverse(path.begin(), path.end());
      cursor = s;
      for (;;) {
        const auto& out = graph.execution_edges[cursor];
        if (out.size() != 1 || path.size() > incoming.size()) return {};
        cursor = out.front().target_state;
        if (joins.contains(cursor)) break;
        if (!transparent(cursor)) return {};
        path.push_back(cursor);
      }
      detail::GuardedTransfer transfer;
      for (const Id step : path) {
        const int op = img.op(pc(step));
        if (!jump(op) && !transfer.step(pc(step), op)) return {};
      }
      if (transfer.copy(source, home) != put) return {};
    }
    return guard;
  }
};

std::optional<RetainedComponent> retained_component(const Image& img, const Graph& graph,
                                                    int branch, int split, int guard) {
  const auto display = prove_return_display(img.code, graph);
  if (!display || !graph.empty_return_target || display->x == display->y ||
      display->y < 0 || display->y > 14 ||
      img.code[display->stop_item].stop_disposition != StopDisposition::Resumable ||
      branch < 0 || img.op(split) != 0x52 || img.op(guard) != 0x57)
    return {};
  const RetainedFlow paths(img, graph);
  bool bare = false, called = false;
  for (Id s = 0; s < graph.execution_states.size(); ++s) {
    const auto& state = graph.execution_states[s];
    if (state.address != split) continue;
    const auto& out = graph.execution_edges[s];
    if (out.size() != 1 || out.front().kind != Edge::Return ||
        !paths.report_path(s, guard, display->x))
      return {};
    const auto& to = graph.execution_states[out.front().target_state];
    if (!to.return_stack.empty()) return {};
    if (state.return_stack.empty() && to.item_index == graph.empty_return_target->item_index)
      bare = true;
    else if (state.return_stack.size() == 1 && state.return_stack.back() == branch &&
             to.address == branch)
      called = true;
    else
      return {};
  }
  const int y = display->y;
  const auto stores = paths.definitions(guard, y);
  if (!bare || !called || !stores) return {};
  int read = -1, width = 0;
  bool framed_input = false;
  for (Id store : *stores) {
    const auto origin = paths.argument_source(store, display->x);
    if (!origin || graph.execution_edges[*origin].size() != 1) return {};
    const auto arguments = paths.arguments(graph.execution_edges[*origin].front().target_state,
                                           display->x, y);
    if (!arguments || (width && arguments->width != width)) return {};
    width = arguments->width;
    const auto& frames = graph.execution_states[store].return_stack;
    const int from = paths.pc(*origin);
    if (frames.empty()) {
      if (!plain_recall(img.op(from)) || (read >= 0 && read != from)) return {};
      read = from;
    } else {
      if (frames.size() != 1 || frames.back() != branch || !RetainedFlow::call(img.op(from)) ||
          !graph.execution_states[*origin].return_stack.empty() ||
          graph.execution_edges[*origin].size() != 1)
        return {};
      framed_input = true;
    }
  }
  if (read < 0 || !framed_input) return {};
  const int home = img.op(read) & 15;
  if (home < 7 || home > 14)
    return {};
  int put = -1;
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (c == 0x40 + home) {
      if (put >= 0)
        return {};
      put = p;
    }
    if ((c >= 0x70 && (c & 15) == home) || (c == 0x60 + home && p != read))
      return {};
  }
  for (const auto& [id, aliases] : graph.indirect_memory_targets) {
    (void)id;
    if (aliases.empty() || std::find(aliases.begin(), aliases.end(), home) != aliases.end() ||
        std::find(aliases.begin(), aliases.end(), y) != aliases.end())
      return {};
  }
  const auto predicate = paths.guarded_copy(put, y);
  if (!predicate)
    return {};
  return RetainedComponent{home, y, width, *predicate};
}

bool retained_seed(const std::string& value, int width) {
  return value.size() == 1 && value.front() >= '0' && value.front() - '0' <= width;
}

std::optional<UnitSelectorEntryProof> orbit_entry(const Image &img, const CompileResult &delivered,
                                                  const Graph &graph, const Graph &f,
                                                  const std::vector<bool> &lift, int store,
                                                  int selector) {
  const PhaseEdges edges(graph);
  const int projection_pc = edges.input(img, store);
  const int flip = edges.input(img, projection_pc);
  if (!plain_store(img.op(flip)))
    return {};
  const int r = img.op(flip) & 15;
  const auto orbit = sign_orbit(img, graph, delivered.preloads, r);
  if (!orbit || orbit->flip != flip || r == selector || orbit->target != 0 ||
      !orbit->initial.starts_with('-') || img.op(0) != 0x52 ||
      !exclusive_interior(img, graph, orbit->read, store - 1))
    return {};
  const int guard = edges.input(img, orbit->read);
  if (guard < 0 || img.op(guard) != 0x57 || img.op(edges.input(img, guard)) != 0x11)
    return {};
  const int reset = edges.target(guard);
  const int reload = edges.after(reset);
  const int exit = edges.after(reload);
  const bool shared = plain_store(img.op(reset)) && img.op(reload) == 0x60 + r &&
                      img.op(exit) == 0x52;
  int target = -1, factor_read = -1;
  int branch = shared ? edges.caller(guard) : -1;
  if (shared && (img.op(branch) < 0x90 || img.op(branch) > 0x93))
    return {};
  int reject = -1;
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (!shared && tagged(img.at(p), "phase-retry-branch")) {
      if (branch >= 0 || c < 0x90 || c > 0x93)
        return {};
      branch = p;
    }
    if (c == 0x90 + r || (shared && p == exit)) {
      if (reject >= 0 || img.op(p - 1) != 0x60 + r)
        return {};
      reject = p;
    }
    if (c == 0x60 + selector || (c == 0x40 + selector && p != store))
      return {};
    if (c == 0x60 + r && p != orbit->read && img.op(edges.after(p)) != 0x90 + r &&
        !(shared && p == reload)) {
      if (target >= 0) return {};
      // Find the producer of this particular charge. Prove the arithmetic
      // before considering the location as a possible selector destination.
      for (int prior = edges.before(p); prior >= 0; prior = edges.before(prior)) {
        if (img.op(prior) != 0x15) continue;
        const auto debit = indexed_debit(img, edges, prior, r);
        if (!debit || debit->factor != p ||
            !exclusive_interior(img, graph, prior, debit->difference))
          return {};
        target = prior;
        factor_read = p;
        break;
      }
      if (target < 0) return {};
    }
    if (c >= 0x70 && (c & 15) == selector &&
        ((c >> 4 != 8 && c >> 4 != 10) || !img.at(p).indirect_flow_targets ||
         (!shared && !tagged(img.at(p), "late-decimal-selector-consumer"))))
      return {};
  }
  const auto join = callback_join(img, edges, branch);
  int quotient_end = -1;
  if (!join || branch < 1 || reject < 2 || target < 0 ||
      img.op(reject - 2) != 0x40 + (img.op(branch) & 15) ||
      !exclusive_interior(img, graph, reject - 2, reject) ||
      (!shared && (!graph.empty_return_target ||
                   !visible_restart(img, graph.empty_return_target->address))) ||
      !quotient_return(img, graph, join->divide, *orbit, delivered.preloads, quotient_end))
    return {};
  const auto underflow = evaluate_indirect_address(
      reg(img.op(branch) & 15), "0", IndirectOperationKind::Flow, graph.address_space_model);
  if (!underflow || underflow->actual_flow_target != img.dest(branch))
    return {};
  const int opcode = img.op(projection_pc);
  if (orbit->initial == "-1E-1") {
    if (!decimal_phase_target(opcode, selector, target, graph.address_space_model))
      return {};
  } else {
    const auto* projection = signed_projection(opcode);
    if (!projection || !raw_phase_target(*projection, r, selector, orbit->initial, orbit->target,
                                         target, graph.address_space_model))
      return {};
  }
  // All negative returns must go through the reset of the countdown home.
  // Neither the plain return nor the computed dispatch may be an unproved
  // entry into the middle of this sequence.
  const int unit = img.op(reject + 1) - 0x60;
  const bool folded = unit >= 7 && unit <= 15 &&
      isolated_terminal_arm(img, graph, reject, reject + 3) &&
      terminal_unit_home(img, graph, delivered.preloads, unit, reject + 1);
  const bool logarithm = img.op(reject + 1) == 0x17 && log_unit(orbit->initial) &&
      isolated_terminal_arm(img, graph, reject, reject + 3);
  const bool explicit_sign = img.op(reject + 1) == 0x32 && img.op(reject + 2) == 0x0b &&
      img.op(reject + 3) == 0 && img.op(reject + 4) == 0x50 &&
      img.at(reject + 4).stop_disposition == StopDisposition::Terminal;
  if (reset != reject - 2 ||
      (!explicit_sign && !folded && !logarithm && !shared))
    return {};
  if (shared) {
    const auto component = retained_component(img, graph, branch, reject, guard);
    if (!component)
      return {};
    const auto name = reg(component->home);
    const auto& words = delivered.preloads;
    const auto seed = std::find_if(words.begin(), words.end(),
        [&](const auto& w){ return w.register_name == name; });
    if (seed == words.end() || !retained_seed(seed->value, component->width) ||
        seed->lowered_data_value != seed->value || seed->setup_expression ||
        seed->setup_target_name || seed->setup_expression_text || seed->counts_against_program ||
        seed->setup_source_line || seed->transposed_setup_home || !seed->setup_input_values.empty() ||
        seed->retunable_natural_fractional_prefix ||
        std::any_of(seed+1, words.end(), [&](const auto& w){ return w.register_name == name; }))
      return {};
  }
  bool saw_retry = shared;
  for (Id s = 0; s < graph.execution_states.size(); ++s) {
    const auto &state = graph.execution_states[s];
    for (const auto &edge : graph.execution_edges[s]) {
      const auto &dest = graph.execution_states[edge.target_state];
      if (dest.address == reject - 2 && state.address != guard)
        return {};
      if (state.address == reject && edge.kind == Edge::IndirectTarget &&
          dest.address == orbit->target && !state.return_stack.empty() &&
          state.return_stack.back() == branch)
        saw_retry = true;
    }
  }
  // A raw carrier is also an ordinary control operand on both signs.
  // Never authorize an independent read, an additional flow consumer or
  // a hidden alias just because the projection still reaches its target.
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (c >= 0x70 && (c & 15) == r && p != join->split && p != reject)
      return {};
    if (c == 0x60 + r && p != orbit->read && p != reject - 1 && p != factor_read)
      return {};
  }
  if (!saw_retry || !bounded_callback_carry(img, f, lift, edges, *orbit, projection_pc, store,
                                            target, branch, *join, quotient_end))
    return {};
  UnitSelectorEntryProof proof{target, {}, img.index(branch)};
  proof.phase_flip = img.index(orbit->flip);
  proof.phase_branches = {img.index(join->split), img.index(reject)};
  return proof;
}

// Extract the counted product domain. A descending counter is reset in
// the enclosing loop; every rejection in the reduction reaches the SAME
// latch. The loop order and the direction of the equality tie are immutable.
struct Latch {
  int back;
  int gate;
  int sample;
  int x;
  int y;
  int width;
  int payload_store;
  int score_call;
  detail::ReductionScore score;
};

std::optional<Latch> reduction_latch(const Image &img, const PhaseEdges& edges, int seed, int end,
                                     int payload, int other, int literal) {
  constexpr std::array<int, 4> count{0x5d, 0x5b, 0x58, 0x5a};
  // Bind both loop headers by their counter and back edge. The encoding
  // width of FL is fixed by the machine, not the distance between latches.
  const int width_pc = edges.consumer(img, seed);
  const int width = img.op(width_pc);
  const int init = edges.consumer(img, width_pc);
  const int sample = edges.consumer(img, init);
  if (!plain_store(img.op(seed)) || width < 1 || width > 7 || !plain_store(img.op(init)) ||
      sample < 0)
    return {};
  const int x = img.op(seed) & 15, y = img.op(init) & 15;
  const int outer = edges.input(img, end);
  const int gate = edges.input(img, outer);
  const auto closes = [&](int pc, int counter, int head) {
    return pc > sample && counter <= 3 && img.op(pc) == count[static_cast<Id>(counter)] &&
           img.at(pc + 1).kind == MachineItemKind::Address &&
           img.label(img.at(pc + 1).target) == head;
  };
  if (x == y || !closes(gate, y, sample) || !closes(outer, x, width_pc))
    return {};
  int back = -1;
  for (int pc = sample; pc < gate; ++pc)
    if (img.op(pc) >= 0x87 && img.op(pc) <= 0x8e && img.dest(pc) == gate) {
      if (back >= 0)
        return {};
      back = pc;
    }
  if (back < 0 || payload == other) return {};

  // Bind the accepting edge of the reduction to its transfers. The back
  // jump is removed, so the accepted arm must reach it by fallthrough.
  int guard = edges.before(back);
  std::vector<int> copies;
  while (guard > literal && !detail::zero_falls_through(img.op(guard))) {
    copies.push_back(guard);
    guard = edges.before(guard);
  }
  if (guard <= literal || detail::zero_falls_through(img.op(guard)) != true ||
      edges.target(guard) != gate)
    return {};
  detail::GuardedTransfer transfer;
  for (auto i = copies.rbegin(); i != copies.rend(); ++i)
    if (img.at(*i).manual_interaction || !transfer.step(*i, img.op(*i))) return {};
  const auto saved = transfer.copy(y, payload);
  if (!saved || !transfer.copy(x, other) || transfer.writes() != 2) return {};

  // Recover the caller whose result enters the comparison. A direct call
  // occupies two cells, but the code from its return PC to the guard is
  // scheduled independently of that encoding.
  int start = guard;
  while (edges.before(start) > literal)
    start = edges.before(start);
  const int call = start - 2;
  if (start <= literal || img.op(call) != 0x53 ||
      img.at(call + 1).kind != MachineItemKind::Address)
    return {};
  detail::StackValueFlow values;
  for (int p = start; p != guard; p = edges.after(p)) {
    if (p < 0 || p >= guard || img.at(p).manual_interaction || !values.step(p, img.op(p)))
      return {};
  }
  const auto score = detail::reduction_score(values);
  if (!score) return {};
  return Latch{back, gate, sample, x, y, width, *saved, call, *score};
}

// A policy proof for the common decimal one-hot encoder. A decimal
// decade selects a nibble. A truncated power selects a bit within it.
// The certificate is about the domain and the mask, not the register
// allocation, spellings of the input fields or the contents of the banks.
bool covers_bits(const Image &img, const LayoutSearchArtifact &root, const Latch &scan,
                 const PhaseEdges& edges, int begin, int join) {
  const int sample = scan.sample;
  const int intersect = sample + 2; // direct call return address
  const int fraction = edges.consumer(img, intersect);
  const int reject = edges.consumer(img, fraction);
  if (img.op(join) != 0x38 || img.op(sample) != 0x53 ||
      img.at(sample + 1).kind != MachineItemKind::Address ||
      img.label(img.at(sample + 1).target) != begin || img.op(intersect) != 0x37 ||
      img.op(fraction) != 0x35 || (img.op(reject) >> 4) != 14 ||
      img.dest(reject) != scan.gate)
    return false;
  using F = detail::StackValueFlow;
  F values;
  for (int p = begin + 1; p < join; ++p)
    if (img.at(p).manual_interaction || !values.step(p, img.op(p))) return false;
  const auto* sum = values.definition(values.top());
  if (!sum || sum->opcode != 0x10 || values.operations() != 5 || !values.writes().empty() ||
      values.reads().size() != 3 ||
      values.lanes() != F::Lanes{values.top(), F::x, F::x, F::x})
    return false;
  const auto decade = [&](F::Value v) {
    return values.has_operands(v, 0x15, F::initial(scan.x), F::initial(scan.x));
  };
  if (!decade(sum->left) && !decade(sum->right)) return false;
  const auto* truncate = values.definition(decade(sum->left) ? sum->right : sum->left);
  if (!truncate || truncate->opcode != 0x34) return false;
  const auto* power = values.definition(truncate->left);
  if (!power || power->opcode != 0x15) return false;
  const auto factor_read = std::ranges::find_if(values.reads(), [&](const auto& read) {
    return read.reg != scan.x && read.reg != scan.y &&
           values.has_unordered_operands(power->left, 0x12, F::initial(scan.y), read.value);
  });
  if (factor_read == values.reads().end()) return false;
  const auto coefficient = reg(factor_read->reg);
  for (const auto &w : root.preloads) {
    if (w.register_name != coefficient || !w.retunable_natural_fractional_prefix)
      continue;
    const auto &prefix = *w.retunable_natural_fractional_prefix;
    if (prefix.size() != 8 || !prefix.starts_with("0.") ||
        prefix.find_first_not_of("0123456789", 2) != std::string::npos ||
        !tagged(img.at(factor_read->address), "retunable-natural-fractional-selector:" + prefix))
      return false;
    const int factor = std::stoi(prefix.substr(2));
    // Strict lower/upper log10 thresholds, in millionths. The guard
    // dominates low selector digits and ROM rounding. Multiple indices
    // naming one bit do not give an exhaustive enumeration.
    constexpr std::array<int, 10> logs{0,      0,      301030, 477121, 602060,
                                       698970, 778151, 845098, 903090, 954243};
    int used = 0;
    for (int k = 1; k <= scan.width; ++k) {
      int digit = 0;
      for (int d : {1, 2, 4, 8})
        if (factor * k > logs[static_cast<Id>(d)] + 4 &&
            (factor + 1) * k < logs[static_cast<Id>(d + 1)] - 4)
          digit = d;
      if (!digit || (used & digit))
        return false;
      used |= digit;
    }
    return true;
  }
  return false;
}

struct PhaseRegions {
  int compare, dispatch, unit, exit, terminal, normal, update, accumulate;
  int carrier, selector, payload, retry, anchor, inner;
  int entry, first_call, shared_score;
  int guard, seed, selector_def, retry_def, payload_def, publish;
  std::vector<int> normalizers;
  Latch scan;
  detail::IndexedValueFlow::Credit credit;
  std::string marker;
};

std::optional<PhaseRegions> paired_regions(const Image &img, const LayoutSearchArtifact &root,
                                           const Graph &graph, const PayloadSeedDomain &domain) {
  if (!img.valid || !private_scratch(img) || !graph.proved || img.op(0) != 0x52 ||
      !visible_restart(img, 1) || !graph.empty_return_target ||
      graph.empty_return_target->address != 1)
    return {};
  int store = -1, literal = -1, branch = -1, join = -1;
  std::string marker;
  for (int p = 0; p < img.size(); ++p) {
    const auto &it = img.at(p);
    if (tagged(it, "selector-sunk-literal-id:" + domain.family))
      store = p;
    if (tagged(it, "selector-sunk-literal-source:" + domain.family))
      literal = p;
    if (tagged(it, "zero-underflow-conditional-return"))
      branch = p;
    for (const auto &tag : it.roles)
      if (tag.starts_with("shared-helper-dual-mode-") && tag.ends_with(":shared-join")) {
        if (join != -1)
          return {};
        marker = tag.substr(0, tag.size() - std::string_view(":shared-join").size());
        join = p;
      }
  }
  if (branch < 0 || store < 0 || literal <= branch || join < 0 ||
      !plain_store(img.op(store)) || !tagged(img.at(store), "selector-sunk-literal-coalesced") ||
      img.op(branch) < 0x70 || img.op(branch) > 0x73 ||
      img.op(literal) < 1 || img.op(literal) > 9 ||
      img.op(literal + 1) < 0 || img.op(literal + 1) > 9)
    return {};
  const int selector = img.op(store) & 15, retry = img.op(branch) & 15;
  // Roles name candidate sites; the calls, return continuations, shared
  // selector target and memory values below establish the equivalence.
  const auto unique_site = [&](const std::string& role) {
    int site = -1;
    for (int p = 0; p < img.size(); ++p) {
      if (!tagged(img.at(p), marker + role)) continue;
      if (site != -1) return -1;
      site = p;
    }
    return site;
  };
  const int first = unique_site(":ordinary-0:call");
  const int second = unique_site(":ordinary-1:call");
  const int dispatch = unique_site(":helper-return");
  const PhaseEdges edges(graph);
  const auto invokes = [&](int pc, int resume) {
    return img.op(pc) >= 0xa7 && img.op(pc) <= 0xae && pc + 1 == resume &&
           img.dest(pc) >= 0 && edges.target(pc) == img.dest(pc);
  };
  // The comparison result is copied into two distinct homes. Either
  // copy may be scheduled first, but both must see the very same value.
  const int compare = first + 1; // resume PC of the indirect call
  if (first < 0 || second < 0 || compare >= branch || img.op(compare) != 0x11 ||
      !exclusive_interior(img, graph, compare, branch))
    return {};
  detail::StackValueFlow difference;
  for (int p = compare; p != branch; p = edges.after(p))
    if (p < 0 || p >= branch || !difference.step(p, img.op(p))) return {};
  using Stack = detail::StackValueFlow;
  if (difference.operations() != 1 || !difference.reads().empty() ||
      difference.writes().size() != 2 ||
      !difference.has_operands(difference.top(), 0x11, Stack::y, Stack::x) ||
      difference.lanes() != Stack::Lanes{difference.top(), Stack::z, Stack::t, Stack::t})
    return {};
  int selector_def = -1, retry_def = -1;
  for (const auto& write : difference.writes()) {
    if (write.value != difference.top()) return {};
    if (write.reg == selector) selector_def = write.address;
    if (write.reg == retry) retry_def = write.address;
  }
  if (selector == retry || selector_def < 0 || retry_def < 0) return {};
  const int unit = second + 1;
  const int payload_def = edges.consumer(img, unit);
  const int projection = edges.after(payload_def);
  const int payload = img.op(payload_def) & 15;
  const int decision = edges.before(second);
  const int exit = edges.before(decision);
  const int call = edges.after(branch);
  if (exit < 0 || img.op(exit) != 0x60 + payload || img.op(decision) != 0x59 ||
      img.at(decision + 1).kind != MachineItemKind::Address ||
      img.op(unit) != 0x32 || !plain_store(img.op(payload_def)) ||
      projection < 0 || edges.after(projection) != store ||
      img.op(call) != 0x53 || img.at(call + 1).kind != MachineItemKind::Address ||
      img.label(img.at(call + 1).target) != unit ||
      !invokes(first, compare) || !invokes(second, unit) || img.dest(first) != img.dest(second) ||
      dispatch <= join || img.op(dispatch) != 0x52 ||
      !exclusive_interior(img, graph, unit, store - 1))
    return {};
  const int seed = call + 2;
  const auto scan = reduction_latch(img, edges, seed, exit, payload, retry, literal);
  if (!scan || !removable(img, scan->back))
    return {};
  int anchor = -1;
  for (int p = scan->back + 1; p < join; ++p)
    if (tagged(img.at(p), marker + ":helper-root"))
      anchor = p;
  const int enter = img.dest(first);
  if (anchor < 0 || enter != scan->back + 1 || enter >= anchor || scan->gate != dispatch + 1 ||
      !covers_bits(img, root, *scan, edges, anchor, join) || !plain_recall(img.op(anchor)))
    return {};
  detail::StackValueFlow shared;
  for (int p = join; p != dispatch; p = edges.after(p))
    if (p < 0 || p >= dispatch || img.at(p).manual_interaction || !shared.step(p, img.op(p)))
      return {};
  const auto saved = detail::shared_union_store(shared, img.op(anchor) & 15, scan->score.home);
  if (!saved) return {};
  const int terminal = img.label(img.at(decision + 1).target);
  const int accumulate = 10 * img.op(literal) + img.op(literal + 1);
  if (terminal <= store || img.op(terminal) != 0 || img.op(terminal + 1) != 0x50 ||
      img.at(terminal + 1).stop_disposition != StopDisposition::Terminal ||
      !tagged(img.at(store), "selector-sunk-literal-value:" + std::to_string(accumulate)) ||
      accumulate != terminal + 2 || img.op(accumulate) != 0x15)
    return {};
  // Discover the normalization calls by their input/output bindings in
  // every invocation. Only a stable, actually used selector can be freed.
  const RetainedFlow paths(img, graph);
  std::vector<int> normalizers;
  for (Id s = 0; s < graph.execution_states.size(); ++s) {
    if (paths.pc(s) != enter) continue;
    const auto args = paths.arguments(s, retry, scan->y, anchor, scan->x);
    if (!args || args->width != scan->width ||
        (!normalizers.empty() && normalizers != args->calls))
      return {};
    normalizers = args->calls;
  }
  int carrier = -1, normal = -1;
  for (const int p : normalizers) {
    const int dest = edges.target(p);
    if (dest < 0 || (normal >= 0 && normal != dest)) return {};
    normal = dest;
    if (img.op(p) == 0x53) {
      if (img.at(p + 1).kind != MachineItemKind::Address ||
          img.label(img.at(p + 1).target) != normal)
        return {};
    } else {
      const int home = img.op(p) & 15;
      if ((carrier >= 0 && home != carrier) || img.dest(p) != normal) return {};
      carrier = home;
    }
  }
  if (carrier < 7 || normal <= accumulate || normal >= img.size() ||
      img.op(normal - 1) != 0x40 + retry || img.op(normal - 2) != 0x70 + carrier)
    return {};
  int update = -1, inner = -1;
  for (int p = store + 1; p < terminal; ++p) {
    const int c = img.op(p);
    if (c >= 0xa7 && c <= 0xae && c != 0xa0 + selector && c != 0xa0 + carrier) {
      if (inner >= 0 || img.dest(p) < 0 || !removable(img, p))
        return {};
      inner = p;
    }
    if (!tagged(img.at(p), "late-decimal-selector-consumer"))
      continue;
    if (!img.at(p).indirect_flow_targets || img.at(p).indirect_flow_targets->size() != 2)
      return {};
    for (const auto &t : *img.at(p).indirect_flow_targets) {
      const int dest = img.label(t);
      if (dest == accumulate)
        continue;
      if (dest <= accumulate || dest >= normal || (update >= 0 && update != dest))
        return {};
      update = dest;
    }
  }
  if (update <= accumulate || inner < 0 || img.op(update - 1) != 0x52 ||
      !tagged(img.at(terminal - 1), "late-decimal-selector-consumer") ||
      img.op(terminal - 1) != 0x80 + selector || img.op(img.size() - 1) != 0x52)
    return {};
  const auto credit = detail::IndexedValueFlow::shifted_credit(
      update, payload, normal - update,
      [&](int p) { return img.op(p) < 0 || img.at(p).manual_interaction ? -1 : img.op(p); },
      [&](int p) { return edges.after(p); });
  if (!credit || credit->write >= normal - 2 ||
      !exclusive_interior(img, graph, update, credit->write - 1))
    return {};
  const auto mask = masked_update(img, edges, credit->write, normal - 2);
  if (!mask || img.dest(branch) != mask->fraction ||
      edges.consumer(img, mask->fraction) != normal - 2)
    return {};
  return PhaseRegions{compare, dispatch, unit, exit, terminal, normal, update, accumulate,
                      carrier, selector, payload, retry, anchor, inner, enter, first, *saved,
                      branch, seed, selector_def, retry_def, payload_def, store,
                      std::move(normalizers), *scan, *credit, marker};
}

bool bounded_remainder(const Image& img, int pc, int width) {
  int last = -1;
  return bounded_remainder_at(img, pc, width, &last) && last == img.size() - 1;
}

// The first translation proof sees a recurrent bank with unknown sign.
// Recover a tighter exponent band only after both dispatches and all
// memory aliases are fixed. The order/liveness proof remains mandatory.
std::optional<int> ranked_residue_ceiling(const Image& img, const LayoutSearchArtifact& root,
                                          const PhaseRegions& a,
                                          const PostLayoutControlFlowOptions& control) {
  const auto graph = shared_post_layout_control_flow(img.code, control);
  if (!graph || !graph->proved)
    return {};
  const auto selection = shared_selector_consistent_execution_graph(
      img.code, graph, 20000, SelectorLiteralTransport::ProveStableBranches);
  if (!selection || !selection->proved)
    return {};
  const auto projection = shared_post_layout_projected_flow(graph, selection);
  if (!projection || !projection->proved)
    return {};
  const auto& f = *projection;
  const auto lift =
      analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(img.code, f, 200000);
  if (!lift)
    return {};
  const auto progress =
      prove_post_layout_monotone_progress(img.code, f, *lift, root.preloads, 200000);
  if (!progress.witness || progress.exhausted)
    return {};
  const auto& rank = *progress.witness;
  const auto facts = prove_post_layout_bank_stack_numeric_values(
      img.code, f, *lift, img.command, root.preloads, 200000,
      NumericRangeInputPolicy::ValidatedOrdinaryDecimalInput);
  const auto external = resolve_post_layout_external_entry_contexts(f);
  if (facts.exhausted || !external || rank.maximum_traversals > 1000)
    return {};
  const auto initial = evaluate_exact_finite_setup_preload_values(root.preloads);
  const auto& states = f.execution_states;
  std::vector<std::vector<Id>> pred(states.size());
  for (Id s = 0; s < states.size(); ++s)
    for (const auto& edge : f.execution_edges[s])
      pred[edge.target_state].push_back(s);

  // Trace an unchanged stack operand back to its direct memory read.
  // Never conflate executions with different hardware return frames.
  const auto origin = [&](Id s, int depth) -> int {
    for (int n = 0; n < img.size(); ++n) {
      if (external->external[s] || pred[s].size() != 1)
        return -1;
      s = pred[s].front();
      const int op = img.op(states[s].address);
      if (plain_recall(op)) {
        if (depth == 0)
          return op & 15;
        --depth;
      } else if (op >= 0 && op <= 9 && lift->at(s)) {
        if (depth == 0)
          return -1;
        --depth;
      } else if (op == 0x10 || op == 0x11 || op == 0x12 || op == 0x13) {
        if (depth == 0)
          return -1;
        ++depth;
      } else if (op == 0x0b || op == 0x15 || op == 0x34 || op == 0x35) {
        if (depth == 0)
          return -1;
      } else if (op != 0x53 && op != 0x52 && !(op >= 0xa7 && op <= 0xae) &&
                 !(op >= 0x87 && op <= 0x8e))
        return -1;
      if (depth > 3)
        return -1;
    }
    return -1;
  };

  // Each negative update must be a read/modify/write of the same word.
  // Bound maximum loss *per bank*, rather than charging the whole bank
  // group on every indexed store. Positive products cannot lower a word.
  const int write = a.credit.write;
  const int index = img.op(write) & 15;
  const auto aliases = f.indirect_memory_targets.find(img.index(write));
  if (aliases == f.indirect_memory_targets.end())
    return {};
  if (index >= 4 || !exclusive_interior(img, *graph, a.update, write))
    return {};
  std::map<int, std::set<Id>> losses;
  std::map<int, std::int64_t> debit;
  std::set<int> banks;
  for (Id s = 0; s < states.size(); ++s) {
    if (states[s].address != write)
      continue;
    const auto sel = facts.memory_selector_before_state.find(s);
    if (sel == facts.memory_selector_before_state.end())
      return {};
    const auto& word = sel->second;
    int r = -1;
    if (word.normalized_or_payload)
      r = 7;
    else if (word.integer_selector_word && word.range && word.range->integral &&
             word.range->lower == word.range->upper) {
      const auto resolved =
          evaluate_indirect_address(reg(index), std::to_string(word.range->lower),
                                    IndirectOperationKind::Memory, control.address_space_model);
      if (resolved && resolved->memory_target)
        r = *resolved->memory_target;
    }
    if (r < 0 || r >= 15 || r == index || !initial.contains(r) ||
        std::find(aliases->second.begin(), aliases->second.end(), r) == aliases->second.end())
      return {};
    Id at = s;
    bool need_sign = false;
    for (int pc = write - 1; pc >= a.update; --pc) {
      if (pred[at].size() != 1 || external->external[at])
        return {};
      at = pred[at].front();
      if (states[at].address != pc)
        return {};
      if (pc == a.credit.add) {
        const auto add = facts.stack_before_state.find(at);
        if (add == facts.stack_before_state.end() || !add->second[0].ordinary ||
            !add->second[1].ordinary)
          return {};
        const auto& delta = add->second[a.credit.delta_lane].range;
        if (delta && delta->lower < 0) {
          if (delta->lower < -10000000)
            return {};
          losses[r].insert(s);
          debit[r] = std::max(debit[r], -delta->lower);
        }
        need_sign = !delta;
      } else if (pc == a.credit.multiply && need_sign) {
        // The power is positive by construction. Check its other operand
        // in this execution frame, even when a swap separated mul and add.
        const auto mul = facts.stack_before_state.find(at);
        if (mul == facts.stack_before_state.end())
          return {};
        const auto& factor = mul->second[a.credit.factor_lane];
        if (!factor.ordinary || !factor.range || factor.range->lower < 0)
          return {};
        need_sign = false;
      }
    }
    if (need_sign) return {};
    if (origin(at, 1) != r)
      return {};
    banks.insert(r);
  }
  if (banks.empty())
    return {};
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if ((plain_store(c) || (c >= 0x70 && (c & 15) <= 6)) && banks.contains(c & 15))
      return {};
    if (c >= 0xb0 && c <= 0xbf && p != write)
      return {};
    constexpr std::array<int, 4> counters{0x5d, 0x5b, 0x58, 0x5a};
    for (Id i = 0; i < counters.size(); ++i)
      if (c == counters[i] && banks.contains(static_cast<int>(i)))
        return {};
  }
  for (int r : banks) {
    // Cutting the certified rank edge must separate any two losses,
    // including two visits to the same instruction via another caller.
    std::deque<Id> queue(losses[r].begin(), losses[r].end());
    std::set<Id> seen;
    while (!queue.empty()) {
      const auto s = queue.front();
      queue.pop_front();
      if (!seen.insert(s).second)
        continue;
      for (const auto& edge : f.execution_edges[s]) {
        if (s == rank.source_state && edge.target_state == rank.target_state &&
            edge.kind == rank.edge_kind)
          continue;
        if (losses[r].contains(edge.target_state))
          return {};
        queue.push_back(edge.target_state);
      }
    }
    // One possible debit before the first crossing; reserve whole units
    // for ROM rounding in the bounded part of the decreasing trajectory.
    const auto loss = (static_cast<std::int64_t>(rank.maximum_traversals) + 1) * (debit[r] + 2);
    if (loss >= 10000000 || initial.at(r).empty())
      return {};
    for (const auto& value : initial.at(r)) {
      const auto before = bound_ordinary_decimal(value);
      if (!before || before->lower <= loss || before->upper >= 10000000)
        return {};
    }
  }

  // Price the entire translated fold. Its private offset is allowed only
  // below both fresh arguments and must survive each invocation exactly
  // once. The entry and exit are execution states, not offsets in a leaf.
  const int leaf = a.accumulate;
  // This is the only accumulation chain allowed to carry the offset:
  // max(old, sum) stores it and the subsequent subtraction cancels it.
  // The indirect update pointer must have been reset before its next use.
  const int score = a.scan.score.home;
  if (score != index || img.op(a.shared_score) != 0x40 + score)
    return {};
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if ((c == 0x60 + score && p != a.scan.score.read) ||
        (c == 0x40 + score && p != a.scan.score.write && p != a.shared_score) ||
        (c >= 0x70 && (c & 15) == score && p != write))
      return {};
  }
  constexpr auto scale = OrdinaryDecimalEnclosure::scale;
  namespace values = detail::stack_values;
  static_assert(values::TranslatedIncrement::precision == scale);
  // Return the matched continuation and the outward bound on its increment.
  // Two calls of the same code may have different register enclosures.
  const auto increment = [&](Id at) -> std::optional<std::pair<Id, int>> {
    values::TranslatedIncrement proof;
    for (;;) {
      const auto& state = states[at];
      const int pc = state.address;
      if (pc < leaf || pc >= a.update || external->external[at] ||
          img.at(pc).manual_interaction ||
          has_noncanonical_post_layout_counter(state, control.address_space_model))
        return {};
      const auto& out = f.execution_edges[at];
      if (out.size() != 1) return {};
      const Id to = out.front().target_state;
      const int op = img.op(pc);
      if (op == 0x52) {
        const auto upper = proof.upper();
        if (!upper || out.front().kind != Edge::Return || state.return_stack.empty() ||
            state.return_stack.back() != states[to].address)
          return {};
        return std::pair{to, *upper};
      }
      if (out.front().kind != Edge::Fallthrough || states[to].address != pc + 1)
        return {};
      const auto read = [&](int) -> std::optional<values::Value> {
        const auto stack = facts.stack_before_state.find(to);
        if (stack == facts.stack_before_state.end()) return {};
        const auto& x = stack->second[0];
        if (!x.ordinary || !x.enclosure || x.enclosure->lower < -proof.arithmetic.magnitude ||
            x.enclosure->upper > proof.arithmetic.magnitude)
          return {};
        return values::Value{values::Kind::Bounded, static_cast<int>(x.enclosure->lower),
                              static_cast<int>(x.enclosure->upper)};
      };
      if (!proof.step(pc, op, lift->at(at), read)) return {};
      at = to;
    }
  };
  const int call = a.scan.score_call;
  if (img.op(call) != 0x53 || img.label(img.at(call + 1).target) != a.publish)
    return {};
  using Visit = std::tuple<Id, int, std::int64_t>;
  std::deque<Visit> queue;
  for (Id s = 0; s < states.size(); ++s)
    if (states[s].address == call)
      queue.emplace_back(s, 0, 0);
  std::set<Visit> visited;
  std::int64_t total = 0;
  while (!queue.empty()) {
    const auto [s, depth, bound] = queue.front();
    queue.pop_front();
    if (!visited.emplace(s, depth, bound).second)
      continue;
    if (visited.size() > 20000 || external->external[s])
      return {};
    const int pc = states[s].address, c = img.op(pc);
    if (pc == call + 2) {
      if (depth != 0 || !states[s].return_stack.empty() || !bound)
        return {};
      total = std::max(total, bound);
      continue;
    }
    if (pc == leaf) {
      if (depth != 2 || !banks.contains(origin(s, 1))) return {};
      const auto price = increment(s);
      if (!price || bound + price->second >= 90 * scale) return {};
      queue.emplace_back(price->first, 0, bound + price->second);
      continue;
    }
    if (pc > leaf && pc < a.update) return {}; // No unpriced interior entry.
    int next = depth;
    const bool dispatch = c == 0xa0 + a.selector || c == 0x80 + a.selector;
    if (plain_recall(c) || (c >= 0 && c <= 9 && lift->at(s))) {
      if (++next > 3)
        return {};
    } else if (c == 0x10 || c == 0x11 || c == 0x12 || c == 0x13) {
      if (depth < 2)
        return {};
      --next;
    } else if (c == 0x0b || c == 0x15 || c == 0x34 || c == 0x35 || c == 0x22) {
      if (depth < 1)
        return {};
    } else if (pc == a.publish) {
      if (depth != 0)
        return {};
    } else if (!dispatch && c != 0x53 && c != 0x52 && !(c >= 0xa7 && c <= 0xae))
      return {};
    bool advanced = false;
    for (const auto& edge : f.execution_edges[s]) {
      if (dispatch && states[edge.target_state].address != leaf)
        continue;
      queue.emplace_back(edge.target_state, next, bound);
      advanced = true;
    }
    if (!advanced)
      return {};
  }
  if (!total)
    return {};
  return static_cast<int>((100 * scale - 1 - total) / scale);
}

// A tail may borrow a longer body when every caller discards the extra
// result. Retain the common effects (especially stores) in the same order.
// No reads through an alias, observable side effects or possible traps are
// allowed in the extra expression.
bool continuation_cell(const MachineItem& it) {
  return it.kind == MachineItemKind::Op && !it.raw && !it.manual_interaction &&
         !it.procedure_boundary && !it.hidden && !it.formal_opcode &&
         !it.borrowed_entry_phase_selector && !it.indirect_flow_targets &&
         !it.indirect_memory_targets && it.semantic_call_origins.empty() &&
         std::all_of(it.roles.begin(), it.roles.end(), [&](const auto& role) {
           return detail::is_cell_origin_provenance(role) ||
                  (it.opcode == 0x50 && role == kTypedDisplayObservationRole);
         });
}

bool continuation_exit(const Image& img, int pc) {
  return img.op(pc) == 0x52 ||
         (img.op(pc) == 0x50 && img.at(pc).stop_disposition == StopDisposition::Terminal &&
          tagged(img.at(pc), kTypedDisplayObservationRole));
}

// Bound only fresh operands. In particular, a word known at installation
// but also used as an indirect address is not an immutable numeric input.
std::set<int> immutable_units(const Image& img, const Graph& graph,
                              const std::vector<PreloadReport>& words) {
  std::set<int> units;
  for (const auto& [r, values] : evaluate_exact_finite_setup_preload_values(words)) {
    if (!values.empty() && std::all_of(values.begin(), values.end(), [](const auto& value) {
          const auto range = bound_ordinary_decimal(value);
          return range && range->lower >= -1 && range->upper <= 1;
        }))
      units.insert(r);
  }
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (plain_store(c) || c >= 0x70)
      units.erase(c & 15);
    if (c == 0x5d || c == 0x5b || c == 0x58 || c == 0x5a)
      for (int r = 0; r <= 3; ++r)
        units.erase(r);
    if (c >= 0xb0 && c <= 0xbf) {
      const auto aliases = graph.indirect_memory_targets.find(img.index(p));
      if (aliases == graph.indirect_memory_targets.end() || aliases->second.empty())
        return {};
      for (int r : aliases->second)
        units.erase(r);
    }
  }
  return units;
}

// Bound absolute values by powers of ten. Only a fresh 10^[-1,1] also
// proves a lower bound (0.1) for division. Never evaluate with host libm.
bool private_expression(const Image& img, int first, int end, const std::set<int>& units) {
  struct Bound {
    int power = 100;
    bool divisor = false;
  };
  std::array<Bound, 4> stack{};
  for (int p = first; p < end; ++p) {
    const int c = img.op(p);
    if (plain_recall(c)) {
      stack = {units.contains(c & 15) ? Bound{0, false} : Bound{},
               stack[0], stack[1], stack[2]};
      continue;
    }
    if (stack[0].power > 80)
      return false;
    if (c == 0x34 || c == 0x35)
      stack[0] = {c == 0x35 ? 0 : stack[0].power, false};
    else if (c == 0x15 && stack[0].power == 0)
      stack[0] = {1, true};
    else if (c == 0x22)
      stack[0] = {2 * stack[0].power + 1, false};
    else if (c >= 0x10 && c <= 0x13 && stack[1].power <= 80) {
      if (c == 0x13 && !stack[0].divisor)
        return false;
      const int power = c < 0x12 ? std::max(stack[0].power, stack[1].power) + 1
                                 : stack[0].power + stack[1].power + 1;
      stack = {Bound{power, false}, stack[2], stack[3], stack[3]};
    } else
      return false;
    if (stack[0].power > 80)
      return false;
  }
  return true;
}

// Do not merge states at a PC. A return with a different caller may expose
// Y even when the previous caller overwrote the entire stack. The separate
// private_scratch proof excludes hidden-register restoration throughout.
bool continuation_discarded(const Image& img, const Graph& graph, Id state) {
  std::deque<std::pair<Id, int>> queue{{state, 0}};
  std::set<std::pair<Id, int>> seen;
  while (!queue.empty()) {
    const auto [s, depth] = queue.front();
    queue.pop_front();
    if (depth == 4 || !seen.emplace(s, depth).second)
      continue;
    const auto& st = graph.execution_states[s];
    const int pc = st.address, c = img.op(pc);
    if (has_noncanonical_post_layout_counter(st, graph.address_space_model) ||
        img.at(pc).manual_interaction)
      return false;
    if (c == 0x50 && depth >= 2 && continuation_exit(img, pc))
      continue;
    if (plain_store(c) && depth > 0) {
      // The store consumes only the already identical top word.
    } else if (!plain_recall(c) && c != 0x51 && c != 0x52 && c != 0x53)
      return false;
    if (graph.execution_edges[s].empty())
      return false;
    for (const auto& edge : graph.execution_edges[s])
      queue.emplace_back(edge.target_state, depth + (plain_recall(c) ? 1 : 0));
  }
  return true;
}

struct ContinuationBody {
  int entry;
  int end;
};

// Check the complete product outside the borrowed path. At a redirected
// edge follow both straight-line bodies in their actual saved frames and
// require the *same* return successor, not just the same return opcode.
bool matched_continuations(const Image& old, const Image& next, const Graph& before,
                           const Graph& after, ContinuationBody removed,
                           ContinuationBody shared) {
  if (!after.proved || before.external_entries != after.external_entries ||
      before.indirect_flow_targets != after.indirect_flow_targets ||
      before.indirect_memory_targets != after.indirect_memory_targets)
    return false;
  const bool different = removed.end - removed.entry != shared.end - shared.entry;
  const auto& left = before.execution_states;
  const auto& right = after.execution_states;
  using Key = std::pair<int, std::vector<int>>;
  const auto key = [](const auto& s) {
    return Key{s.address, std::vector<int>(s.return_stack.begin(), s.return_stack.end())};
  };
  std::map<Key, Id> lookup;
  for (Id s = 0; s < right.size(); ++s)
    if (!lookup.emplace(key(right[s]), s).second)
      return false;
  const auto walk = [](const Graph& graph, Id s, ContinuationBody body) -> std::optional<Id> {
    for (int p = body.entry; p <= body.end; ++p) {
      const auto& st = graph.execution_states[s];
      if (st.address != p || has_noncanonical_post_layout_counter(st, graph.address_space_model))
        return {};
      if (p == body.end)
        return s;
      const auto& edges = graph.execution_edges[s];
      if (edges.size() != 1 || edges.front().kind != Edge::Fallthrough)
        return {};
      s = edges.front().target_state;
    }
    return {};
  };
  bool reached = false;
  for (Id s = 0; s < left.size(); ++s) {
    const auto& st = left[s];
    if (st.address >= removed.entry)
      continue;
    const auto match = lookup.find(key(st));
    if (match == lookup.end() || right[match->second] != st)
      return false;
    const auto& edges = after.execution_edges[match->second];
    if (edges.size() != before.execution_edges[s].size())
      return false;
    for (auto e : before.execution_edges[s]) {
      const auto& dest = left[e.target_state];
      auto expected = key(dest);
      if (dest.address >= removed.entry) {
        if (dest.address != removed.entry || e.kind != Edge::DirectTarget ||
            !st.operand_item_index || old.code[*st.operand_item_index].formal_opcode ||
            has_noncanonical_post_layout_counter(st, before.address_space_model))
          return false;
        expected.first = shared.entry;
      }
      const auto to = lookup.find(expected);
      if (to == lookup.end())
        return false;
      if (dest.address == removed.entry) {
        const auto& entered = right[to->second];
        if (dest.formal_return_stack != entered.formal_return_stack)
          return false;
        const auto a = walk(before, e.target_state, removed);
        const auto b = walk(after, to->second, shared);
        if (!a || !b)
          return false;
        const auto& out = before.execution_edges[*a];
        const auto& into = after.execution_edges[*b];
        if (old.op(removed.end) == 0x52) {
          if (out.size() != 1 || into.size() != 1 || out.front().kind != Edge::Return ||
              into.front().kind != Edge::Return ||
              left[out.front().target_state] != right[into.front().target_state] ||
              (different && !continuation_discarded(next, after, into.front().target_state)))
            return false;
        } else if (different || !out.empty() || !into.empty())
          return false;
        reached = true;
      }
      e.target_state = to->second;
      if (std::find(edges.begin(), edges.end(), e) == edges.end())
        return false;
    }
  }
  return reached;
}

// Layout of a pair of callers. In the first context we retain the caller
// frame and use its continuation to distinguish retry from completion. In
// the second context the same body is reached by fallthrough with an empty
// stack. The side-space invocation still returns before the ordinary join.
std::optional<LayoutSearchArtifact> phase_placement(const LayoutSearchArtifact &root,
                                                    const PostLayoutControlFlowOptions &control,
                                                    const PayloadSeedDomain &domain,
                                                    const CompileOptions &options,
                                                    bool refine_exponent_band) {
  const Image img(root.items);
  if (!options.ordinary_decimal_keyboard_input || !img.valid)
    return {};
  const auto full = shared_post_layout_control_flow(img.code, control);
  if (!full || !full->proved ||
      shared_helper_dual_mode_closure_rejection_reason(img.code, control.address_space_model))
    return {};
  const auto extraction = paired_regions(img, root, *full, domain);
  if (!extraction)
    return {};
  const auto &a = *extraction;
  const auto model = control.address_space_model;
  const auto &scan = a.scan;
  const int enter = a.entry;
  const int guard = a.guard;
  const int normal_reg = img.op(a.inner) & 15;
  const int latch_reg = img.op(scan.back) & 15;
  const int terminal = a.terminal;
  const int seed = a.seed;
  const int replay = img.dest(guard);
  if (!bounded_remainder(img, a.normal, scan.width) ||
      !tagged(img.at(scan.sample), a.marker + ":divergent-call"))
    return {};
  // Shared and private homes must be disjoint even through an indexed
  // alias. Releasing a word is forbidden when it also owns a data read.
  const std::array homes{a.retry, a.payload, a.selector, a.carrier, normal_reg, latch_reg,
                         scan.x, scan.y, scan.score.home, img.op(a.anchor) & 15};
  const std::set<int> private_homes(homes.begin(), homes.end());
  if (private_homes.size() != homes.size())
    return {};
  for (const auto &[id, targets] : full->indirect_memory_targets) {
    (void)id;
    if (targets.empty())
      return {};
    for (int r : targets)
      if (private_homes.contains(r))
        return {};
  }
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (img.at(p).manual_interaction && p >= a.compare)
      return {};
    if (img.at(p).kind == MachineItemKind::Address && img.label(img.at(p).target) < 0)
      return {};
    if (c == 0x40 + a.carrier || c == 0x60 + a.carrier || c == 0x40 + normal_reg ||
        c == 0x40 + latch_reg)
      return {};
    if (c >= 0x70 && (c & 15) == a.carrier && img.dest(p) != a.normal)
      return {};
    if (c >= 0x70 && (c & 15) == normal_reg && p != a.inner)
      return {};
    if (c >= 0x70 && (c & 15) == latch_reg && img.dest(p) != scan.gate)
      return {};
    if (c == 0x60 + a.payload && p != a.exit && p != a.credit.factor)
      return {};
    if (c == 0x40 + a.payload && p != a.payload_def && p != scan.payload_store)
      return {};
    if (c == 0x60 + a.selector || (c == 0x40 + a.selector && p != a.selector_def && p != a.publish))
      return {};
  }
  const int first = img.op(a.first_call) & 15;
  if (first == normal_reg || first == a.carrier || first == latch_reg)
    return {};
  const auto landing =
      evaluate_indirect_address(reg(a.retry), "0", IndirectOperationKind::Flow, model);
  if (!landing || landing->actual_flow_target != replay)
    return {};
  std::map<int, Id> home;
  for (Id j = 0; j < root.preloads.size(); ++j) {
    const auto &w = root.preloads[j];
    for (int r : {a.carrier, normal_reg, latch_reg})
      if (w.register_name == reg(r)) {
        if (!home.emplace(r, j).second || w.setup_source_line || w.setup_target_name ||
            w.setup_expression || w.setup_expression_text || w.transposed_setup_home ||
            !w.setup_input_values.empty() || w.counts_against_program)
          return {};
      }
  }
  if (home.size() != 3 ||
      !stable_word(a.carrier, root.preloads[home.at(a.carrier)].value, a.normal, model))
    return {};
  // Link the latch directly to the ordinary entry. Moving it pays for
  // the new retry guard without moving the formal fetch footprint.
  const int latch = a.compare + 2 + scan.back - seed;
  if (latch + a.exit - scan.gate + 1 != enter)
    return {};
  auto gate = rebind_stable_preloaded_indirect_flow_selector(
      img.code, root.preloads[home.at(latch_reg)], *full, scan.gate, latch, model, &root.preloads);
  if (!gate || !stable_word(latch_reg, *gate, latch, model))
    return {};
  const auto label = [&](std::string name) {
    while (img.labels.contains(name))
      name += "_";
    return name;
  };
  const auto retry = label("__phase_retry");
  const auto fail = label("__phase_unchanged");
  const auto ret = label("__phase_return");
  const auto &word = root.preloads[home.at(normal_reg)];
  const auto read = img.at(a.inner).indirect_flow_targets;
  if (!read || read->size() != 1)
    return {};
  const int d = img.dest(a.inner);
  const auto op = [](int c) { return MachineItem::op(c, opcode_by_code(c).name); };
  Items prefix;
  auto emit = [&](MachineItem item) -> MachineItem & {
    prefix.push_back(std::move(item));
    return prefix.back();
  };
  const auto labels = [&](int p) {
    for (Id i = img.start[static_cast<Id>(p)]; i < img.index(p); ++i)
      emit(img.code[i]);
  };
  const auto copy = [&](int p) {
    labels(p);
    emit(img.at(p));
  };
  const auto indirect = [&](int c, const std::string &to) -> MachineItem & {
    auto &it = emit(op(c));
    it.indirect_flow_targets = std::vector<IrTarget>{to};
    return it;
  };
  const auto direct = [&](int c, const IrTarget &to) {
    emit(op(c));
    emit(MachineItem::address(to));
  };
  emit(MachineItem::label(ret));
  for (int p = 0; p < a.compare; ++p)
    copy(p);
  indirect(0x90 + a.retry, retry).roles.push_back("phase-retry-branch");
  emit(op(scan.width));
  for (int p = seed; p < scan.back; ++p)
    copy(p);
  for (int p = scan.gate; p <= a.exit; ++p)
    copy(p);
  prefix.back().roles.push_back(a.marker + ":ordinary-1:fallthrough");
  for (int p = enter; p < a.dispatch; ++p)
    copy(p);
  labels(a.dispatch);
  emit(img.at(a.compare)).roles.push_back(a.marker + ":helper-dispatch");
  direct(0x57, fail);
  labels(a.unit);
  // The call disappears, but its body and persistent argument survive.
  // Keep the logical value's origin on the new physical definition and use.
  emit(op(0x60 + a.carrier)).roles.push_back("fused-procedure-entry");
  emit(op(0x0b));
  auto& flip = emit(op(0x40 + a.carrier));
  flip.roles.push_back("phase-sign-orbit");
  flip.source_line = img.at(a.payload_def).source_line;
  if (const auto& source = img.at(a.payload_def).comment; source && source->starts_with("set "))
    flip.comment = source->substr(0, source->find(" from X parameter")) + " as signed coefficient";
  // Select the operation and the word together once all entry PCs are known.
  const auto projection_index = prefix.size();
  emit(op(0x54)); // Patched from the proved (word, projection) pair below.
  for (int p = a.publish; p < terminal; ++p) {
    if (p == a.inner)
      direct(0x53, read->front());
    else
      copy(p);
  }

  // The uncharged normalization procedure and the (possibly terminal)
  // failure continuation are independent movable chains. The nonzero
  // callback borrows the pure arithmetic leaf as its return tail. Solve
  // entry addresses before choosing the word, never round an address
  // to make a product constraint pass.
  const auto saved = prefix;
  enum Part { Normal, Product, Failure };
  std::optional<int> refined_ceiling;
  std::array<Part, 3> order{Normal, Product, Failure};
  std::optional<LayoutSearchArtifact> incumbent;
  do {
    prefix = saved;
    int cells = static_cast<int>(std::count_if(prefix.begin(), prefix.end(), [](const auto &it) {
      return it.kind != MachineItemKind::Label;
    }));
    int normal = -1, update = -1, accumulate = -1;
    for (const auto part : order) {
      if (part == Normal) {
        normal = cells;
        for (int p = a.normal; p < img.size(); ++p)
          copy(p);
        cells += img.size() - a.normal;
      } else if (part == Failure) {
        emit(MachineItem::label(fail));
        emit(img.at(a.retry_def));
        emit(op(0x60 + a.carrier));
        indirect(0x90 + a.carrier, ret);
        emit(op(0x32));
        emit(op(0x0b));
        copy(terminal);
        copy(terminal + 1);
        cells += 7;
      } else {
        update = cells;
        copy(a.update);
        prefix.back().opcode = 0x15;
        prefix.back().mnemonic = opcode_by_code(0x15).name;
        auto& coefficient = emit(op(0x60 + a.carrier));
        coefficient.comment = img.at(a.credit.factor).comment;
        coefficient.source_line = img.at(a.credit.factor).source_line;
        emit(op(0x12));
        emit(op(0x11));
        for (int p = a.credit.write; p < a.normal - 2; ++p)
          copy(p);
        indirect(0x70 + a.carrier, ret);
        copy(a.normal - 1);
        // Four replacement instructions followed by the original store/tail.
        cells += 4 + a.normal - a.credit.write;
        accumulate = cells;
        for (int p = a.accumulate; p < a.update; ++p) {
          if (cells == replay)
            emit(MachineItem::label(retry));
          copy(p);
          ++cells;
        }
      }
    }
    if (cells >= img.size() || accumulate < domain.minimum || accumulate < domain.original ||
        accumulate + 1 != replay || normal < 0 ||
        !stable_word(normal_reg, word.value, normal, model))
      continue;
    if (accumulate > domain.maximum) {
      if (!refine_exponent_band || a.accumulate < domain.minimum ||
          a.accumulate < domain.original || a.accumulate > domain.maximum ||
          accumulate < a.accumulate)
        continue;
      if (!refined_ceiling)
        refined_ceiling = ranked_residue_ceiling(img, root, a, control).value_or(domain.maximum);
      if (accumulate > *refined_ceiling)
        continue;
    }
    for (const auto& choice : phase_charges(a.carrier, a.selector, 0, update, model)) {
      const bool compact = log_unit(choice.initial);
      if (incumbent && !compact) break;
      replace_opcode(prefix[projection_index], choice.opcode);
      auto out = LayoutSearchArtifact{prefix, root.preloads, root.optimizations};
      out.preloads[home.at(a.carrier)].value = choice.initial;
      out.preloads[home.at(latch_reg)].value = *gate;
      for (auto &it : out.items) {
        if (it.kind != MachineItemKind::Op)
          continue;
        if (it.opcode == 0xa0 + a.carrier)
          replace_opcode(it, 0xa0 + normal_reg);
        if (it.opcode >= 0x70 && home.contains(it.opcode & 15) && it.indirect_flow_targets) {
          const int r = it.opcode & 15;
          const int target = r == normal_reg ? normal : (r == latch_reg ? latch : 0);
          it.comment = "preloaded R" + reg(r) + "=" + out.preloads[home.at(r)].value +
                       " indirect-target=" + std::to_string(target);
        }
        if (tagged(it, "selector-sunk-literal-id:" + domain.family))
          std::replace(it.roles.begin(), it.roles.end(),
                       "selector-sunk-literal-value:" + std::to_string(a.accumulate),
                       "selector-sunk-literal-value:" + std::to_string(accumulate));
      }
      auto bound = rebind_layout_search_artifact(std::move(out));
      if (!bound)
        continue;
      const Image next(bound->items);
      if (!next.valid || next.size() != cells ||
          !std::ranges::all_of(a.normalizers, [&](int p) {
            if (next.op(p) == 0x53)
              return p + 1 < next.size() && next.at(p + 1).kind == MachineItemKind::Address &&
                     next.label(next.at(p + 1).target) == normal;
            return next.op(p) == 0xa0 + normal_reg && next.dest(p) == normal;
          }) ||
          next.label(read->front()) < 0 || d <= a.inner || next.op(update) != 0x15 ||
          next.op(accumulate) != 0x15 || next.dest(a.compare) != replay)
        continue;
      // The address set is symbolic, but the literal consumer also records
      // concrete leaves for the final selector consistency proof.
      for (auto &item : bound->items) {
        if (!tagged(item, "late-decimal-selector-consumer") || !item.comment ||
            !item.indirect_flow_targets)
          continue;
        constexpr std::string_view key = "leaf-targets=";
        const auto pos = item.comment->find(key);
        if (pos == std::string::npos)
          continue;
        const auto begin = pos + key.size();
        const auto end = item.comment->find(';', begin);
        std::string names;
        for (const auto &to : *item.indirect_flow_targets) {
          const auto *leaf = std::get_if<std::string>(&to);
          if (!leaf || next.label(to) < 0)
            return {};
          if (!names.empty())
            names += ",";
          names += std::to_string(next.label(to)) + ":" + *leaf;
        }
        item.comment->replace(begin, end == std::string::npos ? end : end - begin, names);
      }
      const auto cfg = shared_post_layout_control_flow(bound->items, control);
      if (!cfg || !cfg->proved)
        continue;
      const auto projection = shared_selector_consistent_execution_graph(
          bound->items, cfg, 20000, SelectorLiteralTransport::ProveStableBranches);
      if (!projection || !projection->proved)
        continue;
      if (accumulate > domain.maximum)
        bound->optimizations.push_back(
            {"ranked-bank-residue-bound",
             "Bounded each indexed debit between strict progress edges. Nonnegative residues "
             "refine the reduction's exponent-band ceiling from " + std::to_string(domain.maximum) +
             " to " + std::to_string(*refined_ceiling) + "."});
      bound->optimizations.push_back(
          {"joint-phase-continuation-layout",
           "Threaded a returning and a falling-through update through a signed coefficient; "
           "solved its right product, zero transfer, trigonometric selector, loop latch and "
           "translated reduction seed in a single placement."});
      // A compact arm may impose a different projection and hence a different
      // order. Do not stop at the first viable geometry.
      if (compact) {
        if (auto folded = fold_terminal_log(*bound, next, control))
          return folded;
      }
      if (!incumbent)
        incumbent = std::move(bound);
    }
  } while (std::next_permutation(order.begin(), order.end()));
  return incumbent;
}

} // namespace


namespace {

// A price-neutral exchange in the interior (one short call buys one
// caller-side reload) can expose a whole private exit for sharing. No
// relative order between the call, the phase store and the exit is assumed.
struct PhaseArm {
  int guard, invoke, retry, entry, carrier, projection;
  int failure, reload, finish;
  CallbackJoin join;
};

struct TailExchange {
  PhaseArm arm;
  int call, donor, fallback, displaced, call_target;
  bool wraps;
};

const PreloadReport* unique_word(const std::vector<PreloadReport>& words, int r) {
  const PreloadReport* found = nullptr;
  for (const auto& w : words) {
    if (w.register_name != reg(r))
      continue;
    if (found || w.counts_against_program || w.setup_source_line || w.setup_target_name ||
        w.setup_expression || w.setup_expression_text || w.transposed_setup_home ||
        !w.setup_input_values.empty())
      return nullptr;
    found = &w;
  }
  return found;
}

std::string selector_fraction(const std::string& prefix, int target) {
  return prefix.substr(2, 1) + "." + prefix.substr(3) +
         std::to_string(100 + target).substr(1) + "E-1";
}

// This is a separate observation from the rounded accumulator: the
// displaced selector is used by floor(10^(index * coefficient)). Bound
// every truncation over the full suffix interval, including tenths.
bool constant_floor_cells(const std::string& prefix, int width) {
  // The exponent is one decimal instruction. The floor proof below must
  // succeed at every position; its input is not limited to a particular grid.
  if (prefix.size() != 8 || !prefix.starts_with("0.") || width < 1 || width > 9 ||
      prefix.find_first_not_of("0123456789", 2) != std::string::npos)
    return false;
  const int base = std::stoi(prefix.substr(2));
  constexpr std::array<int, 10> log10_millionths{
      0, 301030, 477121, 602060, 698970, 778151, 845098, 903090, 954243, 1000000};
  for (int k = 1; k <= 10 * width; ++k) {
    bool found = false;
    for (Id d = 1; d < log10_millionths.size(); ++d)
      if (base * k > 10 * (log10_millionths[d - 1] + 4) &&
          (base + 1) * k < 10 * (log10_millionths[d] - 4))
        found = true;
    if (!found)
      return false;
  }
  return true;
}



std::optional<PhaseArm> phase_arm(const Image& img, const Graph& graph, const PhaseEdges& edges,
                                  const SignOrbit& orbit, bool compact) {
  const int guard = edges.input(img, orbit.read);
  const int projection = edges.consumer(img, orbit.flip);
  const int entry = edges.consumer(img, projection);
  const int failure = edges.target(guard);
  const int continuation = edges.caller(guard);
  if (img.op(guard) != 0x57 || !signed_projection(img.op(projection)) ||
      !plain_store(img.op(entry)) || !exclusive_interior(img, graph, orbit.read, entry - 1) ||
      failure < 0 || !plain_store(img.op(failure)) || continuation < 1 ||
      img.at(guard + 1).kind != MachineItemKind::Address ||
      img.label(img.at(guard + 1).target) != failure)
    return {};
  const int retry = compact ? edges.after(continuation) : continuation;
  const int reload = compact ? continuation : edges.after(failure);
  const int finish = compact ? -1 : edges.after(reload);
  // Bind the call by the frame it pushes, not by a physical neighbour.
  int invoke = -1;
  for (Id s = 0; s < graph.execution_states.size(); ++s) {
    const auto& from = graph.execution_states[s];
    if (!from.return_stack.empty()) continue;
    for (const auto& edge : graph.execution_edges[s]) {
      const auto& to = graph.execution_states[edge.target_state];
      if (to.return_stack.size() != 1 || to.return_stack.back() != continuation) continue;
      if (invoke >= 0 && invoke != from.address) return {};
      invoke = from.address;
    }
  }
  if (img.op(invoke) < 0xa7 || img.op(invoke) > 0xae || img.dest(invoke) < 0 ||
      img.op(retry) < 0x90 || img.op(retry) > 0x93 || img.op(reload) != 0x60 + orbit.carrier ||
      !img.unlabelled(retry) || !img.unlabelled(reload) || img.at(retry).manual_interaction ||
      img.at(reload).manual_interaction || img.at(failure).manual_interaction ||
      (!compact && (img.op(finish) != 0x52 || !exclusive_interior(img, graph, failure, finish))) ||
      (compact && !exclusive_interior(img, graph, reload, retry)))
    return {};
  const auto join = callback_join(img, edges, retry);
  if (!join || img.op(join->report) != img.op(failure) ||
      (compact ? join->report != failure
               : (join->report == failure || !img.unlabelled(join->report) ||
                  img.op(join->split) != 0x70 + orbit.carrier || img.dest(join->split) != 0)))
    return {};
  // The reload is private to the original caller, even if a different
  // call happens to have the same continuation address in a dark space.
  bool returned = false;
  for (const auto& ext : graph.external_entries)
    if (ext.entry.address == continuation || ext.entry.address == failure)
      return {};
  for (Id s = 0; s < graph.execution_states.size(); ++s) {
    const auto& from = graph.execution_states[s];
    for (const auto& edge : graph.execution_edges[s]) {
      const auto& to = graph.execution_states[edge.target_state];
      if (to.address == continuation) {
        if (edge.kind != Edge::Return || from.return_stack.size() != 1 ||
            from.return_stack.back() != continuation || !to.return_stack.empty())
          return {};
        returned = true;
      }
      if (to.address == failure && from.address != guard &&
          (!compact || from.address != join->split || edge.kind != Edge::Fallthrough))
        return {};
    }
  }
  if (!returned)
    return {};
  return PhaseArm{guard, invoke, retry, entry, orbit.carrier, projection, failure, reload, finish, *join};
}

// Every read of a displaced address has to move as a group. In particular
// the two tests of one reduction need not be adjacent or even be tests of
// the same kind. A polymorphic target or a memory alias is not transferable.
std::optional<int> flow_home(const Image& img, const Graph& graph, int home) {
  int target = -1;
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (c == 0x40 + home)
      return {};
    if (c < 0x70 || (c & 15) != home)
      continue;
    if ((c >> 4) == 11 || (c >> 4) == 13 || img.dest(p) < 0 ||
        (target != -1 && target != img.dest(p)))
      return {};
    target = img.dest(p);
  }
  for (const auto& [id, aliases] : graph.indirect_memory_targets) {
    (void)id;
    if (aliases.empty() || std::find(aliases.begin(), aliases.end(), home) != aliases.end())
      return {};
  }
  return target >= 0 ? std::optional<int>{target} : std::nullopt;
}

std::vector<TailExchange> exchange_plans(const Image& img, const Graph& graph,
                                         const std::vector<PreloadReport>& words,
                                         const PhaseArm& arm, const SignOrbit& orbit,
                                         bool compact) {
  std::vector<TailExchange> plans;
  const auto model = graph.address_space_model;
  const int limit = official_program_step_limit(model);
  const auto* carrier = unique_word(words, arm.carrier);
  if (!carrier || carrier->value.size() < 2 || carrier->value[0] != '-' ||
      carrier->value[1] < 'A' || carrier->value[1] > 'D')
    return plans;
  const auto initial = carrier->value.substr(0, 2) + "E-2";
  if (!compact && (carrier->value != initial || orbit.target != 0))
    return plans;
  std::vector<int> fallbacks;
  for (int r = 7; r <= 14; ++r) {
    if (r == arm.carrier || (compact && img.op(arm.join.split) != 0x70 + r))
      continue;
    const auto* word = unique_word(words, r);
    const auto leaf = flow_home(img, graph, r);
    if (!word || !leaf || !stable_word(r, word->value, *leaf, model) ||
        !remainder_width(img, *leaf))
      continue;
    fallbacks.push_back(r);
  }

  // Enumerate the legal short-call resources, not just the call that
  // originally produced the charge. The operand of a side-entry call
  // cannot be replaced by a canonical register address.
  for (int donor = 7; donor <= 14; ++donor) {
    const auto* word = unique_word(words, donor);
    if (donor == arm.carrier || !word || !word->retunable_natural_fractional_prefix)
      continue;
    const auto& prefix = *word->retunable_natural_fractional_prefix;
    const auto target = flow_home(img, graph, donor);
    if (!target || *target > 99 || prefix.size() != 8 ||
        word->value != selector_fraction(prefix, *target) ||
        !stable_word(donor, word->value, *target, model))
      continue;
    const int displaced = compact ? orbit.target : *target;
    if (displaced < 0 || displaced > 99)
      continue;
    const auto combined = carrier->value.substr(0, 2) + ".F0000" +
                          std::to_string(100 + displaced).substr(1) + "E-2";
    if (compact && (!decode_addressed_decade(combined) || carrier->value != combined))
      continue;
    for (int pc = 0; pc < img.size(); ++pc) {
      int dest = -1;
      if (compact) {
        if (img.op(pc) != 0xa0 + donor)
          continue;
        dest = img.dest(pc);
      } else {
        if (img.op(pc) != 0x53 || pc + 1 >= img.size() || !img.unlabelled(pc + 1) ||
            img.at(pc + 1).kind != MachineItemKind::Address || img.at(pc + 1).formal_opcode ||
            img.at(pc + 1).manual_interaction)
          continue;
        dest = img.label(img.at(pc + 1).target);
      }
      if (dest < 0 || img.at(pc).manual_interaction ||
          (compact && (dest > 99 || !stable_word(donor, selector_fraction(prefix, dest), dest, model))))
        continue;
      for (int fallback : fallbacks) {
        if (fallback == donor)
          continue;
        plans.push_back({arm, pc, donor, fallback, displaced, dest,
                         compact && img.size() == limit && img.op(img.size() - 1) != 0x52});
      }
    }
  }
  return plans;
}

// Emit in both directions. The inverse is used by the final verifier
// and derives its choices from the delivered operands, never a saved PC.
std::optional<LayoutSearchArtifact> exchange_tail(const Image& img,
    const std::vector<PreloadReport>& words, const TailExchange& plan, bool undo,
    const Graph& graph, int& relocated_entry, int projection_target = -1) {
  const auto model = graph.address_space_model;
  const auto& arm = plan.arm;
  const auto& dest = img.at(arm.guard + 1).target;
  if (!std::holds_alternative<std::string>(dest) || img.op(0) != 0x52 || img.unlabelled(0))
    return {};
  const auto& name = std::get<std::string>(dest);
  const auto& zero = img.code[img.start[0]].name;
  LayoutSearchArtifact out{{}, words, {}};
  std::optional<IrTarget> alternative;
  if (!undo) {
    for (int p = 0; p < img.size(); ++p)
      if (img.op(p) >= 0x70 && (img.op(p) & 15) == plan.fallback && img.dest(p) >= 0) {
        alternative = img.at(p).indirect_flow_targets->front();
        break;
      }
    if (!alternative)
      return {};
  }
  const int from = undo ? arm.carrier : plan.donor;
  const int to = undo ? plan.donor : arm.carrier;
  const auto ret = [] { return MachineItem::op(0x52, opcode_by_code(0x52).name); };
  std::vector<int> relocated(img.command.size(), -1);
  int address = 0;
  bool moved = false;
  for (int p = 0; p < img.size(); ++p) {
    if (undo && p == arm.reload)
      continue;
    if (!undo && p == arm.failure) {
      // Only a private entry may disappear, including its sole label.
      if (img.start[static_cast<Id>(p)] + 1 != img.index(p) || img.code[img.start[static_cast<Id>(p)]].name != name)
        return {};
      p = arm.finish;
      continue;
    }
    if (!undo && p == arm.retry) {
      out.items.push_back(img.at(arm.reload));
      ++address;
    }
    if (!undo && p == arm.join.report)
      out.items.push_back(MachineItem::label(name));
    for (Id j = img.start[static_cast<Id>(p)]; j < img.index(p); ++j) {
      if (undo && p == arm.join.report && img.code[j].name == name)
        continue;
      out.items.push_back(img.code[j]);
    }
    auto item = img.at(p);
    const int c = img.op(p);
    relocated[static_cast<Id>(p)] = address++;
    if (p == plan.call) {
      item.opcode = undo ? 0x53 : 0xa0 + plan.donor;
      item.mnemonic = opcode_by_code(item.opcode).name;
      if (undo) {
        const auto label = item.indirect_flow_targets->front();
        item.indirect_flow_targets.reset();
        out.items.push_back(std::move(item));
        out.items.push_back(MachineItem::address(label));
        ++address;
        continue;
      }
      item.indirect_flow_targets = std::vector<IrTarget>{img.at(p + 1).target};
      ++p;
    } else if (p == arm.join.split) {
      replace_opcode(item, 0x70 + (undo ? arm.carrier : plan.fallback));
      item.indirect_flow_targets = std::vector<IrTarget>{undo ? IrTarget{zero} : *alternative};
    } else if (c >= 0x70 && (c & 15) == from) {
      if (img.dest(p) != plan.displaced)
        return {};
      replace_opcode(item, (c & 0xf0) + to);
      moved = true;
    } else if (c >= 0x70 && (c & 15) == to) {
      return {};
    }
    out.items.push_back(std::move(item));
  }
  if (!moved)
    return {};

  const auto placed = [&](int pc) {
    return pc >= 0 && pc < img.size() ? relocated[static_cast<Id>(pc)] : -1;
  };
  // This entry also has a runtime numeric charge. No immutable preload
  // can relocate the other path that underflows into its continuation.
  if (placed(arm.join.power) != arm.join.power)
    return {};
  const int call_target = placed(plan.call_target);
  const int displaced = placed(plan.displaced);
  const int selector_target = undo ? displaced : call_target;
  if (call_target < 0 || displaced < 0 || displaced > 99 || selector_target > 99)
    return {};

  std::map<int, int> destinations;
  for (int p = 0; p < img.size(); ++p) {
    const auto& item = img.at(p);
    if (item.kind == MachineItemKind::Address) {
      // Numeric operands have no relocatable identity. A side entry is
      // more than a PC: its counter controls the following instruction.
      if (!std::holds_alternative<std::string>(item.target))
        return {};
      if (item.formal_opcode) {
        const int pinned = img.label(item.target);
        if (pinned < 0 || placed(pinned) != pinned)
          return {};
      }
    }
    if (!item.indirect_flow_targets)
      continue;
    for (const auto& target : *item.indirect_flow_targets) {
      const int before = img.label(target), after = placed(before);
      if (after < 0)
        return {};
      if (after == before)
        continue;
      const int home = img.op(p) & 15;
      // These uses have changed carriers or become an ordinary direct
      // call. Their two new encodings are checked together below.
      if (home == from || (undo && p == plan.call))
        continue;
      if (item.indirect_flow_targets->size() != 1 || home == to)
        return {};
      const auto [it, fresh] = destinations.emplace(home, after);
      if (!fresh && it->second != after)
        return {};
    }
  }
  if (!destinations.empty()) {
    auto adjusted = relocate_stable_flow_words({img.code, words, {}}, graph, destinations);
    if (!adjusted)
      return {};
    out.preloads = std::move(*adjusted);
  }
  for (auto& w : out.preloads) {
    if (w.register_name == reg(arm.carrier)) {
      const auto seed = w.value.substr(0, 2);
      w.value = seed + "E-2";
      if (!undo) {
        w.value = seed + ".F0000" + std::to_string(100 + displaced).substr(1) + "E-2";
        if (!decode_addressed_decade(w.value) ||
            !stable_word(arm.carrier, w.value, displaced, model) ||
            !stable_word(arm.carrier, w.value.substr(1), displaced, model))
          return {};
      }
    }
    if (w.register_name == reg(plan.donor)) {
      w.value = selector_fraction(*w.retunable_natural_fractional_prefix, selector_target);
      if (!stable_word(plan.donor, w.value, selector_target, model))
        return {};
    }
  }
  relocated_entry = placed(arm.entry);
  if (relocated_entry < 0)
    return {};
  if (!undo) {
    const auto* packed = unique_word(out.preloads, arm.carrier);
    const auto* raw = unique_word(words, arm.carrier);
    const int projected = placed(arm.projection);
    if (!packed || !raw || projected < 0 || projection_target < 0) return {};
    const int selector = img.op(arm.entry) & 15;
    const auto compatible = [&](const SignedProjection& projection) {
      return addressed_phase_target(projection, selector, packed->value, projection_target, model) &&
             raw_phase_target(projection, arm.carrier, selector, raw->value, 0,
                              projection_target, model);
    };
    const auto* original = signed_projection(img.op(arm.projection));
    if (!original || !compatible(*original)) {
      const auto choice = std::ranges::find_if(signed_projections, compatible);
      if (choice == signed_projections.end()) return {};
      const Image packed_code(out.items);
      if (!packed_code.valid || packed_code.op(projected) != img.op(arm.projection)) return {};
      replace_opcode(out.items[packed_code.index(projected)], choice->opcode);
    }
  }

  if (undo) {
    if (plan.wraps)
      out.items.push_back(ret());
    out.items.push_back(MachineItem::label(name));
    out.items.push_back(img.at(arm.join.report));
    out.items.push_back(img.at(arm.reload));
    out.items.push_back(ret());
  } else {
    // Removing the private arm does not require a wrapping PC. Only
    // price a further cell if its actual physical successor is the
    // common return. The product graph checks that alias below.
    const Image next(out.items);
    const int last = next.size() - 1;
    if (!next.valid || next.op(last) != 0x52)
      return {};
    if (last == official_program_step_limit(model) && next.unlabelled(last) &&
        !next.at(last).manual_interaction && next.at(last).roles.empty() &&
        next.at(last).semantic_call_origins.empty())
      out.items.pop_back();
  }
  return out;
}

// Work backwards from a *use*, through every matched caller. A range
// alone is not a lattice proof: normalized fractions and descending
// integer counters have different legal successors at FL.
struct ExponentOrigins {
  const Image& img;
  const Graph& flow;
  const std::vector<std::vector<Id>>& pred;
  const std::vector<bool>& external;
  const std::vector<bool>& lift;
  int width;
  std::map<int, int> normalized;
  std::set<int> aliased;

  // Return the instruction producing a stack lane, not the name of a
  // register guessed from the caller. A remainder result is a value in
  // its own right and need never have been stored.
  std::optional<Id> origin(Id at, int depth) const {
    for (Id n = 0; n < pred.size(); ++n) {
      if (external[at] || pred[at].size() != 1)
        return {};
      at = pred[at].front();
      const int pc = flow.execution_states[at].address, op = img.op(pc);
      if (const auto end = normalized.find(pc); end != normalized.end()) {
        if (!depth)
          return at;
        // The value proof certifies (X,Y,Z,T) -> (residue,Y,Z,Z).
        // Skip the whole block rather than rediscovering a particular
        // sequence of pushes and pops from its final multiply.
        depth = std::min(depth, 2);
        while (flow.execution_states[at].address > end->second) {
          if (external[at] || pred[at].size() != 1)
            return {};
          const auto previous = pred[at].front();
          if (flow.execution_states[previous].address + 1 != flow.execution_states[at].address)
            return {};
          at = previous;
        }
        continue;
      }
      if (plain_recall(op) || (op >= 0 && op <= 9 && lift.at(at))) {
        if (!depth)
          return at;
        --depth;
      } else if (op == 0x10 || op == 0x11 || op == 0x12 || op == 0x13) {
        if (!depth)
          return at;
        if (++depth > 3)
          return {};
      } else if (op == 0x0b || op == 0x34 || op == 0x35) {
        if (!depth)
          return {};
      } else if (op != 0x53 && op != 0x52 && op != 0x54 && !(op >= 0xa7 && op <= 0xae) &&
                 !(op >= 0x87 && op <= 0x8e))
        return {};
    }
    return {};
  }

  bool admitted(Id producer) const {
    const auto& states = flow.execution_states;
    const int pc = states[producer].address;
    if (normalized.contains(pc))
      return true;
    const int op = img.op(pc), home = op & 15;
    if (op > 0 && op <= width && lift.at(producer))
      return true;
    if (!plain_recall(op) || aliased.contains(home))
      return false;
    constexpr std::array<int, 4> count{0x5d, 0x5b, 0x58, 0x5a};
    using Demand = std::pair<Id, bool>;
    std::set<Demand> seen;
    std::vector<Demand> todo{{producer, false}};
    bool seeded = false;
    while (!todo.empty()) {
      const auto [use, integral] = todo.back();
      todo.pop_back();
      if (!seen.emplace(use, integral).second)
        continue;
      if (external[use] || pred[use].empty())
        return false;
      for (const auto def : pred[use]) {
        const int c = img.op(states[def].address);
        if (c == 0x40 + home) {
          if (external[def] || pred[def].empty())
            return false;
          for (const auto source : pred[def]) {
            const int where = states[source].address, value = img.op(where);
            // The return may carry join labels. It still has to receive
            // this result on every incoming edge of this exact frame.
            if (!integral && value == 0x52 && !external[source] && !pred[source].empty() &&
                std::all_of(pred[source].begin(), pred[source].end(), [&](Id previous) {
                  return normalized.contains(states[previous].address) &&
                         states[previous].address + 1 == where;
                }))
              continue;
            if (value < 1 || value > width || external[source] || pred[source].empty())
              return false;
            // Do not mistake the tail of a multi-digit literal for a seed.
            if (!lift.at(source))
              for (const auto previous : pred[source]) {
                const int before = img.op(states[previous].address);
                if (!plain_store(before) && !indirect_condition(before) &&
                    std::find(count.begin(), count.end(), before) == count.end())
                  return false;
              }
          }
          seeded = true;
        } else if (home < 4 && c == count[static_cast<Id>(home)]) {
          for (const auto& edge : flow.execution_edges[def])
            if (edge.target_state == use && edge.kind != Edge::DirectTarget)
              return false;
          todo.emplace_back(def, true);
        } else {
          if (c >= 0x70 && (c & 15) == home && home <= 6)
            return false;
          todo.emplace_back(def, integral);
        }
      }
    }
    return seeded;
  }
};

// The only permitted ordinary observation of a retuned word is a
// truncated exponential with an independently certified multiplier.
// Either operand order is legal. No property of a particular mask,
// its uses, or the distance to the next loop latch participates.
bool floor_consumers(const ExponentOrigins& origins, const PhaseEdges& edges,
                     int donor, const std::string& prefix) {
  const auto& img = origins.img;
  if (!constant_floor_cells(prefix, origins.width))
    return false;
  for (int p = 0; p < img.size(); ++p) {
    if (img.op(p) != 0x60 + donor)
      continue;
    const auto prove = [&](int start) {
      return detail::IndexedValueFlow::floor_product(
          start, p, img.size(),
          [&](int pc) { return img.op(pc) < 0 || img.at(pc).manual_interaction ? -1 : img.op(pc); },
          [&](int pc) { return edges.after(pc); });
    };
    auto use = prove(p);
    if (!use) {
      int previous = edges.input(img, p);
      while (img.op(previous) == 0x14)
        previous = edges.input(img, previous);
      if (plain_recall(img.op(previous))) use = prove(previous);
    }
    if (!use || !exclusive_interior(img, origins.flow, std::min(p, use->factor), use->floor))
      return false;
    const int factor = use->factor;
    bool observed = false;
    for (Id s = 0; s < origins.flow.execution_states.size(); ++s) {
      if (origins.flow.execution_states[s].address != factor)
        continue;
      if (!origins.admitted(s))
        return false;
      observed = true;
    }
    if (!observed)
      return false;
  }
  return true;
}

// Prove a unit of progress *between* identical debits, rather than
// multiplying the rank by the size of the whole indexed bank. Resolve
// both operands and the post-mutation register in each matched frame.
bool rounded_indexed_updates(const Image& img, const Graph& flow,
                              const std::vector<bool>& lift,
                              const std::vector<PreloadReport>& words,
                              const std::string& replacement, int exponent,
                              const PhaseEdges& edges, const TailExchange& plan) {
  const auto& arm = plan.arm;
  const int guard = arm.guard, normal = img.dest(arm.join.split);
  const auto negative = std::string_view(replacement);
  if (!negative.starts_with('-'))
    return false;
  const auto positive = negative.substr(1);
  const int width = remainder_width(img, normal);
  const auto update = masked_debit(img, flow, edges, exponent, arm.carrier, arm.join.split);
  if (!width || !update || img.op(update->write) > 0xb3) return false;
  const int write = update->write;
  const int pointer = img.op(write) & 15;
  const int crossing = edges.after(guard);
  const auto progress = prove_post_layout_monotone_progress(img.code, flow, lift, words, 200000);
  if (!progress.witness || progress.exhausted)
    return false;
  const auto& rank = *progress.witness;
  const auto& states = flow.execution_states;
  if (rank.maximum_traversals > 1000 || states[rank.source_state].address != guard ||
      states[rank.target_state].address != crossing || rank.update_states.empty())
    return false;
  int combine = edges.before(guard);
  while (combine >= 0 && img.op(combine) != 0x38)
    combine = edges.before(combine);
  const auto store = detail::IndexedValueFlow::union_store(
      combine, guard, rank.register_index, pointer, img.size(),
      [&](int p) { return img.op(p) < 0 || img.at(p).manual_interaction ? -1 : img.op(p); },
      [&](int p) { return edges.after(p); });
  if (!store || !exclusive_interior(img, flow, combine, guard) ||
      std::ranges::any_of(rank.update_states, [&](Id s) { return states.at(s).address != *store; }))
    return false;
  const int rank_store = *store;
  const auto initial = evaluate_exact_finite_setup_preload_values(words);
  const auto targets = flow.indirect_memory_targets.find(img.index(write));
  if (targets == flow.indirect_memory_targets.end() || targets->second.empty())
    return false;
  const auto external = resolve_post_layout_external_entry_contexts(flow);
  if (!external)
    return false;
  std::vector<std::vector<Id>> pred(states.size());
  for (Id s = 0; s < states.size(); ++s)
    for (const auto& edge : flow.execution_edges[s])
      pred[edge.target_state].push_back(s);

  ExponentOrigins origins{img, flow, pred, external->external, lift, width, {}, {}};
  for (int p = 0; p < img.size(); ++p) {
    int ret = -1;
    if (bounded_remainder_at(img, p, width, &ret) && exclusive_interior(img, flow, p, ret - 1))
      origins.normalized.emplace(ret - 1, p);
  }
  for (const auto& [id, aliases] : flow.indirect_memory_targets) {
    (void)id;
    if (aliases.empty())
      return false;
    origins.aliased.insert(aliases.begin(), aliases.end());
  }
  const auto* donor = unique_word(words, plan.donor);
  if (!donor || !donor->retunable_natural_fractional_prefix ||
      !floor_consumers(origins, edges, plan.donor, *donor->retunable_natural_fractional_prefix))
    return false;

  const auto facts = prove_post_layout_bank_stack_numeric_values(
      img.code, flow, lift, img.command, words, 400000,
      NumericRangeInputPolicy::ValidatedOrdinaryDecimalInput);
  if (facts.exhausted)
    return false;
  // A second definition of the charge may be a literal, a recall or
  // a computed value. Prove its actual value on each incoming call.
  bool charged = false;
  for (Id s = 0; s < states.size(); ++s) {
    if (states[s].address != arm.entry)
      continue;
    if (external->external[s] || pred[s].empty())
      return false;
    for (const auto source : pred[s]) {
      const int pc = states[source].address;
      if (pc == edges.before(arm.entry))
        continue;
      const auto x = facts.x_before_state.find(source);
      if (x == facts.x_before_state.end() || !x->second.integral ||
          x->second.lower != arm.join.power || x->second.upper != arm.join.power ||
          (img.op(pc) != 0x53 && (img.op(pc) >> 4) != 10))
        return false;
      charged = true;
    }
  }
  if (!charged)
    return false;
  std::map<int, std::set<Id>> visits;
  for (Id s = 0; s < states.size(); ++s) {
    if (states[s].address != write)
      continue;
    const auto at = facts.memory_selector_before_state.find(s);
    if (at == facts.memory_selector_before_state.end())
      return false;
    const auto& word = at->second;
    int bank = -1;
    if (word.normalized_or_payload)
      bank = 7; // A canonical logical result starts with 8; predecrement.
    else if (word.integer_selector_word && word.range && word.range->integral &&
             word.range->lower == word.range->upper) {
      const auto resolved = evaluate_indirect_address(
          reg(pointer), std::to_string(word.range->lower), IndirectOperationKind::Memory,
          flow.address_space_model);
      if (resolved && resolved->memory_target)
        bank = *resolved->memory_target;
    }
    if (bank < 4 || bank >= 15 || !initial.contains(bank) || initial.at(bank).empty() ||
        std::find(targets->second.begin(), targets->second.end(), bank) == targets->second.end())
      return false;
    Id entry = s;
    while (states[entry].address != exponent) {
      if (external->external[entry] || pred[entry].size() != 1)
        return false;
      const auto previous = pred[entry].front();
      if (edges.after(states[previous].address) != states[entry].address)
        return false;
      entry = previous;
    }
    const auto arg = origins.origin(entry, 0);
    const auto accumulator = origins.origin(entry, 1);
    if (!arg || !origins.admitted(*arg) || !accumulator ||
        img.op(states[*accumulator].address) != 0x60 + bank)
      return false;
    visits[bank].insert(s);
  }
  if (visits.size() != targets->second.size())
    return false;
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if ((c == 0x40 + rank.register_index && p != rank_store) ||
        visits.contains(rank.register_index) ||
        ((plain_store(c) || (c >= 0x70 && (c & 15) <= 6)) && visits.contains(c & 15)) ||
        ((c >> 4) == 11 && p != write))
      return false;
  }
  for (const auto& [bank, starts] : visits) {
    std::deque<Id> todo(starts.begin(), starts.end());
    std::set<Id> seen;
    while (!todo.empty()) {
      const Id s = todo.front();
      todo.pop_front();
      if (!seen.insert(s).second)
        continue;
      for (const auto& edge : flow.execution_edges[s]) {
        // A witness names one return context. All frames execute the
        // same OR, unique store and comparison against the retained old
        // word. Every nonzero arm costs at least one of the SAME 28 bits.
        if (states[s].address == guard && states[edge.target_state].address == crossing &&
            edge.kind == rank.edge_kind)
          continue;
        if (starts.contains(edge.target_state))
          return false;
        todo.push_back(edge.target_state);
      }
    }
    // One update before the first crossing, and one spare unit per
    // step for both product rounding and alignment in the accumulator.
    long long magnitude = 1;
    for (int digit = 1; digit < width; ++digit) magnitude *= 10;
    const auto drift = (static_cast<long long>(std::max<Id>(rank.maximum_traversals, 29)) + 1) *
                       (magnitude + 1);
    for (const auto& seed : initial.at(bank)) {
      const auto bound = bound_ordinary_decimal(seed);
      if (!bound || bound->lower < 10000 || bound->upper >= 100000 ||
          !preserves_rounded_decade_update(negative, width, bound->lower - drift,
                                           bound->upper + drift) ||
          !preserves_rounded_decade_update(positive, width, bound->lower - drift,
                                           bound->upper + drift))
        return false;
    }
  }
  return !visits.empty();
}

// Check the real wrap, not an imaginary return past the end of RAM.
// The dark entry at zero and the ordinary start have distinct counters.
bool matched_boundary(const Image& img, const Graph& graph, const TailExchange& t) {
  const int limit = official_program_step_limit(graph.address_space_model);
  if (!graph.empty_return_target || graph.empty_return_target->address != 1 ||
      (t.wraps && img.size() != limit))
    return false;
  const int wrap = formal_address_successor_opcode(
      official_address_to_opcode(limit - 1, graph.address_space_model));
  const int last = img.size() - 1;
  if (!t.wraps && img.op(last) != 0x52)
    return false;
  bool framed = false, bare = false;
  for (Id s = 0; s < graph.execution_states.size(); ++s) {
    const auto& state = graph.execution_states[s];
    const auto& out = graph.execution_edges[s];
    if (state.address == t.arm.retry && (!state.return_stack.empty() || out.size() != 2))
      return false;
    if (state.address != last)
      continue;
    if (out.size() != 1 || (t.wraps && out.front().kind != Edge::Fallthrough) ||
        has_noncanonical_post_layout_counter(state, graph.address_space_model))
      return false;
    const auto next = t.wraps ? out.front().target_state : s;
    const auto& at = graph.execution_states[next];
    const auto& returns = graph.execution_edges[next];
    if ((t.wraps && (at.address != 0 || at.formal_opcode != wrap)) ||
        at.return_stack != state.return_stack ||
        at.formal_return_stack != state.formal_return_stack || returns.size() != 1 ||
        returns.front().kind != Edge::Return)
      return false;
    const auto& frame = at.return_stack;
    const int pc = frame.empty() ? graph.empty_return_target->address : frame.back();
    if (frame.empty()) {
      bare = true;
    } else {
      framed = true;
    }
    const auto& to = graph.execution_states[returns.front().target_state];
    if (to.address != pc || to.return_stack.size() != (frame.empty() ? 0U : frame.size() - 1) ||
        !std::equal(to.return_stack.begin(), to.return_stack.end(), frame.begin()))
      return false;
  }
  return bare && framed;
}

// The scratch used for a last-nibble borrow must be dead even on a
// manual entry. Do not rely on the allocator's "free" register map.
bool uninitialized_scratch(const Image& img, const Graph& graph,
                            const std::vector<PreloadReport>& words, int scratch) {
  for (const auto& w : words)
    if (w.register_name == reg(scratch))
      return false;
  const auto external = resolve_post_layout_external_entry_contexts(graph);
  if (!external)
    return false;
  std::vector<Id> todo;
  for (Id s = 0; s < graph.execution_states.size(); ++s)
    if (external->external[s])
      todo.push_back(s);
  std::set<Id> seen;
  constexpr std::array<int, 4> count{0x5d, 0x5b, 0x58, 0x5a};
  while (!todo.empty()) {
    const auto s = todo.back();
    todo.pop_back();
    if (!seen.insert(s).second)
      continue;
    const int c = img.op(graph.execution_states[s].address);
    if (c == 0x40 + scratch)
      continue;
    if (c == 0x60 + scratch || c == count[static_cast<Id>(scratch)] ||
        (c >= 0x70 && (c & 15) == scratch) || (c >> 4) == 13)
      return false;
    for (const auto& edge : graph.execution_edges[s])
      todo.push_back(edge.target_state);
  }
  return !seen.empty();
}

// Verify the compact form by expanding its *actual* operands into the
// ordinary phase proof. This reconstructs the original empty/nonempty
// continuations and their caller frames without trusting any saved PC,
// candidate flag, or pointer into an earlier compiler artifact.
std::optional<UnitSelectorEntryProof> verify_tail_plan(
    const Image& img, const CompileResult& delivered, const Graph& graph, const Graph& flow,
    const std::vector<bool>& lift, const PhaseEdges& edges, const SignOrbit& orbit,
    const TailExchange& plan, int selector) {
  const auto model = graph.address_space_model;
  const auto& arm = plan.arm;
  if (!matched_boundary(img, graph, plan) ||
      (plan.displaced % 10 == 9 && !uninitialized_scratch(img, graph, delivered.preloads, 0)))
    return {};
  int old_entry = -1;
  auto expanded = exchange_tail(img, delivered.preloads, plan, true, graph, old_entry);
  if (!expanded)
    return {};
  const Image old(expanded->items);
  PostLayoutControlFlowOptions control;
  control.address_space_model = model;
  control.empty_return_target = 1;
  const auto before = shared_post_layout_control_flow(old.code, control);
  if (!old.valid || !before || !before->proved)
    return {};
  const auto projected = shared_post_layout_projected_flow(
      before, shared_selector_consistent_execution_graph(
          old.code, before, 20000, SelectorLiteralTransport::ProveStableBranches));
  if (!projected || !projected->proved)
    return {};
  const auto old_lift = analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(
      old.code, *projected, 200000);
  if (!old_lift)
    return {};
  CompileResult original;
  original.preloads = std::move(expanded->preloads);
  const auto proof = orbit_entry(old, original, *before, *projected, *old_lift, old_entry, selector);
  if (!proof || !proof->empty_branch || old.op(old.address[*proof->empty_branch]) != img.op(arm.retry) ||
      !rounded_indexed_updates(img, flow, lift, delivered.preloads, orbit.initial,
                               proof->target, edges, plan))
    return {};

  // The arithmetic callback only observes the charged address. Its
  // private carry need not agree bitwise. Zero can return via the pure
  // modulo leaf: its result is bounded, nonnegative and consumed only
  // as carry, as in bounded_callback_carry. A failed update shares the
  // report store with X=0 and enters the quotient at 10^0, never 0.
  // Its bare return is killed by the two prompt recalls. A framed return
  // reloads the phase before the sign test; neither path reads hidden X.
  const auto* projection = signed_projection(img.op(arm.projection));
  if (!projection || !addressed_phase_target(*projection, selector, orbit.initial,
                                              proof->target, model))
    return {};
  UnitSelectorEntryProof answer{proof->target, {}, img.index(arm.retry)};
  answer.phase_flip = img.index(orbit.flip);
  answer.phase_branches = {img.index(arm.join.split), img.index(arm.guard)};
  return answer;
}


std::optional<UnitSelectorEntryProof> checked_tail_entry(
    const Image& img, const CompileResult& delivered, const Graph& graph, const Graph& flow,
    const std::vector<bool>& lift, int entry, int selector) {
  const PhaseEdges edges(graph);
  const int flip = edges.input(img, edges.input(img, entry));
  if (!plain_store(img.op(flip)))
    return {};
  const auto orbit = sign_orbit(img, graph, delivered.preloads, img.op(flip) & 15);
  if (!orbit || orbit->flip != flip || !decode_addressed_decade(orbit->initial))
    return {};
  const auto arm = phase_arm(img, graph, edges, *orbit, true);
  if (!arm || arm->entry != entry)
    return {};
  for (const auto& plan : exchange_plans(img, graph, delivered.preloads, *arm, *orbit, true))
    if (auto proof = verify_tail_plan(img, delivered, graph, flow, lift, edges, *orbit, plan, selector))
      return proof;
  return {};
}
} // namespace

std::optional<std::vector<PreloadReport>> relocate_stable_flow_words(
    const LayoutSearchArtifact& root, const AuthoritativePostLayoutControlFlow& graph,
    const std::map<int, int>& destinations) {
  const Image img(root.items);
  if (!img.valid || !graph.proved)
    return {};
  const auto model = graph.address_space_model;
  auto result = root.preloads;
  for (const auto& [r, target] : destinations) {
    if (r < 7 || r > 14 || target < 0 || target >= official_program_step_limit(model))
      return {};
    const auto old = flow_home(img, graph, r);
    const auto* w = unique_word(root.preloads, r);
    if (!old || !w || !stable_word(r, w->value, *old, model))
      return {};
    // Never use a word already rewritten in this transaction to establish
    // the soundness of another rewrite (in particular, a masked-bit proof).
    const auto replacement = rebind_stable_preloaded_indirect_flow_selector(
        root.items, *w, graph, *old, target, model, &root.preloads);
    if (!replacement || !stable_word(r, *replacement, target, model))
      return {};
    const auto index = static_cast<Id>(w - root.preloads.data());
    result.at(index).value = *replacement;
  }
  return result;
}


std::vector<LayoutSearchArtifact>
rounded_phase_tail_candidates(const CompileResult& delivered, const CompileOptions& options) {
  if (!options.ordinary_decimal_keyboard_input || !delivered.setup_program ||
      !delivered.runtime_angle_fixed || delivered.expected_mode != "deg")
    return {};
  const auto model =
      address_space_model_for_feature_profile(effective_optimizer_feature_profile(options));
  const Image img(delivered.items);
  if (!img.valid || delivered.steps.size() != img.command.size() ||
      img.op(0) != 0x52 || !private_scratch(img))
    return {};
  std::vector<int> carriers;
  for (int r = 7; r <= 14; ++r) {
    const auto* w = unique_word(delivered.preloads, r);
    if (w && w->value.size() == 5 && w->value.starts_with('-') &&
        w->value.ends_with("E-2") && w->value[1] >= 'A' && w->value[1] <= 'D')
      carriers.push_back(r);
  }
  if (carriers.empty())
    return {};
  PostLayoutControlFlowOptions control;
  control.address_space_model = model;
  control.empty_return_target = 1;
  const auto before = shared_post_layout_control_flow(img.code, control);
  if (!before || !before->proved)
    return {};
  const PhaseEdges edges(*before);
  const auto source = shared_post_layout_projected_flow(
      before, shared_selector_consistent_execution_graph(
          img.code, before, 20000, SelectorLiteralTransport::ProveStableBranches));
  if (!source || !source->proved)
    return {};
  const auto old_lift = analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(
      img.code, *source, 200000);
  if (!old_lift)
    return {};
  std::vector<LayoutSearchArtifact> candidates;
  for (const int carrier : carriers) {
    const auto orbit = sign_orbit(img, *before, delivered.preloads, carrier);
    if (!orbit)
      continue;
    const auto arm = phase_arm(img, *before, edges, *orbit, false);
    if (!arm)
      continue;
    const int selector = img.op(arm->entry) & 15;
    if (selector < 7) continue;
    const auto proof = orbit_entry(img, delivered, *before, *source, *old_lift, arm->entry, selector);
    if (!proof) continue;
    for (const auto& plan : exchange_plans(img, *before, delivered.preloads, *arm, *orbit, false)) {
      int next_entry = -1;
      auto next = exchange_tail(img, delivered.preloads, plan, false, *before, next_entry,
                                proof->target);
      if (!next)
        continue;
      const Image packed(next->items);
      if (!packed.valid || packed.command.size() >= img.command.size() ||
          shared_helper_dual_mode_closure_rejection_reason(next->items, model))
        continue;
      const auto g = shared_post_layout_control_flow(next->items, control);
      if (!g || !g->proved)
        continue;
      const auto f = shared_post_layout_projected_flow(
          g, shared_selector_consistent_execution_graph(
                 next->items, g, 20000, SelectorLiteralTransport::ProveStableBranches));
      if (!f || !f->proved)
        continue;
      const auto lift = analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(
          next->items, *f, 200000);
      CompileResult candidate;
      candidate.preloads = next->preloads;
      if (!lift || !checked_tail_entry(packed, candidate, *g, *f, *lift, next_entry, selector))
        continue;
      next->optimizations.push_back(
          {"rounded-phase-tail",
           "Shared a report continuation; moved the caller reload by shortening the call at " +
           std::to_string(plan.call) + ". Encoded target " +
           std::to_string(packed.dest(plan.call)) + " via R" + reg(plan.donor) +
           "; transferred its previous role to R" + reg(carrier) +
           " after proving all multiplier origins, both signs and the rounded updates. " +
           (packed.op(packed.size() - 1) == 0x52 ? "Kept an explicit return."
                                                : "Proved physical return sharing.")});
      candidates.push_back(std::move(*next));
    }
  }
  return candidates;
}

std::optional<LayoutSearchArtifact>
fold_rounded_phase_tail(const CompileResult& delivered, const CompileOptions& options) {
  auto all = rounded_phase_tail_candidates(delivered, options);
  if (all.empty())
    return {};
  const auto best = std::min_element(all.begin(), all.end(), [](const auto& a, const auto& b) {
    return Image(a.items).size() < Image(b.items).size();
  });
  return std::move(*best);
}

// The return stack selects a continuation, not a byte offset within the
// prompt. A proof must cover every empty-frame instance of its entry.
std::optional<ReturnDisplay> prove_return_display(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& graph) {
  if (!graph.proved || !graph.empty_return_target ||
      graph.execution_edges.size() != graph.execution_states.size())
    return {};
  std::optional<ReturnDisplay> result;
  const auto& states = graph.execution_states;
  for (Id entry = 0; entry < states.size(); ++entry) {
    if (states[entry].item_index != graph.empty_return_target->item_index ||
        !states[entry].return_stack.empty())
      continue;

    // Negative symbols are the original X,Y,Z,T. The prompt must replace
    // exactly two lanes: a matching display with a different stack is not
    // evidence of an equivalent continuation.
    std::array<int, 4> lanes{-1, -2, -3, -4};
    Id at = entry;
    for (Id hops = 0; ; ++hops) {
      if (hops >= states.size() || at >= states.size())
        return {};
      const auto& state = states[at];
      if (!state.return_stack.empty() || !state.formal_return_stack.empty() ||
          has_noncanonical_post_layout_counter(state, graph.address_space_model) ||
          state.item_index >= items.size())
        return {};
      const auto& item = items[state.item_index];
      if (item.kind != MachineItemKind::Op || item.raw)
        return {};
      const int op = item.opcode;
      if (op == 0x50) {
        const bool prompt = item.stop_disposition == StopDisposition::Resumable &&
                            item.manual_interaction &&
                            item.manual_interaction->kind == ManualInteractionAnchorKind::PromptStop;
        if ((!prompt && item.stop_disposition != StopDisposition::Terminal) ||
            !tagged(item, kTypedDisplayObservationRole) ||
            lanes[0] < 0 || lanes[1] < 0 || lanes[2] != -1 || lanes[3] != -2)
          return {};
        const ReturnDisplay observed{lanes[0], lanes[1], state.item_index};
        if (result && *result != observed)
          return {};
        result = observed;
        break;
      }
      if (item.manual_interaction)
        return {};
      if (plain_recall(op))
        lanes = {op & 15, lanes[0], lanes[1], lanes[2]};
      else if (op == 0x14 && lanes[0] >= 0 && lanes[1] >= 0)
        std::swap(lanes[0], lanes[1]);
      else if (op != 0x54 && op != 0x51)
        return {};
      const auto& out = graph.execution_edges[at];
      if (out.size() != 1 ||
          out.front().kind != (op == 0x51 ? Edge::DirectTarget : Edge::Fallthrough))
        return {};
      at = out.front().target_state;
    }
  }
  return result;
}

namespace {

using PreviewBlock = std::vector<V2Statement>;

// A site is identified by its AST owner and slot. Physical line numbers
// only bridge to the parser and the emitted source provenance.
struct ObservationSite {
  PreviewBlock* block;
  Id slot;
  int condition;
  const V2Rule* rule;
  const V2Statement& statement() const { return block->at(slot); }
};

struct ObservationIndex {
  std::vector<ObservationSite> terminals;
  std::map<std::string, std::vector<ObservationSite>> writes;
  std::map<std::string, std::vector<ObservationSite>> calls;

  bool collect(PreviewBlock& block, const V2Rule* rule, int condition = 0) {
    for (Id i = 0; i < block.size(); ++i) {
      auto& stmt = block[i];
      if (!stmt.lines.empty() || !stmt.outputs.empty() || !stmt.clobbers.empty() ||
          !stmt.cases.empty() || stmt.otherwise)
        return false; // no complete definition set for opaque or detached actions
      const ObservationSite site{&block, i, condition, rule};
      if (stmt.kind == "v2_preview")
        terminals.push_back(site);
      if (stmt.kind == "v2_invoke") {
        const auto callee = stmt.name.value_or(stmt.target.value_or(""));
        calls[callee].push_back(site);
      } else if (stmt.target && stmt.kind != "v2_stop" && stmt.kind != "v2_show") {
        writes[*stmt.target].push_back(site);
      }
      const int branch = stmt.predicate ? stmt.line : condition;
      if (!collect(stmt.body, rule, condition) || !collect(stmt.then_body, rule, branch) ||
          !collect(stmt.else_body, rule, branch))
        return false;
    }
    return true;
  }

  // Follow unique calls as well as local definitions. A helper reached
  // from two different contexts cannot inherit either controlling predicate.
  int controlling_condition(ObservationSite site) const {
    std::set<const V2Rule*> seen;
    while (!site.condition && site.rule) {
      if (!site.rule->params.empty() || !seen.insert(site.rule).second)
        return 0;
      const auto it = calls.find(site.rule->name);
      if (it == calls.end() || it->second.size() != 1)
        return 0;
      site = it->second.front();
    }
    return site.condition;
  }
};

// Only exact, nonnegative integer literals in the quantizer's domain are
// portable to an immutable initial word. In particular do not fold a signed
// zero, raw BCD, setup expression or stack input through host floating point.
std::optional<std::string> observation_literal(const std::optional<std::string>& text,
                                               int line, int maximum) {
  if (!text)
    return {};
  const auto expr = parse_expression(*text, line);
  if (expr.kind != "number")
    return {};
  const std::string_view raw = expr.raw;
  const auto dot = raw.find('.');
  if (dot != std::string_view::npos && raw.find_first_not_of('0', dot + 1) != std::string_view::npos)
    return {};
  const auto digits = raw.substr(0, dot);
  if (digits.empty() || digits.find_first_not_of("0123456789") != std::string_view::npos)
    return {};
  int value = 0;
  for (const char digit : digits) {
    value = value * 10 + (digit - '0');
    if (value > maximum)
      return {};
  }
  return std::to_string(value);
}

// Trace a fall-through continuation through parameterless calls. Do not
// guess at effects between the observed value and its terminal consumer.
const V2Statement* terminal_after(const V2Program& program, const ObservationIndex& index,
                                  ObservationSite site) {
  std::set<const V2Statement*> seen;
  const V2Statement* next = nullptr;
  for (;;) {
    if (!seen.insert(&site.statement()).second)
      return nullptr;
    if (site.slot + 1 < site.block->size()) {
      next = &site.block->at(site.slot + 1);
      break;
    }
    if (!site.rule || site.block != &site.rule->body || !site.rule->params.empty())
      return nullptr;
    const auto at = index.calls.find(site.rule->name);
    if (at == index.calls.end() || at->second.size() != 1)
      return nullptr;
    site = at->second.front();
  }
  while (next->kind == "v2_invoke" && next->name && next->args.empty()) {
    if (!seen.insert(next).second) return nullptr;
    const auto rule = std::ranges::find(program.rules, *next->name, &V2Rule::name);
    const auto calls = index.calls.find(*next->name);
    if (rule == program.rules.end() || !rule->params.empty() || rule->body.size() != 1 ||
        calls == index.calls.end() || calls->second.size() != 1)
      return nullptr;
    next = &rule->body.front();
  }
  return next->kind == "v2_stop" ? next : nullptr;
}

// A unary, straight-line return may change the spelling of a projection,
// but not its data dependencies. Only substitute once, so an effect cannot
// disappear or be evaluated twice. The final operation proof rejects impure
// arguments, shadowed intrinsics, and unsupported arithmetic.
bool expand_observation(Expression& expr, const V2Program& program, int& work) {
  if (--work < 0) return false;
  if (expr.kind == "call") {
    const auto rule = std::ranges::find(program.rules, expr.callee, &V2Rule::name);
    if (rule != program.rules.end()) {
      if (rule->params.size() != 1 || expr.args.size() != 1 || rule->body.size() != 1 ||
          rule->body.front().kind != "v2_return" || !rule->body.front().expr)
        return false;
      auto value = parse_expression(*rule->body.front().expr, rule->body.front().line);
      int uses = 0;
      const auto substitute = [&](auto& self, Expression& part) -> void {
        if (part.kind == "identifier" && part.name == rule->params.front()) {
          ++uses;
          part = expr.args.front();
          return;
        }
        for (auto* sub : {part.left.get(), part.right.get(), part.expr.get(), part.index.get()})
          if (sub) self(self, *sub);
        for (auto& arg : part.args) self(self, arg);
      };
      substitute(substitute, value);
      if (uses != 1) return false;
      expr = std::move(value);
      return expand_observation(expr, program, work);
    }
  }
  for (auto* child : {expr.left.get(), expr.right.get(), expr.expr.get(), expr.index.get()})
    if (child && !expand_observation(*child, program, work)) return false;
  for (auto& arg : expr.args)
    if (!expand_observation(arg, program, work)) return false;
  return true;
}

struct ObservedResidue {
  std::string field;
  int width;
};

std::optional<ObservedResidue> observation_value(const Expression& expr) {
  if (expr.kind == "call" && (expr.callee == "grid_norm" || expr.callee == "grid_wrap")) {
    const auto width = emit::grid_norm_call_width(expr.args);
    if (!width || *width <= 0 || *width > 9) return {};
    const auto* input = &expr.args.front();
    while (input->kind == "call" && (input->callee == "int" || input->callee == "trunc") &&
           input->args.size() == 1)
      input = &input->args.front();
    if (input->kind != "identifier") return {};
    return ObservedResidue{input->name, *width};
  }

  // Lower a pure expression to the same *proof language* as an emitted
  // quantizer. Do not use algebraic rewrites across rounded operations.
  std::string field;
  std::vector<int> ops;
  const auto emit_value = [&](auto& self, const Expression& e) -> bool {
    if (e.kind == "identifier" && field.empty() && ops.empty()) {
      field = e.name;
      return true;
    }
    if (e.kind == "number" && e.raw.size() == 1 && e.raw[0] >= '0' && e.raw[0] <= '9') {
      if (ops.empty() || ops.back() <= 9) return false;
      ops.push_back(e.raw[0] - '0');
      return true;
    }
    if (e.kind == "call" && e.args.size() == 1 &&
        (e.callee == "int" || e.callee == "trunc" || e.callee == "frac")) {
      if (!self(self, e.args.front())) return false;
      ops.push_back(e.callee == "frac" ? 0x35 : 0x34);
      return true;
    }
    if (e.kind != "binary" || !e.left || !e.right || e.op.size() != 1) return false;
    const auto op = std::string_view("+-*/").find(e.op);
    if (op == std::string_view::npos || !self(self, *e.left) || !self(self, *e.right))
      return false;
    ops.push_back(0x10 + static_cast<int>(op));
    return true;
  };
  if (!emit_value(emit_value, expr) || field.empty()) return {};
  ops.push_back(0x52);
  for (int w = 1; w <= 9; ++w) {
    const auto ret = detail::stack_values::signed_residue(0, w, [&](int pc) {
      return pc >= 0 && static_cast<Id>(pc) < ops.size() ? ops[static_cast<Id>(pc)] : -1;
    });
    if (ret == static_cast<int>(ops.size()) - 1) return ObservedResidue{field, w};
  }
  return {};
}

struct ObservationChoice {
  RetainedPayloadPreview request;
  Id first;
};

std::optional<ObservationChoice> retained_observation(
    const V2Program& program, const ObservationIndex& index, const ObservationSite& site) {
  const auto& observation = site.statement();
  const auto* stop = terminal_after(program, index, site);
  if (!stop || !observation.expr || stop->items ||
      !observation_literal(stop->target, stop->line, 0))
    return {};
  auto projection = parse_expression(*observation.expr, observation.line);
  Id first = site.slot;
  int work = 96;
  if (!expand_observation(projection, program, work)) return {};
  // Peel only private terminal temporaries. There can be no later read:
  // their sole destination is the observation followed by the proven halt.
  while (first && projection.kind == "identifier") {
    const auto& def = site.block->at(first - 1);
    if (def.kind != "v2_assign" || !def.expr || def.target != projection.name)
      break;
    const auto temp = std::ranges::find(program.state, projection.name, &V2StateField::name);
    const auto writes = index.writes.find(projection.name);
    if (temp == program.state.end() || temp->bank || temp->initial || temp->initial_stack ||
        temp->type != "packed" || writes == index.writes.end() || writes->second.size() != 1 ||
        std::ranges::any_of(program.rules, [&](const auto& rule) {
          return std::ranges::find(rule.params, projection.name) != rule.params.end();
        }))
      return {};
    --first;
    projection = parse_expression(*def.expr, def.line);
    if (!expand_observation(projection, program, work)) return {};
  }
  const auto residue = observation_value(projection);
  if (!residue) return {};
  const auto& field = residue->field;
  const int width = residue->width;
  const auto definition = index.writes.find(field);
  if (definition == index.writes.end() || definition->second.size() != 1)
    return {};
  const auto& site_of_copy = definition->second.front();
  const auto& copy = site_of_copy.statement();
  const int condition = index.controlling_condition(site_of_copy);
  if (!condition || copy.kind != "v2_assign" || !copy.expr)
    return {};
  const auto value = parse_expression(*copy.expr, copy.line);
  if (value.kind != "identifier" || value.name == field)
    return {};
  for (const auto& rule : program.rules)
    if (std::ranges::find(rule.params, field) != rule.params.end() ||
        std::ranges::find(rule.params, value.name) != rule.params.end())
      return {};
  const auto saved = std::ranges::find(program.state, field, &V2StateField::name);
  const auto origin = std::ranges::find(program.state, value.name, &V2StateField::name);
  if (saved == program.state.end() || saved->bank || saved->initial_stack ||
      origin == program.state.end() || origin->bank)
    return {};
  const auto seed = observation_literal(saved->initial, saved->line, width);
  if (!seed)
    return {};
  return ObservationChoice{RetainedPayloadPreview{
      {}, field, value.name, width, condition, stop->line, *seed}, first};
}

// Keep source offsets for cached optimizer roots. Use parser locations, not
// a spelling of preview(expr); accept the projection only if reparsing it
// gives the exact AST obtained by removing this one observation.
bool project_observation(const std::string& source, V2Program& program,
                         const ObservationSite& site, ObservationChoice& choice) {
  const int first = site.block->at(choice.first).line;
  const int end = site.slot + 1 < site.block->size()
      ? site.block->at(site.slot + 1).line : site.statement().line + 1;
  if (first < 1 || end <= first)
    return false;
  auto& projected = choice.request.projected_source;
  projected = source;
  int line = 1;
  for (char& c : projected) {
    if (line == end)
      break;
    if (c == '\n')
      ++line;
    else if (line >= first && c != '\r')
      c = ' ';
  }
  if (line != end)
    return false;
  std::set<std::string> private_names;
  for (Id i = choice.first; i < site.slot; ++i)
    private_names.insert(*site.block->at(i).target);
  const auto output = parse_expression(*site.statement().expr, site.statement().line);
  site.block->erase(site.block->begin() + static_cast<std::ptrdiff_t>(choice.first),
                    site.block->begin() + static_cast<std::ptrdiff_t>(site.slot + 1));
  // A declaration left behind by projection could reserve a physical
  // register or retain an unreachable procedure. Remove only declarations
  // with no remaining uses, and only if the replay agrees exactly.
  const auto omit = [&](int lo, int hi, const std::string& name) {
    auto copy = projected;
    int at = 1;
    for (char& ch : copy) {
      if (ch == '\n') ++at;
      else if (at >= lo && at <= hi && ch != '\r') ch = ' ';
    }
    const auto ident = [](char c) {
      return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
             (c >= '0' && c <= '9') || c == '_';
    };
    for (Id pos = copy.find(name); pos != std::string::npos;
         pos = copy.find(name, pos + name.size())) {
      if ((!pos || !ident(copy[pos - 1])) &&
          (pos + name.size() == copy.size() || !ident(copy[pos + name.size()])))
        return false;
    }
    projected = std::move(copy);
    return true;
  };
  if (!private_names.empty())
    std::erase_if(program.state, [&](const V2StateField& field) {
      return private_names.contains(field.name) && omit(field.line, field.line, field.name);
    });
  if (output.kind == "call")
    std::erase_if(program.rules, [&](const V2Rule& rule) {
      return rule.name == output.callee && rule.body.size() == 1 &&
             rule.body.front().kind == "v2_return" &&
             omit(rule.line, rule.body.front().line + 1, rule.name);
    });
  const auto replay = parse_program(projected);
  return replay.v2 && v2_program_to_json(*replay.v2) == v2_program_to_json(program);
}

} // namespace

std::optional<int> fractional_residue_width(const Expression& expression,
                                            const std::string& parameter) {
  if (expression.kind != "binary" || expression.op != "*")
    return {};
  auto ordered = expression;
  if (ordered.left->kind == "number")
    std::swap(ordered.left, ordered.right);
  const auto residue = observation_value(ordered);
  if (residue && residue->field == parameter)
    return residue->width;
  return {};
}

std::optional<RetainedPayloadPreview> defer_retained_payload_preview(const std::string& source) {
  try {
    auto tree = parse_program(source);
    if (!tree.v2)
      return {};
    auto& program = *tree.v2;
    ObservationIndex index;
    if (!index.collect(program.body, nullptr))
      return {};
    for (auto& rule : program.rules)
      if (!index.collect(rule.body, &rule))
        return {};
    std::optional<ObservationChoice> request;
    const ObservationSite* selected = nullptr;
    for (const auto& site : index.terminals) {
      auto candidate = retained_observation(program, index, site);
      if (!candidate)
        continue;
      if (selected)
        return {}; // no unique observation to discharge
      selected = &site;
      request = std::move(candidate);
    }
    if (!selected || !project_observation(source, program, *selected, *request))
      return {};
    return std::move(request->request);
  } catch (const ParseError&) {
    return {};
  }
}

std::optional<LayoutSearchArtifact>
fold_retained_payload_return(const CompileResult& delivered, const CompileOptions& options,
                             const RetainedPayloadPreview& request) {
  if (!options.ordinary_decimal_keyboard_input || !delivered.implemented ||
      !delivered.setup_program || !delivered.registers.contains(request.coordinate) ||
      !delivered.registers.contains(request.field) ||
      !retained_seed(request.initial_value, request.width))
    return {};
  const Image img(delivered.items);
  // Only erase a private suffix. Its start is the failure continuation
  // selected by the guard, not a fixed distance from the end of RAM.
  const int stop = img.size() - 1;
  if (!img.valid || img.op(stop) != 0x50 || img.at(stop).source_line != request.stop_line ||
      img.at(stop).stop_disposition != StopDisposition::Terminal)
    return {};
  PostLayoutControlFlowOptions control;
  control.address_space_model =
      address_space_model_for_feature_profile(effective_optimizer_feature_profile(options));
  control.empty_return_target = 1;
  const auto before = shared_post_layout_control_flow(img.code, control);
  if (!before || !before->proved)
    return {};
  const PhaseEdges edges(*before);
  int branch = -1, guard = -1;
  for (int p = 0; p < stop; ++p) {
    if (!tagged(img.at(p), "late-decimal-selector-store"))
      continue;
    const auto proof = prove_unit_selector_entry(delivered, options, img.index(p));
    if (!proof || !proof->phase_flip || !proof->empty_branch)
      continue;
    if (branch != -1)
      return {};
    branch = img.address.at(*proof->empty_branch);
    const int flip = img.address.at(*proof->phase_flip);
    const int negate = edges.input(img, flip);
    const int read = edges.input(img, negate);
    if (img.op(negate) != 0x0b || !plain_recall(img.op(read))) return {};
    guard = edges.input(img, read);
  }
  if (branch < 0 || guard < 0)
    return {};
  const int report = edges.target(guard);
  if (!plain_store(img.op(report)))
    return {};
  const int reload = edges.after(report);
  if (!plain_recall(img.op(reload)))
    return {};
  const int split = edges.after(reload);
  // The selector proof above certifies the zero-producing terminal arm.
  // Never reuse a branch that belongs to another stop or another phase.
  if (split < 0 || split >= stop || img.op(split) < 0x97 || img.op(split) > 0x9e ||
      img.op(stop - 1) != 0 || !isolated_terminal_arm(img, *before, split, stop))
    return {};

  LayoutSearchArtifact out{delivered.items, delivered.preloads, {}};
  out.items.resize(img.index(split) + 1);
  out.items.back() = MachineItem::op(0x52, opcode_by_code(0x52).name);
  out.items.back().source_line = request.stop_line;
  const Image next(out.items);
  const auto after = shared_post_layout_control_flow(out.items, control);
  if (!next.valid || !after || !after->proved ||
      shared_helper_dual_mode_closure_rejection_reason(out.items, control.address_space_model))
    return {};
  const auto witness = retained_component(next, *after, branch, split, guard);
  if (!witness || witness->width != request.width ||
      next.at(witness->predicate).source_line != request.capture_line ||
      delivered.registers.at(request.coordinate) != reg(witness->coordinate))
    return {};
  const auto name = reg(witness->home);
  for (const auto& w : out.preloads)
    if (w.register_name == name)
      return {};
  // The relaxed root could eliminate the initialization on the first
  // unsuccessful scan. Restore the source seed in its actual physical home.
  auto& initial = out.preloads.emplace_back();
  initial.register_name = name;
  initial.value = request.initial_value;
  initial.lowered_data_value = initial.value;
  const auto projected = shared_selector_consistent_execution_graph(
      out.items, after, 20000, SelectorLiteralTransport::ProveStableBranches);
  if (!projected || !projected->proved)
    return {};
  out.optimizations.push_back(
      {"retained-payload-return",
       "Recovered the normalized retained component in R" + name +
           " at a zero result. A single return selects the retry or the typed X:Y prompt "
           "by its verified caller frame; restored the initial component in setup."});
  return out;
}

std::optional<LayoutSearchArtifact>
fold_contextual_continuations(const LayoutSearchArtifact& root,
                              const PostLayoutControlFlowOptions& control) {
  if (root.items.empty() || root.items.size() > 512 || !control.opcode_address_words.empty() ||
      !control.proved_indirect_formal_targets.empty())
    return {};
  const Image img(root.items);
  const int last = img.size() - 1;
  if (!img.valid || last < 3 || !continuation_exit(img, last) ||
      !private_scratch(img, true) || !continuation_cell(img.at(last)))
    return {};
  if (auto folded = fold_terminal_log(root, img, control))
    return folded;
  int entry = last;
  while (entry > 0 && img.unlabelled(entry) && last - entry < 24)
    --entry;
  if (entry <= 0 || entry == last || img.unlabelled(entry) ||
      !continuation_exit(img, entry - 1))
    return {};
  for (int p = entry; p < last; ++p)
    if (!continuation_cell(img.at(p)) ||
        (!plain_recall(img.op(p)) && !plain_store(img.op(p)) && img.op(p) != 0x34 &&
         img.op(p) != 0x35 && img.op(p) != 0x32))
      return {};
  std::vector<Id> operands;
  for (int p = 0; p < entry; ++p) {
    const auto& it = img.at(p);
    if (it.kind != MachineItemKind::Address)
      continue;
    if (img.label(it.target) < 0)
      return {};
    if (img.label(it.target) == entry && !it.formal_opcode)
      operands.push_back(img.index(p));
  }
  if (operands.empty())
    return {};
  const auto before = shared_post_layout_control_flow(root.items, control);
  if (!before || !before->proved || before->execution_states.size() > 4096)
    return {};
  for (const auto& e : before->external_entries)
    if (e.entry.address >= entry)
      return {};
  const auto units = immutable_units(img, *before, root.preloads);
  const int common = last - entry;
  for (int begin = 0; begin + common < entry; ++begin) {
    if (img.op(begin) != img.op(entry) || img.unlabelled(begin))
      continue;
    int p = begin;
    while (p < entry && p - begin < 32 && continuation_cell(img.at(p)) &&
           !continuation_exit(img, p))
      ++p;
    if (p >= entry || img.op(p) != img.op(last) || !continuation_cell(img.at(p)) ||
        !continuation_exit(img, p) || p - begin < common)
      continue;
    bool same = true;
    for (int i = 0; i < common; ++i)
      if (img.op(begin + i) != img.op(entry + i) ||
          img.at(begin + i).logical_register_name != img.at(entry + i).logical_register_name)
        same = false;
    if (!same || !private_expression(img, begin + common, p, units))
      continue;
    // Keep every retained item index stable, including all selector proofs.
    // Use a symbolic destination so a subsequent placement may still move it.
    const auto& label = img.code[img.start[static_cast<Id>(begin)]].name;
    auto candidate = root;
    candidate.items.resize(img.start[static_cast<Id>(entry)]);
    for (auto i : operands)
      candidate.items[i].target = label;
    const auto after = shared_post_layout_control_flow(candidate.items, control);
    if (!after || !matched_continuations(img, Image(candidate.items), *before, *after,
                                         {entry, last}, {begin, p}))
      continue;
    candidate.optimizations.push_back(
        {"context-sensitive-continuation-folding",
         "Shared a continuation at " + std::to_string(begin) + " instead of " +
             std::to_string(entry) + "; checked each caller's saved frames, memory effects "
             "and observed stack prefix."});
    if (auto wrapped = close_wrapping_return(candidate, control))
      candidate = std::move(*wrapped);
    const auto final_graph = shared_post_layout_control_flow(candidate.items, control);
    if (!final_graph || !final_graph->proved)
      continue;
    const auto selected = shared_selector_consistent_execution_graph(
        candidate.items, final_graph, 20000, SelectorLiteralTransport::ProveStableBranches);
    if (selected && selected->proved &&
        !shared_helper_dual_mode_closure_rejection_reason(candidate.items, control.address_space_model))
      return candidate;
  }
  return {};
}

std::optional<LayoutSearchArtifact>
fold_signed_terminal_continuation(const LayoutSearchArtifact& root,
                                  const PostLayoutControlFlowOptions& control,
                                  const std::set<std::string>& reserved) {
  if (root.items.empty() || root.items.size() > 512 || !control.empty_return_target ||
      !control.opcode_address_words.empty() || !control.proved_indirect_formal_targets.empty())
    return {};
  const Image img(root.items);
  const int split = img.size() - 5;
  if (!img.valid || split < 1 || img.op(split) < 0x97 || img.op(split) > 0x9e ||
      img.op(split - 1) != img.op(split) - 0x30 || img.op(split + 1) != 0x32 ||
      img.op(split + 2) != 0x0b || !img.unlabelled(split + 2) ||
      !removable(img, split + 1) || !removable(img, split + 2) || !private_scratch(img, true))
    return {};
  const auto flow = shared_post_layout_control_flow(root.items, control);
  if (!flow || !flow->proved || !isolated_terminal_arm(img, *flow, split, split + 4))
    return {};
  const auto orbit = sign_orbit(img, *flow, root.preloads, img.op(split) & 15);
  if (!orbit || img.op(orbit->target) != 0x52 ||
      !exclusive_interior(img, *flow, split - 1, split))
    return {};
  const int end = control.address_space_model == Model::Mk61SMiniExpanded ? 15 : 14;
  for (int r = 7; r <= end; ++r) {
    if (reserved.contains(reg(r)) ||
        !terminal_unit_home(img, *flow, root.preloads, r, split + 1, true))
      continue;
    auto out = root;
    // A bare "-1" is also the spelling of a non-decimal program address.
    // Install an unambiguous ordinary decimal, not an address projection.
    out.preloads.push_back({.register_name = reg(r), .value = "-1.0"});
    auto& recall = out.items[img.index(split + 1)];
    replace_opcode(recall, 0x60 + r);
    recall.comment = "terminal negative unit from R" + reg(r);
    out.items.erase(out.items.begin() + static_cast<std::ptrdiff_t>(img.index(split + 2)));
    const Image next(out.items);
    const auto after = shared_post_layout_control_flow(out.items, control);
    if (!after || !after->proved || !isolated_terminal_arm(next, *after, split, split + 3) ||
        !terminal_unit_home(next, *after, out.preloads, r, split + 1) ||
        !sign_orbit(next, *after, out.preloads, orbit->carrier))
      continue;
    const auto projection = shared_selector_consistent_execution_graph(
        out.items, after, 20000, SelectorLiteralTransport::ProveStableBranches);
    if (!projection || !projection->proved ||
        shared_helper_dual_mode_closure_rejection_reason(out.items, control.address_space_model))
      continue;
    out.optimizations.push_back({"signed-terminal-continuation-fold",
        "Kept the signed return and read the initial value of R" + reg(r) +
        "=-1.0 on the terminal arm; checked all writes and selector reads in each return context."});
    return out;
  }
  return {};
}

std::map<int, int> verified_phase_sign_flips(const std::vector<MachineItem> &items,
                                             const std::vector<PreloadReport> &words,
                                             AddressSpaceModel model) {
  if (std::none_of(items.begin(), items.end(),
                   [](const auto &it) { return tagged(it, "phase-sign-orbit"); }))
    return {};
  const Image img(items);
  PostLayoutControlFlowOptions control;
  control.address_space_model = model;
  control.empty_return_target = 1;
  const auto graph = shared_post_layout_control_flow(items, control);
  if (!graph || !graph->proved)
    return {};
  std::map<int, int> result;
  for (int p = 0; p < img.size(); ++p) {
    if (!tagged(img.at(p), "phase-sign-orbit"))
      continue;
    const int r = img.op(p) - 0x40;
    const auto proof = sign_orbit(img, *graph, words, r);
    if (!proof || proof->flip != p)
      return {};
    result.emplace(p, r);
  }
  return result;
}

std::optional<LayoutSearchArtifact> fuse_phase_continuations(
    const LayoutSearchArtifact &root, const PostLayoutControlFlowOptions &control,
    const PayloadSeedDomain &domain, const CompileOptions &options, bool fixed_degrees,
    bool refine_exponent_band) {
  if (!fixed_degrees || !options.ordinary_decimal_keyboard_input || !control.empty_return_target ||
      !control.opcode_address_words.empty() || !control.proved_indirect_formal_targets.empty() ||
      root.items.size() > 512U)
    return {};
  return phase_placement(root, control, domain, options, refine_exponent_band);
}

std::optional<LayoutSearchArtifact>
project_unit_selector_layout(const LayoutSearchArtifact& root,
                             const PostLayoutControlFlowOptions& control,
                             const CompileOptions& options, bool fixed_degrees,
                             const std::optional<PayloadSeedDomain>& domain) {
  if (!fixed_degrees || !control.empty_return_target || root.items.size() > 512 ||
      std::none_of(root.items.begin(), root.items.end(),
                   [](const auto& it) { return tagged(it, "late-decimal-selector-store"); }) ||
      !control.proved_indirect_formal_targets.empty() || !control.opcode_address_words.empty())
    return {};
  const Image img(root.items);
  if (!img.valid || !private_scratch(img) || img.size() < 3)
    return {};
  const auto bound = rebind_late_bound_decimal_selectors(root.items);
  if (!bound.diagnostics.empty() || bound.proofs.empty() ||
      !same_layout_search_items(bound.items, root.items))
    return {};
  const auto graph = shared_post_layout_control_flow(root.items, control);
  if (!graph || !graph->proved || !graph->empty_return_target)
    return {};
  const auto selected = shared_selector_consistent_execution_graph(
      root.items, graph, 20000, SelectorLiteralTransport::ProveStableBranches);
  const auto f = shared_post_layout_projected_flow(graph, selected);
  if (!f || !f->proved)
    return {};
  const auto lift =
      analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(root.items, *f, 200000);
  if (!lift)
    return {};
  const auto bounds = prove_post_layout_bank_stack_numeric_values(
      root.items, *f, *lift, img.command, root.preloads, 200000,
      options.ordinary_decimal_keyboard_input
          ? NumericRangeInputPolicy::ValidatedOrdinaryDecimalInput
          : NumericRangeInputPolicy::ValidatedRegisterTransport);
  if (bounds.exhausted)
    return {};
  const Source src{img, *graph, *f, *lift, bounds, control.address_space_model};
  std::optional<LayoutSearchArtifact> best;
  for (const auto& demand : bound.proofs) {
    Charges family;
    if (!family.collect(src, bound, demand, domain, graph->empty_return_target->address))
      continue;
    if (auto result = search(root, src, family, control);
        result && (!best || Image(result->items).size() < Image(best->items).size()))
      best = std::move(result);
  }
  return best;
}

// Map the execution product rather than assuming a single entry or a single
// caller. The only legal change is that falling through the last physical
// command executes the identical return at zero. No numeric retargeting.
std::optional<LayoutSearchArtifact>
close_wrapping_return(const LayoutSearchArtifact& root,
                      const PostLayoutControlFlowOptions& control) {
  const int limit = official_program_step_limit(control.address_space_model);
  if (root.items.size() <= static_cast<Id>(limit) ||
      root.items.back().kind != MachineItemKind::Op || root.items.back().opcode != 0x52 ||
      !control.opcode_address_words.empty())
    return {};
  const Image img(root.items);
  if (!img.valid || img.size() != limit + 1 || img.op(0) != 0x52 || !img.unlabelled(limit) ||
      img.at(0).manual_interaction || img.at(limit).manual_interaction ||
      !img.at(limit).roles.empty() || !img.at(limit).semantic_call_origins.empty())
    return {};
  const auto before = shared_post_layout_control_flow(root.items, control);
  if (!before || !before->proved || before->execution_states.size() > 2048)
    return {};
  for (const auto& entry : before->external_entries)
    if (entry.entry.address == limit)
      return {};
  for (const auto& [id, targets] : before->indirect_flow_targets) {
    (void)id;
    for (const auto& t : targets)
      if (t.address == limit)
        return {};
  }
  for (const auto& it : root.items)
    if (it.kind == MachineItemKind::Address && it.target == IrTarget{limit})
      return {};
  auto out = root;
  out.items.pop_back();
  const auto after = shared_post_layout_control_flow(out.items, control);
  if (!after || !after->proved ||
      before->external_entries.size() != after->external_entries.size() ||
      before->indirect_flow_targets != after->indirect_flow_targets ||
      before->indirect_memory_targets != after->indirect_memory_targets)
    return {};
  const auto model = control.address_space_model;
  const int wrap = formal_address_successor_opcode(official_address_to_opcode(limit - 1, model));
  if (formal_address_info(wrap, model).actual != 0 ||
      before->empty_return_target != after->empty_return_target ||
      before->maximum_observed_return_depth != after->maximum_observed_return_depth)
    return {};

  // A logical layout can already contain physical execution windows. Preserve
  // their byte identities, including the saved PC of a call inside a window.
  // Only previously unplaced counters acquire canonical encodings.
  const auto place = [&](std::optional<int>& code, int address) {
    if (address < 0 || address >= limit)
      return false;
    if (!code)
      code = official_address_to_opcode(address, model);
    return formal_address_info(*code, model).actual == address;
  };
  for (Id i = 0; i < before->external_entries.size(); ++i) {
    auto required = before->external_entries[i];
    if (!place(required.formal_opcode, required.entry.address) ||
        required.formal_return_stack.size() != required.return_stack.size())
      return {};
    for (Id j = 0; j < required.return_stack.size(); ++j)
      if (!place(required.formal_return_stack[j], required.return_stack[j].address))
        return {};
    if (required != after->external_entries[i])
      return {};
  }
  bool crossed = false;
  std::vector<Id> map;
  for (const auto& state : before->execution_states) {
    auto required = state;
    if (state.formal_return_stack.size() != state.return_stack.size())
      return {};
    for (Id i = 0; i < state.return_stack.size(); ++i)
      if (!place(required.formal_return_stack[i], state.return_stack[i]))
        return {};
    if (state.address == limit) {
      // A bare exit may use the same return as a framed one, but only
      // with the same proved empty-stack continuation in both graphs.
      if (state.formal_opcode || (state.return_stack.empty() && !before->empty_return_target))
        return {};
      required.item_index = img.index(0);
      required.address = 0;
      required.formal_opcode = wrap;
      crossed = true;
    } else if (!place(required.formal_opcode, state.address))
      return {};
    const auto it =
        std::find(after->execution_states.begin(), after->execution_states.end(), required);
    if (it == after->execution_states.end())
      return {};
    map.push_back(static_cast<Id>(it - after->execution_states.begin()));
  }
  if (!crossed || std::set<Id>(map.begin(), map.end()).size() != after->execution_states.size())
    return {};
  for (Id s = 0; s < map.size(); ++s) {
    const auto& edges = after->execution_edges[map[s]];
    if (edges.size() != before->execution_edges[s].size())
      return {};
    for (auto e : before->execution_edges[s]) {
      if (before->execution_states[e.target_state].address == limit &&
          (e.kind != Edge::Fallthrough || before->execution_states[s].address != limit - 1 ||
           has_noncanonical_post_layout_counter(before->execution_states[s],
                                                control.address_space_model)))
        return {};
      if (e.kind == Edge::IndirectTarget &&
          !place(e.indirect_formal_opcode, before->execution_states[e.target_state].address))
        return {};
      e.target_state = map[e.target_state];
      if (std::find(edges.begin(), edges.end(), e) == edges.end())
        return {};
    }
  }
  out.optimizations.push_back(
      {"multi-entry-wrap-return", "Shared the return at physical zero; matched all entry counters, "
                                  "saved frames and successor edges."});
  return out;
}
std::optional<UnitSelectorEntryProof> prove_unit_selector_entry(const CompileResult &delivered,
                                                                const CompileOptions &options,
                                                                Id store_item) {
  if (!delivered.runtime_angle_fixed || delivered.expected_mode != "deg" ||
      store_item >= delivered.items.size())
    return {};
  const Image img(delivered.items);
  const int store = img.address[store_item];
  // A rounded phase is identified by its operands. The annotations of
  // the pass that produced an earlier layout are not a certificate.
  const int flip = previous_effect(img, previous_effect(img, store));
  const auto* signed_word = plain_store(img.op(flip))
      ? unique_word(delivered.preloads, img.op(flip) & 15) : nullptr;
  const bool rounded = signed_word && decode_addressed_decade(signed_word->value).has_value();
  if (!img.valid || store <= 0 || store >= img.size() || img.index(store) != store_item ||
      !plain_store(img.op(store)) ||
      (!rounded && (!tagged(img.at(store), "late-decimal-selector-store") ||
                    !tagged(img.at(store), "selector-sunk-literal-coalesced"))) ||
      !private_scratch(img, flip >= 0 && tagged(img.at(flip), "phase-sign-orbit")) ||
      delivered.steps.size() != img.command.size())
    return {};
  const int selector = img.op(store) & 15;
  if (selector < 7 || img.at(store - 1).manual_interaction || img.at(store).manual_interaction)
    return {};
  PostLayoutControlFlowOptions control;
  control.address_space_model =
      address_space_model_for_feature_profile(effective_optimizer_feature_profile(options));
  control.empty_return_target = 1;
  const auto model = control.address_space_model;
  const auto graph = shared_post_layout_control_flow(img.code, control);
  if (!graph || !graph->proved)
    return {};
  const auto f = shared_post_layout_projected_flow(
      graph, shared_selector_consistent_execution_graph(
                 img.code, graph, 20000, SelectorLiteralTransport::ProveStableBranches));
  if (!f || !f->proved)
    return {};
  const auto lift =
      analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(img.code, *f, 200000);
  if (!lift)
    return {};
  Bank bank;
  const bool phased = rounded || (flip >= 0 && tagged(img.at(flip), "phase-sign-orbit"));
  const auto project = [&]() -> std::optional<UnitSelectorEntryProof> {
    if (phased && !options.ordinary_decimal_keyboard_input)
      return {};
    if (rounded) {
      if (!options.ordinary_decimal_keyboard_input)
        return {};
      return checked_tail_entry(img, delivered, *graph, *f, *lift, store, selector);
    }
    if (phased)
      return orbit_entry(img, delivered, *graph, *f, *lift, store, selector);
    const auto policy = options.ordinary_decimal_keyboard_input
                            ? NumericRangeInputPolicy::ValidatedOrdinaryDecimalInput
                            : NumericRangeInputPolicy::ValidatedRegisterTransport;
    const auto bounds = prove_post_layout_bank_stack_numeric_values(
        img.code, *f, *lift, img.command, delivered.preloads, 200000, policy);
    if (bounds.exhausted)
      return {};
    const auto input = amplitude_before(*f, bounds, store - 1);
    if (!input)
      return {};
    const auto projection =
        std::find_if(projections.begin(), projections.end(), [&](const auto &op) {
          return img.op(store - 1) == op.opcode && input->amplitude == op.input;
        });
    if (projection == projections.end())
      return {};
    const auto address = projected_address(*projection, *input, selector, model);
    if (!address)
      return {};
    const int target = *address;
    UnitSelectorEntryProof proof{target, {}, {}};
    for (Id s = 0; s < f->execution_states.size(); ++s) {
      const auto &st = f->execution_states[s];
      if (st.address != store - 1)
        continue;
      if (has_noncanonical_post_layout_counter(st, model) || f->execution_edges[s].size() != 1 ||
          f->execution_edges[s].front().kind != Edge::Fallthrough ||
          f->execution_states[f->execution_edges[s].front().target_state].item_index != store_item)
        return {};
    }
    Source src{img, *graph, *f, *lift, bounds, model};
    if (!bank.collect(src, {img.code, delivered.preloads, {}}, selector))
      return {};
    return proof;
  };
  auto projected = project();
  if (!projected)
    return {};
  auto &proof = *projected;
  const int target = proof.target;
  std::set<int> uses;
  for (int p = 0; p < img.size(); ++p) {
    const auto &step = delivered.steps[static_cast<Id>(p)];
    const int c = img.op(p);
    if (step.address != p || (c >= 0 && (step.opcode != c || step.address_target)))
      return {};
    if (c == 0x40 + selector && p != store) {
      // The speculative charge is no longer consumed. Its zero arm must
      // really underflow to a read-only return; the other arm overwrites it.
      if (proof.discarded_store || p < 1 || p + 2 >= img.size() || img.op(p - 1) < 0x10 ||
          img.op(p - 1) > 0x13 || img.op(p + 2) < 0x70 || img.op(p + 2) > 0x73 ||
          img.op(p + 1) != 0x40 + (img.op(p + 2) & 15) ||
          !exclusive_interior(img, *graph, p - 1, p + 2))
        return {};
      const int dest = img.dest(p + 2);
      const auto underflow = evaluate_indirect_address(reg(img.op(p + 2) & 15), "0",
                                                       IndirectOperationKind::Flow, model);
      if (!underflow || underflow->actual_flow_target != dest ||
          !zero_suffix(img, dest, bank.stable) || img.op(0) != 0x52 || !visible_restart(img, 1))
        return {};
      proof.discarded_store = img.index(p);
      proof.empty_branch = img.index(p + 2);
    }
    if (!img.at(p).indirect_flow_targets || (c & 15) != selector)
      continue;
    const auto &targets = *img.at(p).indirect_flow_targets;
    if (std::none_of(targets.begin(), targets.end(),
                     [&](const auto &label) { return img.label(label) == target; }))
      return {};
    uses.insert(p);
  }
  if (uses.empty())
    return {};
  // Must-definition on the full product, not just paths retained by the
  // selector projection. No consumer may read an uninitialized or speculative
  // charge. Closing the early store must not make it live after a resume.
  std::vector<Id> todo;
  for (Id i = 0; i < graph->execution_states.size(); ++i) {
    const auto &st = graph->execution_states[i];
    if (proof.discarded_store == st.item_index)
      todo.push_back(i);
    for (const auto &entry : graph->external_entries) {
      if (entry.entry.item_index == store_item)
        return {};
      // A return at physical zero is not a second Main entry. Match the
      // external frame as well as the instruction identity.
      if (entry.entry.item_index == st.item_index &&
          entry.return_stack.size() == st.return_stack.size() &&
          std::equal(entry.return_stack.begin(), entry.return_stack.end(), st.return_stack.begin(),
                     [](const auto &a, int b) { return a.address == b; }))
        todo.push_back(i);
    }
  }
  std::set<Id> seen;
  while (!todo.empty()) {
    const auto s = todo.back();
    todo.pop_back();
    if (!seen.insert(s).second)
      continue;
    const auto &st = graph->execution_states[s];
    if (st.item_index == store_item)
      continue;
    if (uses.contains(st.address))
      return {};
    for (const auto &e : graph->execution_edges[s])
      todo.push_back(e.target_state);
  }
  if (!phased && !discarded_input(img, *f, *lift, store - 1, target))
    return {};
  return proof;
}

} // namespace mkpro::core
