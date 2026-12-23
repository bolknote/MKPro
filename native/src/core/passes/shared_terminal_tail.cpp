#include "mkpro/core/passes/shared_terminal_tail.hpp"

#include "mkpro/core/passes/outline.hpp"
#include "mkpro/core/passes/register_coalesce.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core::passes {

namespace {

bool is_shareable_terminal(const IrOp& op) {
  if (has_rewrite_barrier(op))
    return false;
  return op.kind == IrKind::Jump || op.kind == IrKind::IndirectJump || op.kind == IrKind::Return;
}

bool is_shareable_body_op(const IrOp& op) {
  if (has_rewrite_barrier(op))
    return false;
  switch (op.kind) {
  case IrKind::Store:
  case IrKind::Recall:
  case IrKind::IndirectStore:
  case IrKind::IndirectRecall:
  case IrKind::Call:
  case IrKind::IndirectCall:
  case IrKind::Stop:
  case IrKind::Plain:
    return true;
  case IrKind::Label:
  case IrKind::Jump:
  case IrKind::CondJump:
  case IrKind::Loop:
  case IrKind::IndirectJump:
  case IrKind::IndirectCondJump:
  case IrKind::Return:
  case IrKind::OrphanAddress:
    return false;
  }
  return false;
}

std::string op_key(const IrOp& op) {
  switch (op.kind) {
  case IrKind::Store:
    return "store:" + op.register_name;
  case IrKind::Recall:
    return "recall:" + op.register_name;
  case IrKind::IndirectStore:
    return "indirect-store:" + op.register_name;
  case IrKind::IndirectRecall:
    return "indirect-recall:" + op.register_name;
  case IrKind::IndirectJump:
    return "indirect-jump:" + op.register_name;
  case IrKind::IndirectCall:
    return "indirect-call:" + op.register_name;
  case IrKind::Stop:
    return "stop:" + op.semantic;
  case IrKind::Jump:
    return "jump:" + target_key(op.target);
  case IrKind::Call:
    return "call:" + target_key(op.target);
  case IrKind::Return:
    return "return";
  case IrKind::Plain:
    return "plain:" + std::to_string(op.opcode);
  case IrKind::Label:
    return "label:" + op.name;
  case IrKind::CondJump:
    return "cjump:" + op.condition + ":" + target_key(op.target);
  case IrKind::Loop:
    return "loop:" + op.counter + ":" + target_key(op.target);
  case IrKind::IndirectCondJump:
    return "indirect-cjump:" + op.condition + ":" + op.register_name;
  case IrKind::OrphanAddress:
    return "address:" + target_key(op.target);
  }
  return {};
}

IrOp shared_tail_jump(const std::string& label, const IrOp& source) {
  IrOp op;
  op.kind = IrKind::Jump;
  op.target = label;
  op.opcode = 0x51;
  op.meta.mnemonic = "БП";
  op.meta.comment = "shared terminal tail";
  op.meta.source_line = source.meta.source_line;
  op.target_meta.comment = "shared terminal tail";
  return op;
}

} // namespace

static PassResult share_identical_terminal_tails(const std::vector<IrOp>& ops,
                                                 const PassContext& context) {
  (void)context;
  if (has_numeric_outline_flow_target(ops))
    return PassResult{.ops = ops, .applied = 0, .optimizations = {}};

  const std::vector<OutlineCandidate> candidates = collect_suffix_candidates(
      ops, SuffixCollectionConfig{
               .is_terminal = is_shareable_terminal,
               .is_body_op = is_shareable_body_op,
               .op_key = op_key,
           });
  LabelAllocator labels(ops, "__shared_terminal_tail_");
  std::set<int> protected_indexes;
  const std::vector<SelectedOutline> selected =
      select_shared_suffixes(candidates, labels, protected_indexes);
  if (selected.empty())
    return PassResult{.ops = ops, .applied = 0, .optimizations = {}};

  std::map<int, std::vector<std::string>> target_labels;
  struct Replacement {
    int end = 0;
    std::string label;
  };
  std::map<int, Replacement> replacement_by_start;
  int applied = 0;
  int saved_cells = 0;

  for (const SelectedOutline& tail : selected) {
    target_labels[tail.target.start].push_back(tail.label);
    for (const OutlineOccurrence& replacement : tail.replacements) {
      replacement_by_start[replacement.start] =
          Replacement{.end = replacement.end, .label = tail.label};
      ++applied;
      saved_cells += replacement.cells - 2;
    }
  }

  std::vector<IrOp> result;
  result.reserve(ops.size() + target_labels.size());
  for (int index = 0; index < static_cast<int>(ops.size()); ++index) {
    const auto labels_at_index = target_labels.find(index);
    if (labels_at_index != target_labels.end()) {
      for (const std::string& label : labels_at_index->second) {
        IrOp label_op;
        label_op.kind = IrKind::Label;
        label_op.name = label;
        result.push_back(std::move(label_op));
      }
    }

    const auto replacement = replacement_by_start.find(index);
    if (replacement != replacement_by_start.end()) {
      result.push_back(shared_tail_jump(replacement->second.label,
                                        ops.at(static_cast<std::size_t>(index))));
      index = replacement->second.end;
      continue;
    }

    result.push_back(ops.at(static_cast<std::size_t>(index)));
  }

  return PassResult{
      .ops = std::move(result),
      .applied = applied,
      .optimizations =
          {
              AppliedOptimization{
                  .name = "shared-terminal-tail",
                  .detail = "Shared " + std::to_string(applied) +
                            " terminal straight-line tail" + (applied == 1 ? "" : "s") + " (" +
                            std::to_string(saved_cells) + " cell" +
                            (saved_cells == 1 ? "" : "s") + " saved).",
              },
          },
  };
}

// A forward jump and the linear predecessor of its target have the same
// continuation, even through consecutive labels. Move the jump before an
// identical suffix, never into a literal or through a separately entered op.
static bool share_join_suffix(PassResult& result, LabelAllocator& labels) {
  auto& ops = result.ops;
  const auto entries = label_indexes(ops);
  // An empty hardware return may enter physical cell 01 without a label.
  std::size_t prefix = 0;
  for (int cells = 0; cells < 2 && prefix < ops.size(); ++prefix)
    cells += cells_per_op(ops[prefix]);
  const auto movable = [](const IrOp& op) {
    return !has_rewrite_barrier(op) && !is_display_focus_sensitive(op) &&
           !op.procedure_boundary && !op.target_meta.formal_opcode &&
           op.target_meta.roles.empty() && !op.meta.logical_register_analysis &&
           !op.meta.logical_register_name && !op.meta.logical_indirect_memory_targets &&
           !op.meta.borrowed_entry_phase_selector && !op.meta.discarded_indirect_recall_value;
  };
  const auto same_command = [&](const IrOp& a, const IrOp& b) {
    if (a.kind != b.kind || a.opcode != b.opcode || !movable(a) || !movable(b) ||
        a.meta.semantic_call_origins != b.meta.semantic_call_origins ||
        a.meta.roles != b.meta.roles || a.semantic != b.semantic)
      return false;
    // The calling convention belongs to the instruction, not the label.
    // Keep the entire ABI and decline any non-call hardware/proof roles.
    if (a.kind == IrKind::Call)
      return a.target == b.target && std::holds_alternative<std::string>(a.target) &&
             std::all_of(a.meta.roles.begin(), a.meta.roles.end(), [](const auto& role) {
               return role == "stack-argument-function-call" ||
                      role == "stack-ssa-function-call" ||
                      role == "stack-through-function-call" ||
                      role == "function-call-preserves-caller-y";
             });
    if (!a.meta.roles.empty())
      return false;
    if (a.kind == IrKind::Recall || a.kind == IrKind::Store)
      return a.register_name == b.register_name;
    return a.kind == IrKind::Plain && a.opcode >= 0x10 && a.opcode <= 0x13;
  };
  std::size_t best_start = 0, best_jump = 0, best_entry = 0;
  int saved = 0;
  for (std::size_t j = 1; j < ops.size(); ++j) {
    const auto& jump = ops[j];
    if (jump.kind != IrKind::Jump || !movable(jump) || !jump.meta.roles.empty() ||
        !jump.meta.semantic_call_origins.empty() || ops[j - 1].kind != IrKind::Store)
      continue;
    const auto* name = std::get_if<std::string>(&jump.target);
    if (!name || !entries.contains(*name))
      continue;
    std::size_t join = static_cast<std::size_t>(entries.at(*name));
    if (!movable(ops[join]))
      continue;
    while (join > j + 1 && ops[join - 1].kind == IrKind::Label &&
           movable(ops[join - 1]))
      --join;
    int cells = 0;
    for (std::size_t a = j, b = join; a > prefix && b > j + 1;) {
      --a;
      --b;
      if (!same_command(ops[a], ops[b]))
        break;
      cells += cells_per_op(ops[a]);
      // Recall opens a fresh operand; store closes entry before the join.
      // Moving the branch across digits would change entry mode.
      if (ops[a].kind == IrKind::Recall && cells > saved) {
        best_start = a;
        best_jump = j;
        best_entry = b;
        saved = cells;
      }
    }
  }
  if (saved == 0)
    return false;
  IrOp entry;
  entry.kind = IrKind::Label;
  entry.hidden = true;
  entry.name = labels.next();
  ops[best_jump].target = entry.name;
  ops.insert(ops.begin() + static_cast<std::ptrdiff_t>(best_entry), std::move(entry));
  ops.erase(ops.begin() + static_cast<std::ptrdiff_t>(best_start),
            ops.begin() + static_cast<std::ptrdiff_t>(best_jump));
  ++result.applied;
  result.optimizations.push_back({"shared-fallthrough-tail",
      "Shared a single-entry suffix at a symbolic join (" + std::to_string(saved) +
      " cells saved)."});
  return true;
}

static void share_join_suffixes(PassResult& result) {
  // A raw or computed PC may address the middle of a physically moved run.
  if (std::any_of(result.ops.begin(), result.ops.end(), [](const IrOp& op) {
        return op.meta.raw || op.target_meta.formal_opcode || op.kind == IrKind::OrphanAddress ||
               op.kind == IrKind::IndirectCall || op.kind == IrKind::IndirectJump ||
               op.kind == IrKind::IndirectCondJump;
      }))
    return;
  LabelAllocator labels(result.ops, "__shared_join_");
  while (share_join_suffix(result, labels)) {
    // Each rewrite removes at least one instruction. Rebuild label positions
    // because several incoming edges can share overlapping suffixes.
  }
}

PassResult shared_terminal_tail(const std::vector<IrOp>& ops, const PassContext& context) {
  PassResult best = share_identical_terminal_tails(ops, context);
  if (!context.options.register_aware_tail_sharing || !context.options.coalesce_copies ||
      context.options.disable_interprocedural_opts || has_numeric_outline_flow_target(ops))
    return best;

  share_join_suffixes(best);

  // Abstract direct operands only. Calls, indirect selectors and terminal
  // destinations must still match exactly; protected observations stay out.
  const auto movable_region_op = [](const IrOp& op) {
    return !has_rewrite_barrier(op) && !is_display_focus_sensitive(op) &&
           op.meta.roles.empty() && op.target_meta.roles.empty() &&
           op.kind != IrKind::Stop;
  };
  const auto candidates = collect_suffix_candidates(ops, SuffixCollectionConfig{
      .is_terminal = [&](const IrOp& op) {
        return movable_region_op(op) && is_shareable_terminal(op);
      },
      .is_body_op = [&](const IrOp& op) {
        return movable_region_op(op) && is_shareable_body_op(op);
      },
      .op_key = [](const IrOp& op) {
        if (op.kind == IrKind::Store)
          return std::string("store:$");
        if (op.kind == IrKind::Recall)
          return std::string("recall:$");
        return op_key(op);
      },
  });
  std::set<RegisterWebRecoloringRequest> unique_requests;
  for (const auto& candidate : candidates) {
    if (candidate.occurrences.size() < 2)
      continue;
    RegisterWebRecoloringRequest group;
    bool group_differs = false;
    for (std::size_t left = 0; left < candidate.occurrences.size(); ++left) {
      const auto& a = candidate.occurrences[left];
      for (std::size_t right = left + 1; right < candidate.occurrences.size(); ++right) {
        const auto& b = candidate.occurrences[right];
        if (a.end - a.start != b.end - b.start || a.end >= b.start)
          continue;
        RegisterWebRecoloringRequest request;
        bool differs = false;
        for (int offset = 0; offset <= a.end - a.start; ++offset) {
          const auto first = static_cast<std::size_t>(a.start + offset);
          const auto second = static_cast<std::size_t>(b.start + offset);
          if (ops[first].kind != IrKind::Store && ops[first].kind != IrKind::Recall)
            continue;
          request.emplace_back(first, second);
          differs = differs || ops[first].register_name != ops[second].register_name;
        }
        // Equal-looking operands belong in the constraints too: recoloring
        // a different operand must not destroy an already matching suffix.
        if (left == 0) {
          group.insert(group.end(), request.begin(), request.end());
          group_differs = group_differs || differs;
        }
        if (differs)
          unique_requests.insert(std::move(request));
      }
    }
    if (group_differs) {
      std::sort(group.begin(), group.end());
      group.erase(std::unique(group.begin(), group.end()), group.end());
      unique_requests.insert(std::move(group));
    }
  }
  if (unique_requests.empty())
    return best;

  const auto cell_count = [](const std::vector<IrOp>& input) {
    int cells = 0;
    for (const auto& op : input)
      cells += cells_per_op(op);
    return cells;
  };
  int best_cells = cell_count(best.ops);
  const int baseline_cells = best_cells;
  const std::vector<RegisterWebRecoloringRequest> requests(unique_requests.begin(),
                                                         unique_requests.end());
  std::set<std::vector<int>> seen_inputs;
  for_each_register_web_recoloring(ops, context, requests, [&](std::vector<IrOp> recolored) {
    // The producer changes only register opcodes and their matching operands.
    // All labels, instruction positions, other metadata and targets are fixed.
    std::vector<int> fingerprint;
    fingerprint.reserve(recolored.size());
    for (const auto& op : recolored)
      fingerprint.push_back(op.opcode);
    if (!seen_inputs.insert(std::move(fingerprint)).second)
      return;
    PassResult candidate = share_identical_terminal_tails(recolored, context);
    share_join_suffixes(candidate);
    const int cells = cell_count(candidate.ops);
    if (candidate.applied <= 0 || cells >= best_cells)
      return;
    candidate.optimizations.push_back({
        "register-aware-tail-sharing",
        "Shared terminal regions after jointly constraining reaching-definition web "
        "homes; retained all entry, manual, hardware and immutable-pool anchors. "
        "The combined IR uses " + std::to_string(cells) + " rather than " +
        std::to_string(baseline_cells) + " cells; final-layout selection remains separate."});
    best_cells = cells;
    best = std::move(candidate);
  });
  return best;
}

IrPass shared_terminal_tail_pass() {
  return IrPass{
      .name = "shared-terminal-tail",
      .run = shared_terminal_tail,
      .layout_safe = false,
  };
}

} // namespace mkpro::core::passes
