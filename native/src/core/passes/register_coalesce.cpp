#include "mkpro/core/passes/register_coalesce.hpp"
#include "ir_analysis.hpp"

#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/passes/liveness_analysis.hpp"

#include <algorithm>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core::passes {

namespace {

constexpr int kDirectStoreBase = 0x40;
constexpr int kDirectRecallBase = 0x60;

using RegisterSet = std::set<std::string>;
constexpr std::size_t kMaximumHardwareRegisterCount = 16U;

std::optional<std::string> checked_loop_counter_register(const std::string& counter) {
  if (counter == "L0")
    return "0";
  if (counter == "L1")
    return "1";
  if (counter == "L2")
    return "2";
  if (counter == "L3")
    return "3";
  return std::nullopt;
}

bool is_indirect_access(const IrOp& op) {
  return op.kind == IrKind::IndirectStore || op.kind == IrKind::IndirectRecall ||
         op.kind == IrKind::IndirectJump || op.kind == IrKind::IndirectCall ||
         op.kind == IrKind::IndirectCondJump;
}

RegisterSet gather_used_registers(const std::vector<IrOp>& ops) {
  RegisterSet registers;
  for (const IrOp& op : ops) {
    if (op.kind == IrKind::Store || op.kind == IrKind::Recall)
      registers.insert(op.register_name);
    if (is_indirect_access(op)) {
      registers.insert(op.register_name);
      if (const std::optional<std::set<std::string>> memory_targets =
              known_indirect_memory_targets(op)) {
        registers.insert(memory_targets->begin(), memory_targets->end());
      }
    }
    if (op.kind == IrKind::Loop) {
      if (const std::optional<std::string> counter = checked_loop_counter_register(op.counter))
        registers.insert(*counter);
    }
  }
  return registers;
}

bool uses_indirect_access(const std::vector<IrOp>& ops, const std::string& register_name) {
  for (const IrOp& op : ops) {
    if (!is_indirect_access(op))
      continue;
    if (op.register_name == register_name)
      return true;
    if (const std::optional<std::set<std::string>> memory_targets =
            known_indirect_memory_targets(op);
        memory_targets.has_value() && memory_targets->contains(register_name)) {
      return true;
    }
  }
  return false;
}

bool has_unknown_indirect_memory_targets(const std::vector<IrOp>& ops) {
  return std::any_of(ops.begin(), ops.end(), [](const IrOp& op) {
    if (op.kind == IrKind::IndirectRecall && op.meta.discarded_indirect_recall_value)
      return false;
    return (op.kind == IrKind::IndirectStore || op.kind == IrKind::IndirectRecall) &&
           !known_indirect_memory_targets(op).has_value();
  });
}

bool raw_op_blocks_register_reallocation(const IrOp& op) {
  if (!op.meta.raw)
    return false;
  const RegisterEffects effects = register_effects(op);
  return effects.uses_all_registers || effects.may_define_any_register ||
         !effects.uses.empty() || !effects.must_defs.empty() || !effects.may_defs.empty();
}

bool has_raw_register_reallocation_barrier(const std::vector<IrOp>& ops) {
  return std::any_of(ops.begin(), ops.end(), raw_op_blocks_register_reallocation);
}

bool uses_display_focus_sensitive_access(const std::vector<IrOp>& ops,
                                         const std::string& register_name) {
  return std::any_of(ops.begin(), ops.end(), [&](const IrOp& op) {
    return (op.kind == IrKind::Store || op.kind == IrKind::Recall) &&
           op.register_name == register_name && is_display_focus_sensitive(op);
  });
}

bool uses_loop_counter(const std::vector<IrOp>& ops, const std::string& register_name) {
  return std::any_of(ops.begin(), ops.end(), [&](const IrOp& op) {
    if (op.kind != IrKind::Loop)
      return false;
    return checked_loop_counter_register(op.counter) == register_name;
  });
}

bool uses_manual_interaction_register(const std::vector<IrOp>& ops,
                                      const std::string& register_name) {
  return std::any_of(ops.begin(), ops.end(), [&](const IrOp& op) {
    return op.meta.manual_interaction.has_value() && op.register_name == register_name;
  });
}

int coalesced_opcode(IrKind kind, const std::string& register_name) {
  const int base = kind == IrKind::Store ? kDirectStoreBase : kDirectRecallBase;
  return base + register_index(register_name);
}

IrOp rewrite_register_op(const IrOp& op, const std::string& register_name) {
  if (op.kind != IrKind::Store && op.kind != IrKind::Recall)
    return op;

  IrOp rewritten = op;
  const int opcode = coalesced_opcode(op.kind, register_name);
  rewritten.register_name = register_name;
  rewritten.opcode = opcode;
  rewritten.meta.mnemonic = opcode_by_code(opcode).name;
  return rewritten;
}

RegisterSet excluded_registers(const std::vector<IrOp>& ops, const RegisterSet& registers) {
  RegisterSet excluded;
  for (const std::string& reg : registers) {
    if (uses_indirect_access(ops, reg) || uses_display_focus_sensitive_access(ops, reg) ||
        uses_loop_counter(ops, reg) || uses_manual_interaction_register(ops, reg)) {
      excluded.insert(reg);
    }
  }
  return excluded;
}

struct RegisterColor {
  std::string representative;
  RegisterSet members;
};

bool color_accepts(const RegisterInterferenceGraph& graph, const RegisterColor& color,
                   const std::string& reg) {
  return std::none_of(color.members.begin(), color.members.end(),
                      [&](const std::string& member) { return graph.interferes(member, reg); });
}

std::size_t interference_degree(const RegisterInterferenceGraph& graph, const std::string& reg) {
  const auto found = graph.neighbors.find(reg);
  return found == graph.neighbors.end() ? 0U : found->second.size();
}

std::string select_coloring_node(const RegisterInterferenceGraph& graph,
                                 const RegisterSet& unassigned,
                                 const std::map<std::string, std::size_t>& assignments) {
  std::string selected;
  std::size_t selected_saturation = 0;
  std::size_t selected_degree = 0;
  bool has_selected = false;
  for (const std::string& reg : unassigned) {
    std::set<std::size_t> adjacent_colors;
    const auto neighbors = graph.neighbors.find(reg);
    if (neighbors != graph.neighbors.end()) {
      for (const std::string& neighbor : neighbors->second) {
        const auto assignment = assignments.find(neighbor);
        if (assignment != assignments.end())
          adjacent_colors.insert(assignment->second);
      }
    }
    const std::size_t saturation = adjacent_colors.size();
    const std::size_t degree = interference_degree(graph, reg);
    if (!has_selected || saturation > selected_saturation ||
        (saturation == selected_saturation && degree > selected_degree) ||
        (saturation == selected_saturation && degree == selected_degree && reg < selected)) {
      selected = reg;
      selected_saturation = saturation;
      selected_degree = degree;
      has_selected = true;
    }
  }
  return selected;
}

std::vector<RegisterColor> greedy_register_coloring(const RegisterInterferenceGraph& graph,
                                                    const std::vector<std::string>& anchors,
                                                    const std::vector<std::string>& movable) {
  std::vector<RegisterColor> colors;
  std::map<std::string, std::size_t> assignments;
  for (const std::string& anchor : anchors) {
    assignments[anchor] = colors.size();
    colors.push_back(RegisterColor{.representative = anchor, .members = RegisterSet{anchor}});
  }

  RegisterSet unassigned(movable.begin(), movable.end());
  while (!unassigned.empty()) {
    const std::string reg = select_coloring_node(graph, unassigned, assignments);
    std::optional<std::size_t> accepted;
    for (std::size_t color = 0; color < colors.size(); ++color) {
      if (color_accepts(graph, colors.at(color), reg)) {
        accepted = color;
        break;
      }
    }
    if (!accepted.has_value()) {
      accepted = colors.size();
      colors.push_back(RegisterColor{.representative = reg});
    }
    colors.at(*accepted).members.insert(reg);
    assignments[reg] = *accepted;
    unassigned.erase(reg);
  }
  return colors;
}

class OptimalRegisterColoring {
public:
  OptimalRegisterColoring(const RegisterInterferenceGraph& graph,
                          const std::vector<std::string>& anchors,
                          const std::vector<std::string>& movable)
      : graph_(graph), unassigned_(movable.begin(), movable.end()),
        best_(greedy_register_coloring(graph, anchors, movable)), best_count_(best_.size()) {
    for (const std::string& anchor : anchors) {
      assignments_[anchor] = colors_.size();
      colors_.push_back(RegisterColor{.representative = anchor, .members = RegisterSet{anchor}});
    }
  }

  std::vector<RegisterColor> solve() {
    search();
    return best_;
  }

private:
  void search() {
    if (unassigned_.empty()) {
      if (colors_.size() < best_count_) {
        best_ = colors_;
        best_count_ = colors_.size();
      }
      return;
    }
    if (colors_.size() >= best_count_)
      return;

    const std::string reg = select_coloring_node(graph_, unassigned_, assignments_);
    unassigned_.erase(reg);

    for (std::size_t color = 0; color < colors_.size(); ++color) {
      if (!color_accepts(graph_, colors_.at(color), reg))
        continue;
      colors_.at(color).members.insert(reg);
      assignments_[reg] = color;
      search();
      assignments_.erase(reg);
      colors_.at(color).members.erase(reg);
    }

    if (colors_.size() + 1U < best_count_) {
      const std::size_t color = colors_.size();
      colors_.push_back(RegisterColor{.representative = reg, .members = RegisterSet{reg}});
      assignments_[reg] = color;
      search();
      assignments_.erase(reg);
      colors_.pop_back();
    }

    unassigned_.insert(reg);
  }

  const RegisterInterferenceGraph& graph_;
  RegisterSet unassigned_;
  std::map<std::string, std::size_t> assignments_;
  std::vector<RegisterColor> colors_;
  std::vector<RegisterColor> best_;
  std::size_t best_count_ = 0;
};

class PrecoloredRegisterGraphSolver {
public:
  PrecoloredRegisterGraphSolver(const RegisterInterferenceGraph& graph,
                                const PrecoloredRegisterAllocationOptions& options)
      : graph_(graph), options_(options) {
    for (const auto& [node, neighbors] : graph.neighbors) {
      nodes_.insert(node);
      nodes_.insert(neighbors.begin(), neighbors.end());
    }
    for (const auto& [node, color] : options.fixed_colors) {
      (void)color;
      nodes_.insert(node);
    }
    for (const auto& [node, color] : options.preferred_colors) {
      (void)color;
      nodes_.insert(node);
    }
    for (const auto& [node, colors] : options.allowed_colors) {
      (void)colors;
      nodes_.insert(node);
    }
  }

  std::optional<std::map<std::string, int>> solve() {
    if (options_.color_count <= 0)
      return std::nullopt;
    for (const auto& [node, color] : options_.fixed_colors) {
      if (color < 0 || color >= options_.color_count)
        return std::nullopt;
      const auto domain = options_.allowed_colors.find(node);
      if (domain != options_.allowed_colors.end() && !domain->second.contains(color))
        return std::nullopt;
      assignments_[node] = color;
      anchored_colors_.insert(color);
    }
    for (const auto& [node, color] : assignments_) {
      const auto neighbors = graph_.neighbors.find(node);
      if (neighbors == graph_.neighbors.end())
        continue;
      for (const std::string& neighbor : neighbors->second) {
        const auto assigned = assignments_.find(neighbor);
        if (assigned != assignments_.end() && assigned->second == color)
          return std::nullopt;
      }
    }
    for (const auto& [node, color] : assignments_) {
      (void)color;
      nodes_.erase(node);
    }
    if (!greedy_seed()) {
      if (options_.greedy_only && options_.maximum_recoloring_work == 0U)
        return std::nullopt;
      bounded_search_ = options_.greedy_only;
      assignments_.clear();
      nodes_.clear();
      for (const auto& [node, neighbors] : graph_.neighbors) {
        nodes_.insert(node);
        nodes_.insert(neighbors.begin(), neighbors.end());
      }
      for (const auto& [node, color] : options_.fixed_colors) {
        assignments_[node] = color;
        nodes_.erase(node);
      }
      for (const auto& [node, color] : options_.preferred_colors) {
        (void)color;
        if (!assignments_.contains(node))
          nodes_.insert(node);
      }
      for (const auto& [node, colors] : options_.allowed_colors) {
        (void)colors;
        if (!assignments_.contains(node))
          nodes_.insert(node);
      }
      if (!search())
        return std::nullopt;
    }
    return assignments_;
  }

private:
  bool accepts(const std::string& node, int color) const {
    const auto domain = options_.allowed_colors.find(node);
    if (domain != options_.allowed_colors.end() && !domain->second.contains(color))
      return false;
    const auto neighbors = graph_.neighbors.find(node);
    if (neighbors == graph_.neighbors.end())
      return true;
    return std::none_of(neighbors->second.begin(), neighbors->second.end(),
                        [&](const std::string& neighbor) {
                          const auto assigned = assignments_.find(neighbor);
                          return assigned != assignments_.end() && assigned->second == color;
                        });
  }

  std::string select_node() const {
    std::string selected;
    std::size_t selected_remaining = 0;
    std::size_t selected_saturation = 0;
    std::size_t selected_degree = 0;
    bool found = false;
    for (const std::string& node : nodes_) {
      std::set<int> adjacent_colors;
      const auto neighbors = graph_.neighbors.find(node);
      if (neighbors != graph_.neighbors.end()) {
        for (const std::string& neighbor : neighbors->second) {
          const auto assigned = assignments_.find(neighbor);
          if (assigned != assignments_.end())
            adjacent_colors.insert(assigned->second);
        }
      }
      const std::size_t saturation = adjacent_colors.size();
      const std::size_t degree =
          neighbors == graph_.neighbors.end() ? 0U : neighbors->second.size();
      std::size_t remaining = 0;
      if (options_.prioritize_constrained_domains) {
        for (int color = 0; color < options_.color_count; ++color)
          if (accepts(node, color))
            ++remaining;
      }
      const bool same_remaining =
          !options_.prioritize_constrained_domains || remaining == selected_remaining;
      if (!found ||
          (options_.prioritize_constrained_domains && remaining < selected_remaining) ||
          (same_remaining &&
           (saturation > selected_saturation ||
            (saturation == selected_saturation && degree > selected_degree) ||
            (saturation == selected_saturation && degree == selected_degree && node < selected)))) {
        selected = node;
        selected_remaining = remaining;
        selected_saturation = saturation;
        selected_degree = degree;
        found = true;
      }
    }
    return selected;
  }

  std::vector<int> candidate_colors(const std::string& node, bool break_symmetry) const {
    std::vector<int> colors;
    const auto preferred = options_.preferred_colors.find(node);
    if (preferred != options_.preferred_colors.end() && preferred->second >= 0 &&
        preferred->second < options_.color_count && accepts(node, preferred->second)) {
      colors.push_back(preferred->second);
    }

    std::set<int> used_colors;
    for (const auto& [assigned_node, color] : assignments_) {
      (void)assigned_node;
      used_colors.insert(color);
    }
    bool tried_unused_unanchored = false;
    for (int color = 0; color < options_.color_count; ++color) {
      if (std::find(colors.begin(), colors.end(), color) != colors.end() || !accepts(node, color)) {
        continue;
      }
      const bool unused_unanchored =
          !used_colors.contains(color) && !anchored_colors_.contains(color);
      // Domains distinguish unused colors: choosing R0 rather than R1 can
      // consume the only legal register of a later counter/value web.
      if (break_symmetry && options_.allowed_colors.empty() &&
          unused_unanchored && tried_unused_unanchored)
        continue;
      colors.push_back(color);
      if (unused_unanchored)
        tried_unused_unanchored = true;
    }
    return colors;
  }

  // Interchange whole connected components of two colors, never individual
  // conflicting values. Fixed hardware homes and list-color domains are part
  // of the certificate. The caller still proves its data/CFG rewrite.
  bool color_interchange(const std::string& node) {
    // Keep every historical component-repair witness. A fresh search may use
    // only work left after that unchanged attempt, never steal its budget.
    const auto chain_limit = options_.maximum_recoloring_work;
    const auto spend = [&] { return recoloring_work_ < chain_limit && ++recoloring_work_; };
    const auto allowed = [&](const std::string& name, int color) {
      const auto domain = options_.allowed_colors.find(name);
      return domain == options_.allowed_colors.end() || domain->second.contains(color);
    };
    std::vector<int> wanted;
    const auto preferred = options_.preferred_colors.find(node);
    if (preferred != options_.preferred_colors.end() && preferred->second >= 0 &&
        preferred->second < options_.color_count && allowed(node, preferred->second))
      wanted.push_back(preferred->second);
    for (int color = 0; color < options_.color_count; ++color)
      if (allowed(node, color) && std::find(wanted.begin(), wanted.end(), color) == wanted.end())
        wanted.push_back(color);
    const auto neighbors = graph_.neighbors.find(node);
    if (neighbors == graph_.neighbors.end()) return false;
    for (const int first : wanted) {
      for (int second = 0; second < options_.color_count; ++second) {
        if (first == second) continue;
        if (!spend()) return false;
        RegisterSet component;
        std::vector<std::string> pending;
        for (const auto& neighbor : neighbors->second) {
          if (!spend()) return false;
          const auto assigned = assignments_.find(neighbor);
          if (assigned != assignments_.end() && assigned->second == first)
            pending.push_back(neighbor);
        }
        bool valid = !pending.empty();
        while (valid && !pending.empty()) {
          const auto current = pending.back(); pending.pop_back();
          if (!spend()) return false;
          if (!component.insert(current).second) continue;
          const int old = assignments_.at(current);
          const int next = old == first ? second : first;
          if (options_.fixed_colors.contains(current) || !allowed(current, next) ||
              (next == first && neighbors->second.contains(current))) {
            valid = false; break;
          }
          const auto edges = graph_.neighbors.find(current);
          if (edges == graph_.neighbors.end()) continue;
          for (const auto& adjacent : edges->second) {
            if (!spend()) return false;
            const auto assigned = assignments_.find(adjacent);
            if (assigned != assignments_.end() &&
                (assigned->second == first || assigned->second == second))
              pending.push_back(adjacent);
          }
        }
        if (!valid) continue;
        auto candidate = assignments_;
        for (const auto& current : component)
          candidate[current] = candidate.at(current) == first ? second : first;
        candidate[node] = first;
        for (const auto& [source, edges] : graph_.neighbors) {
          const auto a = candidate.find(source);
          if (a == candidate.end()) continue;
          for (const auto& adjacent : edges) {
            if (!spend()) return false;
            const auto b = candidate.find(adjacent);
            if (b != candidate.end() && a->second == b->second) valid = false;
          }
        }
        if (valid) { assignments_ = std::move(candidate); return true; }
      }
    }
    return false;
  }

  bool greedy_seed() {
    const RegisterSet remaining = nodes_;
    for (std::size_t count = 0; count < remaining.size(); ++count) {
      const std::string node = select_node();
      const std::vector<int> colors = candidate_colors(node, true);
      if (colors.empty()) {
        if (!color_interchange(node)) return false;
        nodes_.erase(node);
        continue;
      }
      assignments_[node] = colors.front();
      nodes_.erase(node);
    }
    return true;
  }

  bool search() {
    if (nodes_.empty())
      return true;
    if (bounded_search_) {
      if (recoloring_work_ >= options_.maximum_recoloring_work) return false;
      ++recoloring_work_;
    }
    const std::string node = select_node();
    nodes_.erase(node);
    for (const int color : candidate_colors(node, true)) {
      if (bounded_search_) {
        if (recoloring_work_ >= options_.maximum_recoloring_work) break;
        ++recoloring_work_;
      }
      assignments_[node] = color;
      if (search())
        return true;
      assignments_.erase(node);
    }
    nodes_.insert(node);
    return false;
  }

  const RegisterInterferenceGraph& graph_;
  const PrecoloredRegisterAllocationOptions& options_;
  RegisterSet nodes_;
  std::map<std::string, int> assignments_;
  std::set<int> anchored_colors_;
  std::size_t recoloring_work_ = 0;
  bool bounded_search_ = false;
};

std::map<std::string, std::string>
mapping_from_interference_graph(const std::vector<IrOp>& ops, const RegisterSet& registers,
                                const LivenessInfo& liveness,
                                const RegisterInterferenceGraph& graph,
                                bool allow_live_at_entry_anchor_reuse) {
  const RegisterSet live_at_entry =
      liveness.live_in.empty() ? RegisterSet{} : liveness.live_in.front();
  std::vector<std::string> anchors;
  std::vector<std::string> movable;
  for (const std::string& reg : registers) {
    if (uses_display_focus_sensitive_access(ops, reg) ||
        (live_at_entry.contains(reg) && !allow_live_at_entry_anchor_reuse))
      continue;
    if (live_at_entry.contains(reg) || uses_indirect_access(ops, reg) ||
        uses_loop_counter(ops, reg) ||
        uses_manual_interaction_register(ops, reg)) {
      anchors.push_back(reg);
    } else {
      movable.push_back(reg);
    }
  }

  if (movable.empty())
    return {};

  const std::vector<RegisterColor> colors =
      anchors.size() + movable.size() <= kMaximumHardwareRegisterCount
          ? OptimalRegisterColoring(graph, anchors, movable).solve()
          : greedy_register_coloring(graph, anchors, movable);
  const RegisterSet anchor_set(anchors.begin(), anchors.end());
  std::map<std::string, std::string> mapping;
  for (const RegisterColor& color : colors) {
    // An anchor is tied to its physical register. For an all-movable color,
    // choose the lowest physical register independently of DSATUR traversal.
    // In particular, a proof for the standard profile must prefer R0..Re over
    // the temporary Rf overflow color whenever they can share a lifetime.
    const auto anchored = std::find_if(color.members.begin(), color.members.end(),
                                       [&](const std::string& member) {
                                         return anchor_set.contains(member);
                                       });
    const std::string& representative =
        anchored == color.members.end() ? *color.members.begin() : *anchored;
    for (const std::string& member : color.members) {
      if (member != representative)
        mapping[member] = representative;
    }
  }
  return mapping;
}

struct CoalesceResult {
  std::vector<IrOp> ops;
  int applied = 0;
};

CoalesceResult coalesce_non_overlapping(const std::vector<IrOp>& ops) {
  const std::map<std::string, std::string> mapping = compute_non_overlapping_register_mapping(ops);
  if (mapping.empty())
    return CoalesceResult{.ops = ops, .applied = 0};

  std::vector<IrOp> result;
  result.reserve(ops.size());
  for (const IrOp& op : ops) {
    if (op.kind != IrKind::Store && op.kind != IrKind::Recall) {
      result.push_back(op);
      continue;
    }
    const auto replacement = mapping.find(op.register_name);
    result.push_back(replacement == mapping.end() ? op
                                                  : rewrite_register_op(op, replacement->second));
  }

  return CoalesceResult{.ops = std::move(result), .applied = static_cast<int>(mapping.size())};
}

CoalesceResult coalesce_copies(const std::vector<IrOp>& ops) {
  const RegisterSet registers = gather_used_registers(ops);
  if (registers.size() <= 1U)
    return CoalesceResult{.ops = ops, .applied = 0};

  // Reject impossible copies before requesting the full interference proof.
  std::shared_ptr<const LivenessInfo> liveness;
  std::shared_ptr<const RegisterInterferenceGraph> interference;
  const RegisterSet excluded = excluded_registers(ops, registers);

  std::map<std::string, std::vector<int>> store_indices;
  for (std::size_t index = 0; index < ops.size(); ++index) {
    const IrOp& op = ops.at(index);
    if (op.kind == IrKind::Store) {
      store_indices[op.register_name].push_back(static_cast<int>(index));
    }
  }

  std::map<std::string, std::string> mapping;
  std::set<int> drop_indices;
  for (std::size_t index = 0; index + 1U < ops.size(); ++index) {
    const IrOp& recall = ops.at(index);
    const IrOp& store = ops.at(index + 1U);
    if (recall.kind != IrKind::Recall || store.kind != IrKind::Store)
      continue;

    const std::string& source = recall.register_name;
    const std::string& dest = store.register_name;
    if (source == dest || mapping.contains(dest) || mapping.contains(source))
      continue;
    if (excluded.contains(source) || excluded.contains(dest))
      continue;

    const auto dest_stores = store_indices.find(dest);
    if (dest_stores == store_indices.end() || dest_stores->second.size() != 1U ||
        dest_stores->second.front() != static_cast<int>(index + 1U)) {
      continue;
    }

    if (!interference)
      std::tie(liveness, interference) = shared_default_interference(ops);
    if (interference->interferes(source, dest) || liveness->live_in.at(index).contains(dest))
      continue;

    bool diverges = false;
    if (const auto source_stores = store_indices.find(source);
        source_stores != store_indices.end()) {
      for (const int store_index : source_stores->second) {
        if (liveness->live_out.at(static_cast<std::size_t>(store_index)).contains(dest)) {
          diverges = true;
          break;
        }
      }
    }
    if (diverges)
      continue;

    mapping[dest] = source;
    drop_indices.insert(static_cast<int>(index + 1U));
  }

  if (mapping.empty())
    return CoalesceResult{.ops = ops, .applied = 0};

  std::vector<IrOp> result;
  result.reserve(ops.size() - drop_indices.size());
  for (std::size_t index = 0; index < ops.size(); ++index) {
    if (drop_indices.contains(static_cast<int>(index)))
      continue;
    const IrOp& op = ops.at(index);
    if (op.kind == IrKind::Store || op.kind == IrKind::Recall) {
      const auto replacement = mapping.find(op.register_name);
      result.push_back(replacement == mapping.end() ? op
                                                    : rewrite_register_op(op, replacement->second));
    } else {
      result.push_back(op);
    }
  }

  return CoalesceResult{.ops = std::move(result), .applied = static_cast<int>(mapping.size())};
}

} // namespace

std::optional<std::map<std::string, std::set<int>>>
logical_register_instruction_class_domains(const std::vector<IrOp>& ops) {
  std::map<std::string, std::set<int>> domains;
  const auto restrict_domain = [&](const std::string& name, const std::set<int>& allowed) {
    if (name.empty())
      return false;
    const auto [entry, inserted] = domains.try_emplace(name, allowed);
    if (!inserted) {
      std::set<int> intersection;
      std::set_intersection(entry->second.begin(), entry->second.end(),
                            allowed.begin(), allowed.end(),
                            std::inserter(intersection, intersection.end()));
      entry->second = std::move(intersection);
    }
    return !entry->second.empty();
  };

  for (const IrOp& op : ops) {
    if (op.kind == IrKind::Loop) {
      const OpcodeInfo* instruction = find_opcode_name("F " + op.counter);
      if (!op.meta.logical_register_analysis ||
          !op.meta.logical_register_name.has_value() ||
          !checked_loop_counter_register(op.counter).has_value() ||
          instruction == nullptr || instruction->code != op.opcode ||
          !restrict_domain(*op.meta.logical_register_name, {0, 1, 2, 3})) {
        return std::nullopt;
      }
      continue;
    }
    if (!is_indirect_access(op))
      continue;
    if (!op.meta.logical_register_analysis || op.opcode < 0 || op.opcode > 0xff)
      return std::nullopt;
    const int family = op.opcode & 0xf0;
    const bool matching_kind =
        (op.kind == IrKind::IndirectRecall && family == 0xd0) ||
        (op.kind == IrKind::IndirectStore && family == 0xb0) ||
        (op.kind == IrKind::IndirectJump && family == 0x80) ||
        (op.kind == IrKind::IndirectCall && family == 0xa0) ||
        (op.kind == IrKind::IndirectCondJump &&
         (family == 0x70 || family == 0x90 || family == 0xc0 || family == 0xe0));
    const int selector = op.opcode & 0x0f;
    // Opcode-F selector aliases are not a portable RF class. Keep the
    // independent incumbent rather than infer a profile-specific identity.
    if (!matching_kind || selector == 0x0f)
      return std::nullopt;
    const auto mutation = core::indirect_selector_mutation(selector);
    std::set<int> allowed;
    for (int color = 0; color <= 0x0e; ++color)
      if (core::indirect_selector_mutation(color) == mutation)
        allowed.insert(color);
    if (!restrict_domain(op.register_name, allowed))
      return std::nullopt;
  }
  return domains;
}

std::optional<std::map<std::string, int>>
color_precolored_register_graph(const RegisterInterferenceGraph& graph,
                                const PrecoloredRegisterAllocationOptions& options) {
  return PrecoloredRegisterGraphSolver(graph, options).solve();
}

std::map<std::string, std::string>
compute_non_overlapping_register_mapping(const std::vector<IrOp>& ops,
                                         RegisterCoalesceMappingOptions options) {
  RegisterSet registers = gather_used_registers(ops);
  registers.insert(options.allocated_registers.begin(), options.allocated_registers.end());
  if (registers.size() <= 1U || has_unknown_indirect_memory_targets(ops) ||
      has_raw_register_reallocation_barrier(ops))
    return {};

  const auto [liveness, graph] = shared_default_interference(ops);
  const std::map<std::string, std::string> mapping = mapping_from_interference_graph(
      ops, registers, *liveness, *graph, options.allow_live_at_entry_anchor_reuse);
  if (!options.allow_live_at_entry_anchor_reuse)
    return mapping;

  // Entry-live anchors carry setup values and therefore constrain the
  // regenerated preload layout. If excluding them frees the same number of
  // registers, prefer that less constrained coloring; use entry-anchor reuse
  // only when it proves an additional coalesce.
  const std::map<std::string, std::string> entry_preserving_mapping =
      mapping_from_interference_graph(ops, registers, *liveness, *graph, false);
  return entry_preserving_mapping.size() >= mapping.size() ? entry_preserving_mapping : mapping;
}

PassResult register_coalesce(const std::vector<IrOp>& ops, const PassContext& context) {
  if (ops.empty())
    return PassResult{.ops = {}, .applied = 0, .optimizations = {}};

  if (has_raw_register_reallocation_barrier(ops))
    return PassResult{.ops = ops, .applied = 0, .optimizations = {}};

  std::vector<AppliedOptimization> optimizations;
  std::vector<IrOp> current = ops;
  int applied = 0;

  if (context.options.coalesce_copies) {
    PassResult webs = register_web_copy_coalesce(current, context);
    current = std::move(webs.ops);
    applied += webs.applied;
    optimizations.insert(optimizations.end(), webs.optimizations.begin(),
                         webs.optimizations.end());
    CoalesceResult copies = coalesce_copies(current);
    current = std::move(copies.ops);
    applied += copies.applied;
    if (copies.applied > 0) {
      optimizations.push_back(AppliedOptimization{
          .name = "copy-coalesce",
          .detail = "Coalesced " + std::to_string(copies.applied) +
                    " non-diverging copy assignment(s), dropping the copy and freeing a register.",
      });
    }
  }

  CoalesceResult non_overlap = coalesce_non_overlapping(current);
  current = std::move(non_overlap.ops);
  applied += non_overlap.applied;
  if (non_overlap.applied > 0) {
    optimizations.push_back(AppliedOptimization{
        .name = "register-coalesce",
        .detail = "Coalesced " + std::to_string(non_overlap.applied) +
                  " non-overlapping register live range(s).",
    });
  }

  if (applied == 0)
    return PassResult{.ops = ops, .applied = 0, .optimizations = {}};

  return PassResult{
      .ops = std::move(current),
      .applied = applied,
      .optimizations = std::move(optimizations),
  };
}

IrPass register_coalesce_pass() {
  return IrPass{
      .name = "register-coalesce",
      .run = register_coalesce,
      .layout_safe = true,
  };
}

} // namespace mkpro::core::passes
