#include "mkpro/core/passes/tail_branch_inversion.hpp"

#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/passes/outline.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace mkpro::core::passes {

namespace {

struct InvertedCondition {
  std::string condition;
  int opcode = 0;
};

std::optional<InvertedCondition> inverted_condition(const std::string& condition) {
  if (condition == "==0")
    return InvertedCondition{.condition = "!=0", .opcode = 0x57};
  if (condition == "!=0")
    return InvertedCondition{.condition = "==0", .opcode = 0x5e};
  if (condition == "<0")
    return InvertedCondition{.condition = ">=0", .opcode = 0x59};
  if (condition == ">=0")
    return InvertedCondition{.condition = "<0", .opcode = 0x5c};
  return std::nullopt;
}

std::map<std::string, int> count_label_refs(const std::vector<IrOp>& ops) {
  std::map<std::string, int> refs;
  for (const IrOp& op : ops) {
    if (op.meta.indirect_flow_targets)
      for (const auto& target : *op.meta.indirect_flow_targets)
        if (const auto* label = std::get_if<std::string>(&target))
          refs[*label] += 1;
    if (op.kind != IrKind::Jump && op.kind != IrKind::CondJump && op.kind != IrKind::Call &&
        op.kind != IrKind::Loop) {
      continue;
    }
    if (const auto* target = std::get_if<std::string>(&op.target))
      refs[*target] += 1;
  }
  return refs;
}

bool plain_return(const IrOp& op) {
  return op.kind == IrKind::Return && op.opcode == 0x52 && !has_rewrite_barrier(op) &&
         !op.meta.manual_interaction && !op.procedure_boundary &&
         op.meta.roles.empty() && op.meta.semantic_call_origins.empty();
}

// No label may enter the removed return. The taken edge must already
// reach the next instruction, possibly through several label aliases.
bool guards_return(const std::vector<IrOp>& ops, std::size_t i) {
  const auto& branch = ops[i];
  if (branch.kind != IrKind::CondJump || i + 2U >= ops.size() ||
      !plain_return(ops[i + 1U]) || has_rewrite_barrier(branch) ||
      branch.meta.manual_interaction || !branch.meta.roles.empty() ||
      !branch.target_meta.roles.empty() || branch.target_meta.formal_opcode)
    return false;
  const auto* target = std::get_if<std::string>(&branch.target);
  if (!target)
    return false;
  for (std::size_t j = i + 2U; j < ops.size() && ops[j].kind == IrKind::Label; ++j) {
    if (ops[j].name == *target)
      return true;
  }
  return false;
}

std::optional<std::size_t> shared_return_landing(const std::vector<IrOp>& ops) {
  for (std::size_t i = 0; i < ops.size(); ++i) {
    if (!guards_return(ops, i))
      continue;
    if (has_numeric_outline_flow_target(ops))
      return std::nullopt;
    for (std::size_t j = 0; j < ops.size(); ++j) {
      if (j != i + 1U && plain_return(ops[j]))
        return j;
    }
    break;
  }
  return std::nullopt;
}

} // namespace

PassResult tail_branch_inversion(const std::vector<IrOp>& ops, const PassContext& context) {
  const auto landing = context.options.exact_terminal_dead_code_elimination
      ? shared_return_landing(ops) : std::nullopt;
  if (!context.options.tail_branch_inversion && !landing)
    return PassResult{.ops = ops, .applied = 0, .optimizations = {}};

  const auto input = lower_ir_to_machine(ops);
  PostLayoutControlFlowOptions flow_options;
  flow_options.address_space_model = address_space_model_for_feature_profile(
      effective_optimizer_feature_profile(context.options));
  const auto input_flow = build_post_layout_control_flow(input, flow_options);
  if (!input_flow.proved)
    return PassResult{.ops = ops};
  std::vector<std::size_t> old_machine;
  std::size_t machine_index = 0;
  for (const auto& op : ops) {
    old_machine.push_back(machine_index);
    machine_index += op.kind == IrKind::Label ? 1U
        : static_cast<std::size_t>(cells_per_op(op));
  }
  std::vector<std::optional<std::size_t>> ir_mapping(ops.size());
  PostLayoutExecutionRelocationOptions transport;
  transport.allow_bypassed_direct_jumps = true;
  const std::map<std::string, int> refs = count_label_refs(ops);
  std::vector<IrOp> result;
  result.reserve(ops.size());
  int applied = 0;
  std::vector<std::size_t> shared_returns;
  const auto return_label = landing ? LabelAllocator(ops, "__shared_return_").next() : std::string{};

  for (int index = 0; index < static_cast<int>(ops.size()); ++index) {
    ir_mapping[static_cast<std::size_t>(index)] = result.size();
    const IrOp& op = ops.at(static_cast<std::size_t>(index));
    const auto* target = std::get_if<std::string>(&op.target);
    if (op.kind != IrKind::CondJump || target == nullptr || has_rewrite_barrier(op)) {
      result.push_back(op);
      continue;
    }

    const std::optional<int> jump_index = next_executable_index(ops, index + 1);
    if (!jump_index.has_value() || *jump_index != index + 1) {
      result.push_back(op);
      continue;
    }
    const IrOp& jump = ops.at(static_cast<std::size_t>(*jump_index));
    const bool to_return = landing && static_cast<std::size_t>(*jump_index) != *landing &&
                           guards_return(ops, static_cast<std::size_t>(index));
    const int label_index = *jump_index + 1;
    if (!to_return) {
      if (!context.options.tail_branch_inversion || jump.kind != IrKind::Jump ||
          has_rewrite_barrier(jump) || label_index >= static_cast<int>(ops.size())) {
        result.push_back(op);
        continue;
      }
      const IrOp& label = ops.at(static_cast<std::size_t>(label_index));
      const auto ref_count = refs.find(label.name);
      if (label.kind != IrKind::Label || label.name != *target || ref_count == refs.end() ||
          ref_count->second != 1) {
        result.push_back(op);
        continue;
      }
    }

    const std::optional<InvertedCondition> inverted = inverted_condition(op.condition);
    if (!inverted.has_value() ||
        !prove_post_layout_direct_conditional_inversion_effects(
            input, input_flow, old_machine[static_cast<std::size_t>(index)])) {
      result.push_back(op);
      continue;
    }

    IrOp inverted_op = op;
    inverted_op.condition = inverted->condition;
    inverted_op.target = to_return ? IrTarget{return_label} : jump.target;
    inverted_op.opcode = inverted->opcode;
    inverted_op.meta.mnemonic = opcode_by_code(inverted->opcode).name;
    if (to_return) {
      inverted_op.meta.comment = "guarded return";
    } else if (op.meta.comment == "case mismatch") {
      inverted_op.meta.comment = op.meta.comment;
    } else {
      inverted_op.meta.comment =
          op.meta.comment.has_value() && op.meta.comment->starts_with("false branch")
              ? std::optional<std::string>{std::string("direct tail branch") +
                                           op.meta.comment->substr(std::string("false branch").size())}
              : std::optional<std::string>{"direct tail branch"};
    }
    inverted_op.target_meta = to_return ? IrTargetMeta{} : jump.target_meta;
    if (to_return)
      inverted_op.target_meta.comment = "shared return";
    result.push_back(std::move(inverted_op));
    transport.inverted_direct_conditional_items.push_back(
        old_machine[static_cast<std::size_t>(index)]);
    if (to_return) {
      // Keep every alias of the old target: it is now the fallthrough.
      shared_returns.push_back(static_cast<std::size_t>(*jump_index));
      index = *jump_index;
    } else {
      index = label_index;
    }
    ++applied;
  }

  if (applied == 0)
    return PassResult{.ops = std::move(result), .applied = 0, .optimizations = {}};

  if (landing && !shared_returns.empty()) {
    // Preserve the identity of the retained return. The relocation proof
    // compares each old frame and its actual continuation, not just depth.
    const std::size_t at = ir_mapping.at(*landing).value();
    IrOp label;
    label.kind = IrKind::Label;
    label.name = return_label;
    result.insert(result.begin() + static_cast<std::ptrdiff_t>(at), std::move(label));
    for (auto& index : ir_mapping) {
      if (index && *index >= at)
        ++*index;
    }
    for (const auto removed : shared_returns)
      ir_mapping[removed] = ir_mapping[*landing];
  }

  const auto output = lower_ir_to_machine(result);
  std::vector<std::size_t> new_machine;
  machine_index = 0;
  for (const auto& op : result) {
    new_machine.push_back(machine_index);
    machine_index += op.kind == IrKind::Label ? 1U
        : static_cast<std::size_t>(cells_per_op(op));
  }
  std::vector<std::optional<std::size_t>> mapping(input.size());
  for (std::size_t i = 0; i < ops.size(); ++i) {
    if (!ir_mapping[i]) continue;
    const auto count = ops[i].kind == IrKind::Label ? 1U
        : static_cast<std::size_t>(cells_per_op(ops[i]));
    for (std::size_t cell = 0; cell < count; ++cell)
      mapping[old_machine[i] + cell] = new_machine[*ir_mapping[i]] + cell;
  }
  if (!prove_post_layout_execution_relocation(
          input, output, input_flow, build_post_layout_control_flow(output, flow_options),
          mapping, transport).proved)
    return PassResult{.ops = ops};

  return PassResult{
      .ops = std::move(result),
      .applied = applied,
      .optimizations =
          {
              AppliedOptimization{
                  .name = "tail-branch-inversion",
                  .detail = "Inverted " + std::to_string(applied) + " branch" +
                            (applied == 1 ? "" : "es") +
                            " with a tail transfer (" + std::to_string(shared_returns.size()) +
                            " shared returns).",
              },
          },
  };
}

IrPass tail_branch_inversion_pass() {
  return IrPass{
      .name = "tail-branch-inversion",
      .run = tail_branch_inversion,
      .layout_safe = false,
  };
}

} // namespace mkpro::core::passes
