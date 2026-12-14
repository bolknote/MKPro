#include "mkpro/core/unit_selector_layout.hpp"

#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/natural_target_component_layout.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"
#include "mkpro/core/shared_helper_dual_mode_layout.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <numeric>
#include <set>
#include <string_view>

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

struct UnitProjection {
  int opcode;
  const char* magnitude;
};
// Exact MK-61 DEG results on the finite domain {-1,+1}. Unlike a raw
// mantissa projection none of these produces an exceptional word.
constexpr std::array<UnitProjection, 3> projections{
    {{0x19, "90"}, {0x1b, "45"}, {0x1e, "1.7455064E-2"}}};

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
bool private_scratch(const Image& img) {
  for (int p = 0; p < img.size(); ++p) {
    const int c = img.op(p);
    if (c < 0)
      continue;
    if (c == 0x50 && !tagged(img.at(p), kTypedDisplayObservationRole))
      return false;
    if ((c == 0x0b && !plain_recall(img.op(p - 1))) || c == 0x0f || c == 0x0c || c == 0x3b ||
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
  bool unit_inputs(int high) const {
    bool found = false;
    for (Id s = 0; s < flow.execution_states.size(); ++s) {
      if (flow.execution_states[s].address != high)
        continue;
      if (!lift.at(s))
        return false;
      const auto it = range.x_before_state.find(s);
      if (it == range.x_before_state.end() || !it->second.integral ||
          it->second.lower != it->second.upper || (it->second.lower != -1 && it->second.lower != 1))
        return false;
      found = true;
    }
    return found && exclusive_interior(img, full, high, high + 1) &&
           discarded_input(img, flow, lift, high);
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

// Reconstruct every definition that can reach a callback, using matched
// return contexts. The other entry may supply a score as well as an address:
// only the transaction's proved integer-translation interval licenses a move.
struct Charges {
  int high = -1, target = -1, selector = -1;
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
        img.at(high).manual_interaction || !src.unit_inputs(high))
      return false;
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

struct Geometry {
  std::vector<int> location, origin;
  int guard = -1, shorten = -1;
  bool place(const Image& img, const Charges& family, const Order& parts,
             const std::vector<Id>& order, int fixed) {
    location.assign(static_cast<Id>(img.size()), -1);
    auto append = [&](int p) {
      if (p == family.high + 1 || (shorten >= 0 && p == shorten + 1))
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
    if (origin.size() >= location.size())
      return false;
    if (guard >= 0 &&
        location.at(static_cast<Id>(guard)) + 2 != location.at(static_cast<Id>(img.dest(guard))))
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
    if (use != g.guard)
      need.insert(g.location.at(static_cast<Id>(old)));
  if (g.shorten >= 0)
    need.insert(g.location.at(static_cast<Id>(src.img.label(src.img.at(g.shorten + 1).target))));
  if (need.size() != bank.homes.size() || need.size() > 8)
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
    if (choices[i].empty())
      return {};
  }
  Assignment used;
  const auto solve = [&](auto&& self, Id row) -> bool {
    if (row == choices.size())
      return true;
    const int r = bank.homes[row].number;
    for (const auto& [target, word] : choices[row]) {
      if (!used.by_destination.emplace(target, r).second)
        continue;
      used.values[r] = word;
      if (self(self, row + 1))
        return true;
      used.by_destination.erase(target);
    }
    return false;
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
  if (!stable_word(family.selector, project.magnitude, marker, src.model) ||
      !stable_word(family.selector, std::string("-") + project.magnitude, marker, src.model))
    return {};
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
    out.preloads[h.preload].value = assignment->values.at(h.number);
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
    if (p == family.high) {
      it = MachineItem::op(project.opcode, opcode_by_code(project.opcode).name);
      it.source_line = img.at(p).source_line;
    } else if (p == g.guard) {
      replace_opcode(it, complemented(it.opcode));
      it.indirect_flow_targets.reset();
    } else if (p == g.shorten) {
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
  closed->optimizations.push_back(
      {"joint-unit-selector-layout", "Projected both signed units through " +
                                         opcode_by_code(project.opcode).name +
                                         " into stable selector " + std::to_string(marker) +
                                         "; solved callback placement, continuation entries, "
                                         "data/flow words and calls together."});
  return closed;
}

// Preserve complete chains including implicit continuations. A single
// reversible conditional can split a chain and finance an extra call via
// its released word. Never move a formal fetch footprint or an entry point.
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
  while (pinned < img.size() && !barrier(img, pinned))
    ++pinned;
  const int fixed = pinned + 1;
  if (fixed > family.high || !barrier(img, img.size() - 1))
    return {};
  std::vector<int> gates{-1}, shorten{-1};
  for (int p = fixed; p < img.size(); ++p) {
    const auto& it = img.at(p);
    if (bank.target_by_use.contains(p) && complemented(it.opcode) >= 0 && img.dest(p) >= fixed &&
        barrier(img, img.dest(p) - 1) && p + 1 < img.size() && !it.manual_interaction &&
        !it.borrowed_entry_phase_selector)
      gates.push_back(p);
    if (img.op(p) == 0x53 && p + 1 < img.size() && img.unlabelled(p + 1) &&
        img.at(p + 1).kind == MachineItemKind::Address && !img.at(p + 1).formal_opcode &&
        img.label(img.at(p + 1).target) >= 0 && !family.literals.contains(p - 2) &&
        !it.manual_interaction)
      shorten.push_back(p);
  }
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
    do {
      for (int call : shorten) {
        const int size = img.size() - 1 + (gate >= 0 ? 1 : 0) - (call >= 0 ? 1 : 0);
        if (size >= best_size)
          continue;
        Geometry g;
        g.guard = gate;
        g.shorten = call;
        if (!g.place(img, family, parts, order, fixed))
          continue;
        for (const auto& project : projections) {
          auto next = emit_layout(root, src, family, g, bank, control, project);
          if (!next)
            continue;
          best_size = size;
          best = std::move(next);
          break;
        }
      }
    } while (std::next_permutation(order.begin(), order.end()));
  }
  return best;
}

} // namespace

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
  for (const auto& demand : bound.proofs) {
    Charges family;
    if (!family.collect(src, bound, demand, domain, graph->empty_return_target->address))
      continue;
    if (auto result = search(root, src, family, control))
      return result;
  }
  return {};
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
  for (Id i = 0; i < before->external_entries.size(); ++i) {
    auto required = before->external_entries[i];
    if (!required.return_stack.empty() || required.formal_opcode)
      return {};
    required.formal_opcode = official_address_to_opcode(required.entry.address, model);
    if (required != after->external_entries[i])
      return {};
  }
  bool crossed = false;
  std::vector<Id> map;
  for (const auto& state : before->execution_states) {
    auto required = state;
    for (int pc : state.return_stack)
      if (pc >= limit)
        return {};
    if (state.formal_opcode || state.formal_return_stack.size() != state.return_stack.size())
      return {};
    for (Id i = 0; i < state.return_stack.size(); ++i) {
      if (state.formal_return_stack[i])
        return {};
      required.formal_return_stack[i] = official_address_to_opcode(state.return_stack[i], model);
    }
    if (state.address == limit) {
      if (state.return_stack.empty())
        return {};
      required.item_index = img.index(0);
      required.address = 0;
      required.formal_opcode =
          formal_address_successor_opcode(official_address_to_opcode(limit - 1, model));
      crossed = true;
    } else
      required.formal_opcode = official_address_to_opcode(state.address, model);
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
std::optional<UnitSelectorEntryProof> prove_unit_selector_entry(const CompileResult& delivered,
                                                                const CompileOptions& options,
                                                                Id store_item) {
  if (!delivered.runtime_angle_fixed || delivered.expected_mode != "deg" ||
      store_item >= delivered.items.size())
    return {};
  const Image img(delivered.items);
  const int store = img.address[store_item];
  if (!img.valid || store <= 0 || store >= img.size() || img.index(store) != store_item ||
      !plain_store(img.op(store)) || !tagged(img.at(store), "late-decimal-selector-store") ||
      !tagged(img.at(store), "selector-sunk-literal-coalesced") || !private_scratch(img) ||
      delivered.steps.size() != img.command.size())
    return {};
  const int selector = img.op(store) & 15;
  const auto projection = std::find_if(projections.begin(), projections.end(), [&](const auto& op) {
    return img.op(store - 1) == op.opcode;
  });
  if (selector < 7 || projection == projections.end() || img.at(store - 1).manual_interaction ||
      img.at(store).manual_interaction)
    return {};
  PostLayoutControlFlowOptions control;
  control.address_space_model =
      address_space_model_for_feature_profile(effective_optimizer_feature_profile(options));
  control.empty_return_target = 1;
  const auto model = control.address_space_model;
  const auto eval = evaluate_indirect_address(reg(selector), projection->magnitude,
                                              IndirectOperationKind::Flow, model);
  if (!eval || !eval->actual_flow_target)
    return {};
  const int target = *eval->actual_flow_target;
  if (!stable_word(selector, projection->magnitude, target, model) ||
      !stable_word(selector, std::string("-") + projection->magnitude, target, model))
    return {};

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
  const auto policy = options.ordinary_decimal_keyboard_input
                          ? NumericRangeInputPolicy::ValidatedOrdinaryDecimalInput
                          : NumericRangeInputPolicy::ValidatedRegisterTransport;
  const auto bounds = prove_post_layout_bank_stack_numeric_values(
      img.code, *f, *lift, img.command, delivered.preloads, 200000, policy);
  if (bounds.exhausted)
    return {};
  UnitSelectorEntryProof proof{target, {}, {}};
  bool any = false;
  for (Id s = 0; s < f->execution_states.size(); ++s) {
    const auto& st = f->execution_states[s];
    if (st.address != store - 1)
      continue;
    const auto it = bounds.x_before_state.find(s);
    if (it == bounds.x_before_state.end() || !it->second.integral ||
        it->second.lower != it->second.upper || (it->second.lower != -1 && it->second.lower != 1) ||
        has_noncanonical_post_layout_counter(st, model) || f->execution_edges[s].size() != 1 ||
        f->execution_edges[s].front().kind != Edge::Fallthrough ||
        f->execution_states[f->execution_edges[s].front().target_state].item_index != store_item)
      return {};
    any = true;
  }
  if (!any)
    return {};
  Source src{img, *graph, *f, *lift, bounds, model};
  Bank bank;
  if (!bank.collect(src, {img.code, delivered.preloads, {}}, selector))
    return {};
  std::set<int> uses;
  for (int p = 0; p < img.size(); ++p) {
    const auto& step = delivered.steps[static_cast<Id>(p)];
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
    const auto& targets = *img.at(p).indirect_flow_targets;
    if (std::none_of(targets.begin(), targets.end(),
                     [&](const auto& label) { return img.label(label) == target; }))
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
    const auto& st = graph->execution_states[i];
    if (proof.discarded_store == st.item_index)
      todo.push_back(i);
    for (const auto& entry : graph->external_entries) {
      if (entry.entry.item_index == store_item)
        return {};
      if (entry.entry.item_index == st.item_index)
        todo.push_back(i);
    }
  }
  std::set<Id> seen;
  while (!todo.empty()) {
    const auto s = todo.back();
    todo.pop_back();
    if (!seen.insert(s).second)
      continue;
    const auto& st = graph->execution_states[s];
    if (st.item_index == store_item)
      continue;
    if (uses.contains(st.address))
      return {};
    for (const auto& e : graph->execution_edges[s])
      todo.push_back(e.target_state);
  }
  if (!discarded_input(img, *f, *lift, store - 1, target))
    return {};
  return proof;
}

} // namespace mkpro::core
