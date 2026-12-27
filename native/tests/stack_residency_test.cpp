#include "mkpro/compiler.hpp"
#include "mkpro/core/emit/stack_residency_analysis.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "control_flow_test_support.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::tests {

namespace {

Expression id(std::string name) {
  Expression expression;
  expression.kind = "identifier";
  expression.name = std::move(name);
  return expression;
}

Expression binary(Expression left, std::string op, Expression right) {
  Expression expression;
  expression.kind = "binary";
  expression.op = std::move(op);
  expression.left = std::make_shared<Expression>(std::move(left));
  expression.right = std::make_shared<Expression>(std::move(right));
  return expression;
}

V2Statement assign(std::string target, std::string expr, int line) {
  V2Statement statement;
  statement.kind = "v2_assign";
  statement.target = std::move(target);
  statement.expr = std::move(expr);
  statement.line = line;
  return statement;
}

V2Statement update(std::string target, std::string op, std::string expr, int line) {
  V2Statement statement;
  statement.kind = "v2_update";
  statement.target = std::move(target);
  statement.op = std::move(op);
  statement.expr = std::move(expr);
  statement.line = line;
  return statement;
}

V2Statement empty_if(std::string left, std::string op, std::string right, int line) {
  V2Statement statement;
  statement.kind = "v2_if";
  statement.predicate = V2Predicate{
      .kind = "v2_compare",
      .left = std::move(left),
      .op = std::move(op),
      .right = std::move(right),
  };
  statement.line = line;
  return statement;
}

CompileResult compile_stack_variant(const std::string& source, bool stack_resident_temps = true) {
  CompileOptions options;
  options.budget = 999999;
  options.stack_resident_temps = stack_resident_temps;
  options.disable_candidate_search = true;
  return compile_source(source, options);
}

CompileResult compile_stack_analysis(const std::string& source) {
  CompileOptions options;
  options.analysis = true;
  options.budget = 999999;
  options.stack_resident_temps = true;
  options.disable_candidate_search = true;
  return compile_source(source, options);
}

CompileResult compile_with_candidates(const std::string& source) {
  CompileOptions options;
  options.budget = 999999;
  // This block verifies that candidate search picks the smallest stack-resident
  // dual-temp lowering relative to the non-aggressive baseline/enabled variants
  // (both compiled with disable_candidate_search). The aggressive post-layout
  // indirect-flow rescue is enabled by default and would shrink the selection
  // further, so pin it off to keep the comparison apples-to-apples.
  options.disable_aggressive_post_layout = true;
  return compile_source(source, options);
}

void require_clean_compile(const CompileResult& result, const std::string& context) {
  require(result.implemented,
          context + " should compile" +
              (result.diagnostics.empty()
                   ? std::string{}
                   : ": " + result.diagnostics.front().message));
  for (const Diagnostic& diagnostic : result.diagnostics) {
    require(diagnostic.severity != DiagnosticSeverity::Error,
            context + " should not report errors: " + diagnostic.message);
  }
}

bool has_optimization(const CompileResult& result, const std::string& name) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                     [&](const OptimizationReport& item) { return item.name == name; });
}

int count_steps_with_comment(const CompileResult& result, const std::string& comment) {
  return static_cast<int>(
      std::count_if(result.steps.begin(), result.steps.end(), [&](const ResolvedStep& step) {
        return step.comment.has_value() && *step.comment == comment;
      }));
}

int count_steps_with_comment_prefix_and_opcode(const CompileResult& result,
                                               const std::string& prefix, int opcode) {
  return static_cast<int>(
      std::count_if(result.steps.begin(), result.steps.end(), [&](const ResolvedStep& step) {
        return step.opcode == opcode && step.comment.has_value() &&
               step.comment->starts_with(prefix);
      }));
}

const SizeAbiBlockerReport* find_size_abi_blocker(const CompileResult& result,
                                                  const std::string& kind,
                                                  const std::string& label) {
  const auto it = std::find_if(result.size_attribution.abi_blockers.begin(),
                               result.size_attribution.abi_blockers.end(),
                               [&](const SizeAbiBlockerReport& blocker) {
                                 return blocker.kind == kind && blocker.label == label;
                               });
  return it == result.size_attribution.abi_blockers.end() ? nullptr : &*it;
}

const SizeOpportunityReport* find_size_opportunity(const CompileResult& result,
                                                   const std::string& variant) {
  const auto it = std::find_if(result.size_attribution.opportunities.begin(),
                               result.size_attribution.opportunities.end(),
                               [&](const SizeOpportunityReport& opportunity) {
                                 return opportunity.variant == variant;
                               });
  return it == result.size_attribution.opportunities.end() ? nullptr : &*it;
}

const SizeHelperSummaryReport* find_size_helper(const CompileResult& result,
                                                const std::string& label) {
  const auto it = std::find_if(result.size_attribution.helpers.begin(),
                               result.size_attribution.helpers.end(),
                               [&](const SizeHelperSummaryReport& helper) {
                                 return helper.label == label;
                               });
  return it == result.size_attribution.helpers.end() ? nullptr : &*it;
}

const CandidateReport* find_candidate(const std::vector<CandidateReport>& candidates,
                                      const std::string& variant) {
  const auto it = std::find_if(candidates.begin(), candidates.end(),
                               [&](const CandidateReport& candidate) {
                                 return candidate.variant == variant;
                               });
  return it == candidates.end() ? nullptr : &*it;
}

const SizeNextActionSummaryReport* find_size_next_action(const CompileResult& result,
                                                         const std::string& source,
                                                         const std::string& action) {
  const auto it = std::find_if(result.size_attribution.next_actions.begin(),
                               result.size_attribution.next_actions.end(),
                               [&](const SizeNextActionSummaryReport& next_action) {
                                 return next_action.source == source &&
                                        next_action.action == action;
                               });
  return it == result.size_attribution.next_actions.end() ? nullptr : &*it;
}

} // namespace

void stack_residency_matches_typescript_contract() {
  using core::emit::can_lower_stack_resident_expression;
  using core::emit::analyze_forwardable_value_region;
  using core::emit::find_forwardable_value_region;
  using core::emit::find_stack_resident_fusion_site;
  using core::emit::stack_resident_restore_ops;
  using core::emit::StackResidentRestoreOp;
  using core::emit::statement_preserves_stack_residency;
  using core::emit::summarize_stack_residency_candidates_in_block;

  {
    const std::vector<V2Statement> body = {
        assign("a", "x", 1),
        assign("b", "y", 2),
        update("out", "+=", "a + b", 3),
    };
    const core::emit::StackResidencySummary summary =
        summarize_stack_residency_candidates_in_block(body);
    require(summary.fusion_sites == 1, "stack-residency should detect straight-line fusion");
    require(summary.control_flow_fusions == 0,
            "straight-line fusion should not count as control-flow fusion");
    require(summary.max_live_temps >= 2, "stack-residency should count live temps");
  }

  {
    require(stack_resident_restore_ops(1, 2).empty(),
            "top stack-resident temp should need no restore");
    require(stack_resident_restore_ops(0, 2) ==
                std::vector<StackResidentRestoreOp>{StackResidentRestoreOp::Swap},
            "Y stack-resident temp should restore via swap");
    require(stack_resident_restore_ops(0, 3) ==
                std::vector<StackResidentRestoreOp>{StackResidentRestoreOp::Reverse,
                                                    StackResidentRestoreOp::Swap},
            "Z stack-resident temp should restore via reverse+swap");
    require(stack_resident_restore_ops(0, 4) ==
                std::vector<StackResidentRestoreOp>{StackResidentRestoreOp::Reverse,
                                                    StackResidentRestoreOp::Reverse,
                                                    StackResidentRestoreOp::Swap},
            "T stack-resident temp should restore via reverse+reverse+swap");
  }

  {
    const Expression expr = binary(id("a"), "-", id("b"));
    require(can_lower_stack_resident_expression(expr, {"a", "b"}),
            "stack-residency should accept a binary consumer over two temps");
  }

  {
    const std::vector<V2Statement> body = {
        update("left", "*=", "10", 1),
        update("right", "*=", "10", 2),
        assign("quotient", "int(left / 1000) + int(right / 1000)", 3),
        assign("left", "left - int(left / 1000) * 1000", 4),
        assign("right", "right - int(right / 1000) * 1000", 5),
    };
    const std::optional<core::emit::ForwardableValueRegion> region =
        analyze_forwardable_value_region(body, 0, 2, 5);
    require(region.has_value(),
            "value-lifetime analysis should accept independent self-update producers");
    require(region->definitions.size() == 2 &&
                region->definitions.at(0).target == "left" &&
                region->definitions.at(1).target == "right",
            "value-lifetime analysis should preserve producer order and normalized targets");
    const std::optional<core::emit::ForwardableValueRegion> discovered =
        find_forwardable_value_region(body, 0);
    require(discovered.has_value() && discovered->consumer_begin == 2 &&
                discovered->consumer_end == 5 && discovered->definitions.size() == 2,
            "value-lifetime analysis should discover the first-use-through-overwrite region without a consumer adapter");
  }

  {
    const std::vector<V2Statement> body = {
        update("left", "*=", "10", 1),
        update("right", "*=", "left", 2),
        assign("quotient", "int(left / 1000) + int(right / 1000)", 3),
        assign("left", "left - int(left / 1000) * 1000", 4),
        assign("right", "right - int(right / 1000) * 1000", 5),
    };
    require(!analyze_forwardable_value_region(body, 0, 2, 5).has_value(),
            "value-lifetime analysis must reject cross-dependent producers");
  }

  {
    const std::vector<V2Statement> body = {
        assign("left", "random() * 10", 1),
        update("right", "*=", "10", 2),
        assign("quotient", "int(left / 1000) + int(right / 1000)", 3),
        assign("left", "left - int(left / 1000) * 1000", 4),
        assign("right", "right - int(right / 1000) * 1000", 5),
    };
    require(!analyze_forwardable_value_region(body, 0, 2, 5).has_value(),
            "value-lifetime analysis must reject impure producers");
  }

  {
    const std::vector<V2Statement> body = {
        assign("x", "a + b", 1),
        assign("y", "c + d", 2),
        update("out", "+=", "x * y", 3),
    };
    const std::optional<core::emit::StackResidentFusionSite> site =
        find_stack_resident_fusion_site(body, 0);
    require(site.has_value(), "stack-residency should accept update consumers over temps");
    require(site->consumer.kind == "v2_update" && site->consumer_index == 2,
            "stack-residency should keep the update as the temp consumer");
  }

  {
    const std::vector<V2Statement> body = {
        assign("a", "x", 1),
        assign("b", "y", 2),
        empty_if("x", "==", "0", 3),
        update("out", "+=", "a + b", 4),
    };
    const std::optional<core::emit::StackResidentFusionSite> site =
        find_stack_resident_fusion_site(body, 0);
    require(site.has_value(), "stack-residency should find a control-flow fusion site");
    require(site->crosses_control_flow,
            "stack-residency should mark fusion across stack-preserving control flow");
    require(site->temps.size() == 2, "stack-residency should capture both temps");
    require(site->temps.at(0).assign.target == "a" && site->temps.at(1).assign.target == "b",
            "stack-residency should preserve temp order");
  }

  {
    const std::vector<V2Statement> body = {
        assign("sx", "x", 1),
        assign("sy", "y", 2),
        assign("line", "cell_mask(sx, sy)", 3),
        update("out", "+=", "line", 4),
        assign("sx", "x", 5),
        assign("sy", "y", 6),
        assign("line", "cell_mask(sx, sy)", 7),
    };
    const std::optional<core::emit::StackResidentFusionSite> site =
        find_stack_resident_fusion_site(body, 0);
    require(site.has_value(),
            "stack-residency should treat future reads after overwrite as dead for the current "
            "temp value");
    require(site->consumer_index == 2, "stack-residency should fuse the first cell_mask consumer");
  }

  {
    const V2Statement statement = empty_if("x", "==", "0", 1);
    require(statement_preserves_stack_residency(statement, std::set<std::string>{"a"}),
            "empty if/else should preserve unrelated stack-resident temps");
  }

  const std::string dual_stack = R"mkpro(
program DualStack {
  state {
    x: packed = 1
    y: packed = 2
    z: packed = 0
  }
  loop {
    a = x
    b = y
    z = a + b
    halt(z)
  }
}
)mkpro";

  {
    const CompileResult baseline = compile_stack_variant(dual_stack, false);
    const CompileResult enabled = compile_stack_variant(dual_stack, true);
    const CompileResult selected = compile_with_candidates(dual_stack);
    require_clean_compile(baseline, "baseline dual-temp program");
    require_clean_compile(enabled, "stack-resident dual-temp program");
    require_clean_compile(selected, "candidate-selected dual-temp program");
    require(enabled.steps.size() <= baseline.steps.size(),
            "stack-resident dual-temp program should not grow versus baseline");
    require(selected.steps.size() <= std::min(baseline.steps.size(), enabled.steps.size()),
            "candidate search should not exceed the smallest explicit dual-temp lowering");
  }

  {
    const CompileResult result = compile_stack_variant(dual_stack, true);
    require_clean_compile(result, "stack-resident dual-temp add");
    require(has_optimization(result, "stack-resident-temps") ||
                has_optimization(result, "stack-current-x-scheduling"),
            "stack-resident dual-temp add should report a stack scheduling optimization");
    require(result.steps.size() < 20, "stack-resident dual-temp add should stay compact");
  }

  const std::string update_stack = R"mkpro(
program UpdateStack {
  state {
    a: packed = 2
    b: packed = 3
    c: packed = 4
    d: packed = 5
    out: packed = 0
    x: packed = 0
    y: packed = 0
  }

  loop {
    x = a + b
    y = c + d
    out += x * y
    halt(out)
  }
}
)mkpro";

  {
    const CompileResult baseline = compile_stack_variant(update_stack, false);
    require_clean_compile(baseline, "baseline stack-resident update consumer");
    const CompileResult result = compile_stack_variant(update_stack);
    require_clean_compile(result, "stack-resident update consumer");
    const CompileResult selected = compile_with_candidates(update_stack);
    require_clean_compile(selected, "candidate-selected stack-resident update consumer");
    require(has_optimization(result, "stack-resident-temps"),
            "update consumer should keep both temps on the X/Y/Z/T stack");
    require(count_steps_with_comment(result, "set x") == 0 &&
                count_steps_with_comment(result, "set y") == 0,
            "stack-resident update consumer should not store temporary operands");
    require(count_steps_with_comment(result, "recall x") == 0 &&
                count_steps_with_comment(result, "recall y") == 0,
            "stack-resident update consumer should not recall temporary operands");
    require(count_steps_with_comment(result, "stack-resident update +=") == 1,
            "stack-resident update consumer should accumulate directly into the target");
    require(selected.steps.size() <= std::min(baseline.steps.size(), result.steps.size()),
            "candidate search should select the smaller generic or stack-resident update lowering");
  }

  const std::string subtract_update_stack = R"mkpro(
program SubtractUpdateStack {
  state {
    a: packed = 9
    b: packed = 3
    c: packed = 8
    d: packed = 2
    out: packed = 100
    x: packed = 0
    y: packed = 0
  }

  loop {
    x = a - b
    y = c - d
    out -= x * y
    halt(out)
  }
}
)mkpro";

  {
    const CompileResult result = compile_stack_variant(subtract_update_stack);
    require_clean_compile(result, "stack-resident subtract update consumer");
    require(has_optimization(result, "stack-resident-temps"),
            "subtract update consumer should keep both temps on the X/Y/Z/T stack");
    require(count_steps_with_comment(result, "set x") == 0 &&
                count_steps_with_comment(result, "set y") == 0,
            "subtract update consumer should not store temporary operands");
    require(count_steps_with_comment(result, "recall x") == 0 &&
                count_steps_with_comment(result, "recall y") == 0,
            "subtract update consumer should not recall temporary operands");
    require(count_steps_with_comment(result, "stack-resident update operand order") == 1,
            "subtract update consumer should preserve target-minus-delta order");
    require(count_steps_with_comment(result, "stack-resident update -=") == 1,
            "subtract update consumer should lower the target update directly");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackResidentIndexedUnaryBuiltinUpdateConsumer {
  state {
    cells: packed[1..3] = [10, 20, 30]
    slot: counter 1..3 = 2
    x: packed = -8.75
    y: packed = 3
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    cells[slot] += abs(tmp)
    halt(cells[slot])
  }
}
)mkpro",
                                                       true);
    require_clean_compile(result, "stack-resident indexed unary builtin update consumer");
    require(has_optimization(result, "stack-resident-indexed-temp"),
            "indexed unary update should keep tmp on the stack");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "indexed unary update should not store tmp before the indexed update");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "indexed unary update should not recall tmp inside the indexed update");
    require(count_steps_with_comment(result, "stack temp abs") == 1,
            "indexed unary update should apply abs() to the stack-carried temp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackResidentIndexedSumUpdateConsumer {
  state {
    cells: packed[1..3] = [10, 20, 30]
    slot: counter 1..3 = 2
    x: packed = 1
    y: packed = 2
    bonus: packed = 4
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    cells[slot] += sum(tmp, bonus)
    halt(cells[slot])
  }
}
)mkpro",
                                                       true);
    require_clean_compile(result, "stack-resident indexed sum update consumer");
    require(has_optimization(result, "stack-resident-indexed-temp"),
            "indexed sum update should keep tmp on the stack");
    require(has_optimization(result, "sum-primitive-lowering"),
            "indexed sum update should still lower sum(...) through the primitive path");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "indexed sum update should not store tmp before the indexed update");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "indexed sum update should not recall tmp inside the indexed update");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(R"mkpro(
program StackResidentIndexedInlinePackedScoreUpdateConsumer {
  state {
    cells: packed[1..3] = [10, 20, 30]
    slot: counter 1..3 = 2
    line: packed = 44444.4
    x: counter 0..7 = 1
    y: counter 0..7 = 2
    tmp: counter 0..7 = 0
  }

  loop {
    tmp = x + y
    cells[slot] += packed_score(line, tmp, 0.41200076)
    halt(cells[slot])
  }
}
)mkpro",
                                                options);
    require_clean_compile(result, "stack-resident indexed inline packed_score update consumer");
    require(has_optimization(result, "stack-resident-indexed-temp"),
            "indexed inline packed_score update should keep tmp on the stack");
    require(has_optimization(result, "packed-score-inline-stack-argument-lowering"),
            "indexed inline packed_score update should consume tmp from the stack");
    require(has_optimization(result, "packed-grid-primitive-lowering"),
            "indexed inline packed_score update should still report packed-grid lowering");
    require(!has_optimization(result, "packed-score-stack-helper"),
            "single inline packed_score update should not force the shared helper body");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "indexed inline packed_score update should not store tmp before the indexed update");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "indexed inline packed_score update should not recall tmp inside the indexed update");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(R"mkpro(
program StackResidentProcInlinePackedScoreUpdateConsumer {
  state {
    cells: packed[1..3] = [10, 20, 30]
    slot: counter 1..3 = 2
    line: packed = 44444.4
    x: counter 0..7 = 1
    y: counter 0..7 = 2
    tmp: counter 0..7 = 0
  }

  fn hot() {
    tmp = x + y
    cells[slot] += packed_score(line, tmp, 0.41200076)
  }

  loop {
    hot()
    hot()
    hot()
    halt(cells[slot])
  }
}
)mkpro",
                                                options);
    require_clean_compile(result, "stack-resident proc inline packed_score update consumer");
    require(has_optimization(result, "stack-resident-indexed-temp"),
            "proc inline packed_score update should keep tmp on the stack inside the helper");
    require(has_optimization(result, "packed-score-inline-stack-argument-lowering"),
            "proc inline packed_score update should consume tmp from the stack");
    require(!has_optimization(result, "packed-score-stack-helper"),
            "single static packed_score in proc should not force the shared helper body");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "proc inline packed_score update should not store tmp in the helper body");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "proc inline packed_score update should not recall tmp in the helper body");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.shared_bit_mask_helper_calls = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(R"mkpro(
program StackResidentIndexedBitMaskUpdateConsumer {
  state {
    cells: packed[1..3] = [10, 20, 30]
    slot: counter 1..3 = 2
    x: counter 0..7 = 1
    y: counter 0..7 = 2
    tmp: counter 0..7 = 0
  }

  loop {
    tmp = x + y
    cells[slot] += bit_mask(tmp)
    halt(cells[slot])
  }
}
)mkpro",
                                                options);
    require_clean_compile(result, "stack-resident indexed bit_mask update consumer");
    require(has_optimization(result, "stack-resident-indexed-temp"),
            "indexed bit_mask update should keep tmp on the stack");
    require(has_optimization(result, "bit-mask-helper-stack-argument-call"),
            "indexed bit_mask update should enter the shared helper with tmp in X");
    require(has_optimization(result, "bit-mask-helper-call"),
            "indexed bit_mask update should still use the shared helper body");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "indexed bit_mask update should not store tmp before the indexed update");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "indexed bit_mask update should not recall tmp inside the indexed update");
  }

  {
    const std::string source = R"mkpro(
program RuleStackInputSecondaryEntryProbe {
  state {
    x: packed = 1
    seed: packed = 2
    score: packed = 0
    scratch: packed = 0
  }

  fn cold() {
    scratch = scratch + 1
  }

  fn hot() {
    score = x + 1
    cold()
  }

  loop {
    x = 8
    scratch += 1
    hot()
    x = seed + 1
    hot()
    halt(score + scratch)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "secondary rule stack-input baseline");
    require(count_steps_with_comment(baseline, "recall x") == 1,
            "baseline helper should recall x inside hot");
    // The first hot() falls through to cold(). Composing the standalone
    // cold() call without this entry used to delete the second call and halt.
    control_flow::check_display(baseline, {}, 7, "both hot calls and the final halt");
    require(count_steps_with_comment(baseline, "set x") == 2,
            "both calls need x in memory without the secondary entry");

    CompileOptions stack_input_options = baseline_options;
    stack_input_options.stack_argument_function_entries = true;
    const CompileResult stack_input = compile_source(source, stack_input_options);
    require_clean_compile(stack_input, "secondary rule stack-input entry variant");
    control_flow::check_display(stack_input, {}, 7, "secondary entry must return to halt");
    require(stack_input.steps.size() + 1 == baseline.steps.size(),
            "secondary stack-input entry should save one store");
    require(has_optimization(stack_input, "rule-stack-input-entry-secondary"),
            "partial current-X callsites should compile hot with a secondary stack-input entry");
    require(count_steps_with_comment(stack_input, "regular stack-input preload x") == 1,
            "regular hot entry should preload x before falling into the shared stack-input body");
    require(count_steps_with_comment(stack_input, "set x") == 1,
            "secondary stack-input call should keep only the loop-carried x store");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(R"mkpro(
program StackResidentIndexedPackedScoreUpdateConsumer {
  state {
    cells: packed[1..3] = [10, 20, 30]
    slot: counter 1..3 = 2
    line: packed = 44444.4
    index: counter 0..7 = 3
    tmp: counter 0..7 = 0
  }

  loop {
    tmp = index
    cells[slot] += packed_score(line, tmp, 0.41200076)
    cells[slot] += packed_score(line, index, 0.41200076)
    cells[slot] += packed_score(line, index + 1, 0.41200076)
    halt(cells[slot])
  }
}
)mkpro",
                                                options);
    require_clean_compile(result, "stack-resident indexed packed_score update consumer");
    require(has_optimization(result, "stack-resident-indexed-temp"),
            "indexed packed_score update should keep tmp on the stack");
    require(has_optimization(result, "packed-score-helper-stack-argument-call"),
            "indexed packed_score update should enter the shared helper with tmp in X");
    require(has_optimization(result, "packed-score-stack-helper"),
            "indexed packed_score update should still use the shared helper body");
    require(count_steps_with_comment_prefix_and_opcode(result, "packed_score helper", 0x53) == 3,
            "indexed packed_score update should emit one helper call per scoring term");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "indexed packed_score update should not store tmp before the indexed update");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "indexed packed_score update should not recall tmp inside the indexed update");
  }

  {
    const std::string stack_helper_abi_source = R"mkpro(
program StackHelperAbiAggregation {
  state {
    x: counter 1..4 = 1
    y: counter 1..4 = 2
    sx: counter 1..4 = 1
    sy: counter 1..4 = 1
    line: packed = 0
    out: packed = 0
  }

  loop {
    part_a()
    part_b()
    part_c()
    halt(out)
  }

  fn part_a() {
    sx = x
    sy = y
    line = cell_mask(sx, sy)
    out += line
    sx = x
    sy = y
    line = cell_mask(sx, sy)
    out += line
  }

  fn part_b() {
    sx = x
    sy = y
    line = cell_mask(sx, sy)
    out += line
    sx = x
    sy = y
    line = cell_mask(sx, sy)
    out += line
  }

  fn part_c() {
    sx = x
    sy = y
    line = cell_mask(sx, sy)
    out += line
    sx = x
    sy = y
    line = cell_mask(sx, sy)
    out += line
  }
}
)mkpro";
    const CompileResult result = compile_stack_analysis(stack_helper_abi_source);
    require_clean_compile(result, "stack helper ABI aggregation");
    require(count_steps_with_comment(result, "expr cell_mask(sx, sy)") >= 6,
            "aggregation fixture should reuse the shared cell_mask helper");
    const SizeAbiBlockerReport* blocker =
        find_size_abi_blocker(result, "stack-helper-abi", "cell_mask(sx, sy)");
    require(blocker != nullptr, "size attribution should report stack helper ABI blockers");
    require(blocker->materialize_cells == 12 &&
                blocker->details.contains("stackEntryCandidateCallSites") &&
                blocker->details.at("stackEntryCandidateCallSites") == "6" &&
                blocker->details.contains("grossMaterializeCells") &&
                blocker->details.at("grossMaterializeCells") == "12" &&
                blocker->details.contains("materializeCellsPerCallSite") &&
                blocker->details.at("materializeCellsPerCallSite") == "2" &&
                blocker->details.contains("correctnessStatus") &&
                blocker->details.at("correctnessStatus") ==
                    "requires-stack-argument-entry-or-materialization" &&
                blocker->details.contains("safeFallbackAction") &&
                blocker->details.at("safeFallbackAction") ==
                    "materialize-stack-resident-temps-before-register-entry" &&
                blocker->details.contains("schedulerAction") &&
                blocker->details.at("schedulerAction") == "prove-stack-aware-helper-call" &&
                blocker->details.contains("estimatedStackEntryOverheadCells") &&
                blocker->details.at("estimatedStackEntryOverheadCells") == "11" &&
                blocker->details.contains("estimatedNetSavings") &&
                blocker->details.at("estimatedNetSavings") == "1" &&
                blocker->details.contains("estimatedBreakEvenCallSites") &&
                blocker->details.at("estimatedBreakEvenCallSites") == "6" &&
                blocker->details.contains("additionalCallSitesToBreakEven") &&
                blocker->details.at("additionalCallSitesToBreakEven") == "0" &&
                blocker->details.contains("firstLine") &&
                blocker->details.contains("lastLine") &&
                blocker->details.contains("costModelAction") &&
                blocker->details.at("costModelAction") ==
                    "implement-stack-argument-helper-entry",
            "repeated stack helper ABI report should recognize positive stack-entry "
            "sites");
    const SizeOpportunityReport* opportunity = find_size_opportunity(result, "stack-helper-abi");
    require(opportunity != nullptr && opportunity->savings == 1 &&
                opportunity->candidate_steps == static_cast<int>(result.steps.size()) - 1 &&
                opportunity->details.contains("estimatedNetSavings") &&
                opportunity->details.at("estimatedNetSavings") == "1" &&
                opportunity->details.contains("correctnessStatus") &&
                opportunity->details.at("correctnessStatus") ==
                    "requires-stack-argument-entry-or-materialization" &&
                opportunity->details.contains("safeFallbackAction") &&
                opportunity->details.at("safeFallbackAction") ==
                    "materialize-stack-resident-temps-before-register-entry" &&
                opportunity->details.contains("schedulerAction") &&
                opportunity->details.at("schedulerAction") == "prove-stack-aware-helper-call" &&
                opportunity->details.contains("stackEntryCandidateCallSites") &&
                opportunity->details.at("stackEntryCandidateCallSites") == "6",
            "stack helper ABI opportunity should expose repeated sites as a positive entry");
    const SizeNextActionSummaryReport* cost_action = find_size_next_action(
        result, "costModelAction", "implement-stack-argument-helper-entry");
    require(cost_action != nullptr && cost_action->potential_savings >= 1 &&
                cost_action->best_savings >= 1 &&
                cost_action->best_variant == "stack-helper-abi",
            "positive stack helper ABI estimate should rank implementation as a next action");

    CompileOptions stack_entry_options;
    stack_entry_options.analysis = true;
    stack_entry_options.budget = 999999;
    stack_entry_options.stack_resident_temps = true;
    stack_entry_options.stack_argument_helper_entries = true;
    stack_entry_options.disable_candidate_search = true;
    const CompileResult stack_entry = compile_source(stack_helper_abi_source, stack_entry_options);
    require_clean_compile(stack_entry, "stack helper argument-entry variant");
    require(static_cast<int>(stack_entry.steps.size()) <= static_cast<int>(result.steps.size()) - 1,
            "stack helper argument-entry variant should realize at least the estimated one-cell "
            "stack-entry saving "
            "(baseline " +
                std::to_string(result.steps.size()) + ", stack entry " +
                std::to_string(stack_entry.steps.size()) + ")");
    require(has_optimization(stack_entry, "expression-helper-stack-entry-primary"),
            "stack helper argument-entry variant should emit a primary stack helper entry when "
            "all calls use the stack ABI");
    require(has_optimization(stack_entry, "expression-helper-stack-entry-call"),
            "stack helper argument-entry variant should call the stack helper entry");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_entry, "expr cell_mask(sx, sy) stack entry", 0x53) > 0,
            "stack helper argument-entry variant should route its remaining explicit "
            "cell_mask calls through the stack entry");
    require(find_size_abi_blocker(stack_entry, "stack-helper-abi", "cell_mask(sx, sy)") ==
                nullptr,
            "stack helper argument-entry variant should satisfy the stack-helper ABI blocker");

    const std::string reversed_stack_helper_abi_source = R"mkpro(
program StackHelperAbiReversed {
  state {
    x: counter 1..4 = 1
    y: counter 1..4 = 2
    sx: counter 1..4 = 1
    sy: counter 1..4 = 1
    line: packed = 0
    out: packed = 0
  }

  loop {
    part_a()
    part_b()
    part_c()
    halt(out)
  }

  fn part_a() {
    sx = x
    sy = y
    line = cell_mask(sy, sx)
    out += line
    sx = x
    sy = y
    line = cell_mask(sy, sx)
    out += line
  }

  fn part_b() {
    sx = x
    sy = y
    line = cell_mask(sy, sx)
    out += line
    sx = x
    sy = y
    line = cell_mask(sy, sx)
    out += line
  }

  fn part_c() {
    sx = x
    sy = y
    line = cell_mask(sy, sx)
    out += line
    sx = x
    sy = y
    line = cell_mask(sy, sx)
    out += line
  }
}
)mkpro";
    const CompileResult reversed_result = compile_stack_analysis(reversed_stack_helper_abi_source);
    require_clean_compile(reversed_result, "reversed stack helper ABI aggregation");
    const SizeAbiBlockerReport* reversed_blocker =
        find_size_abi_blocker(reversed_result, "stack-helper-abi", "cell_mask(sy, sx)");
    require(reversed_blocker != nullptr,
            "size attribution should report reversed stack helper ABI blockers");
    require(reversed_blocker->details.contains("estimatedStackEntryOverheadCells") &&
                reversed_blocker->details.at("estimatedStackEntryOverheadCells") == "11" &&
                reversed_blocker->details.contains("estimatedNetSavings") &&
                reversed_blocker->details.at("estimatedNetSavings") == "1" &&
                reversed_blocker->details.contains("costModelAction") &&
                reversed_blocker->details.at("costModelAction") ==
                    "implement-stack-argument-helper-entry",
            "reversed stack helper ABI report should model a stack-entry implementation");

    const CompileResult reversed_stack_entry =
        compile_source(reversed_stack_helper_abi_source, stack_entry_options);
    require_clean_compile(reversed_stack_entry, "reversed stack helper argument-entry variant");
    require(static_cast<int>(reversed_stack_entry.steps.size()) <=
                static_cast<int>(reversed_result.steps.size()) - 1,
            "reversed stack helper argument-entry variant should realize at least the estimated "
            "one-cell stack-entry saving");
    require(has_optimization(reversed_stack_entry, "expression-helper-stack-entry-primary"),
            "reversed stack helper argument-entry variant should emit a primary stack helper "
            "entry when all calls use the stack ABI");
    require(count_steps_with_comment_prefix_and_opcode(
                reversed_stack_entry, "expr cell_mask(sy, sx) stack entry", 0x53) > 0,
            "reversed stack helper argument-entry variant should route its remaining explicit "
            "cell_mask calls through the stack entry");
    require(has_optimization(reversed_stack_entry, "stack-resident-value-pipeline"),
            "reversed stack helper argument-entry variant should use the generic X/Y value "
            "pipeline rather than a primitive-specific helper body");
    require(find_size_abi_blocker(reversed_stack_entry, "stack-helper-abi",
                                  "cell_mask(sy, sx)") == nullptr,
            "reversed stack helper argument-entry variant should satisfy the stack-helper ABI "
            "blocker");

    const std::string stored_assignment_source = R"mkpro(
program StoredAssignmentHelperEntry {
  state {
    left: packed = 1
    right: packed = 2
    source_left: packed = 3
    source_right: packed = 4
    bias: packed = 5
    out: packed = 0
  }

  loop {
    left = source_left
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    out += left + right
    right = source_right
    left = source_left
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    out += left + right
    left = source_left
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    out += left + right
    halt(out)
  }
}
)mkpro";
    const CompileResult stored_assignment =
        compile_source(stored_assignment_source, stack_entry_options);
    require_clean_compile(stored_assignment, "stored-assignment generic helper entry");
    require(has_optimization(stored_assignment, "stored-assignment-helper-stack-entry") &&
                has_optimization(stored_assignment, "expression-helper-stack-entry-primary"),
            "independent persistent assignments should feed a generic shared helper through X/Y");
    const std::string single_x_helper_source = R"mkpro(
program SingleXHelperEntry {
  state {
    left: packed = 1
    right: packed = 2
    source: packed = 3
    bias: packed = 5
    out: packed = 0
  }

  loop {
    left = source
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    left = source
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    left = source
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    halt(out)
  }
}
)mkpro";
    CompileOptions single_x_baseline_options = stack_entry_options;
    single_x_baseline_options.single_x_expression_helper_entries = false;
    const CompileResult single_x_baseline =
        compile_source(single_x_helper_source, single_x_baseline_options);
    CompileOptions single_x_options = stack_entry_options;
    single_x_options.single_x_expression_helper_entries = true;
    const CompileResult single_x = compile_source(single_x_helper_source, single_x_options);
    require_clean_compile(single_x_baseline, "single-X helper-entry baseline");
    require_clean_compile(single_x, "single-X helper-entry candidate");
    require(single_x.steps.size() < single_x_baseline.steps.size() &&
                count_steps_with_comment(single_x,
                                         "stage helper stack argument left") == 0,
            "the explicit single-X candidate should forward each stored producer without "
            "call-site materialization");

    const std::string reordered_single_x_source = R"mkpro(
program ReorderedSingleXHelperEntry {
  state {
    left: packed = 1
    right: packed = 2
    source_left: packed = 3
    source_right: packed = 4
    bias: packed = 5
    out: packed = 0
  }

  loop {
    left = source_left
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    right = source_right
    left = source_left
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    left = source_left
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    halt(out)
  }
}
)mkpro";
    CompileOptions reordered_single_x_baseline_options = stack_entry_options;
    reordered_single_x_baseline_options.stack_resident_temps = false;
    reordered_single_x_baseline_options.single_x_expression_helper_entries = false;
    const CompileResult reordered_single_x_baseline =
        compile_source(reordered_single_x_source, reordered_single_x_baseline_options);
    CompileOptions reordered_single_x_options = reordered_single_x_baseline_options;
    reordered_single_x_options.single_x_expression_helper_entries = true;
    const CompileResult reordered_single_x =
        compile_source(reordered_single_x_source, reordered_single_x_options);
    require_clean_compile(reordered_single_x_baseline,
                          "reordered single-X helper-entry baseline");
    require_clean_compile(reordered_single_x,
                          "reordered single-X helper-entry candidate");
    require(reordered_single_x.steps.size() + 4U ==
                reordered_single_x_baseline.steps.size(),
            "whole-block zero-copy scoring should select the helper input that removes the "
            "shared-body recall and exposes all three producer stores to generic DSE");
    require(has_optimization(reordered_single_x,
                             "stored-assignment-helper-stack-entry") &&
                has_optimization(reordered_single_x,
                                 "expression-helper-stack-entry-primary") &&
                count_steps_with_comment(reordered_single_x, "recall left") + 1 ==
                    count_steps_with_comment(reordered_single_x_baseline, "recall left"),
            "the selected one-X ABI should reorder only independent stores and consume left "
            "directly from X at every compatible call");

    const std::string whole_program_single_x_source = R"mkpro(
program WholeProgramSingleXHelperEntry {
  state {
    left: packed = 1
    right: packed = 2
    source_left: packed = 3
    source_right: packed = 4
    bias: packed = 5
    out: packed = 0
  }

  loop {
    left = source_left
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    use_right_one()
    use_right_two()
    halt(out)
  }

  fn use_right_one() {
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
  }

  fn use_right_two() {
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
  }
}
)mkpro";
    const CompileResult whole_program_single_x =
        compile_source(whole_program_single_x_source, reordered_single_x_options);
    require_clean_compile(whole_program_single_x,
                          "whole-program single-X helper-entry planning");
    require(has_optimization(whole_program_single_x,
                             "expression-helper-single-x-whole-program-plan") &&
                has_optimization(whole_program_single_x,
                                 "expression-helper-stack-entry-primary"),
            "all procedures should agree on the common zero-copy helper input before emission");
    require(count_steps_with_comment(whole_program_single_x,
                                     "stage helper stack argument right") == 0 &&
                count_steps_with_comment(whole_program_single_x, "recall right") == 0,
            "whole-program planning should not materialize the common right input at any "
            "helper call or in the shared body");

    const std::string mixed_assignment_source = R"mkpro(
program MixedAssignmentHelperEntry {
  state {
    left: packed = 1
    right: packed = 2
    source_left: packed = 3
    source_right: packed = 4
    bias: packed = 5
    out: packed = 0
  }

  loop {
    left = source_left
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    left = source_left
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    halt(out)
  }
}
)mkpro";
    CompileOptions mixed_baseline_options = stack_entry_options;
    mixed_baseline_options.stack_argument_helper_entries = false;
    const CompileResult mixed_baseline =
        compile_source(mixed_assignment_source, mixed_baseline_options);
    const CompileResult mixed_assignment =
        compile_source(mixed_assignment_source, stack_entry_options);
    require_clean_compile(mixed_baseline, "mixed helper-entry baseline");
    require_clean_compile(mixed_assignment, "mixed helper-entry materialized call");
    require(mixed_assignment.steps.size() <= mixed_baseline.steps.size() + 1U,
            "materializing a remaining register-backed helper call should have a bounded local "
            "cost before whole-program candidate selection (baseline " +
                std::to_string(mixed_baseline.steps.size()) + ", stack entry " +
                std::to_string(mixed_assignment.steps.size()) + ")");
    require(has_optimization(mixed_assignment, "expression-helper-stack-entry-primary"),
            "all compatible calls should share the primary stack ABI");
    require(has_optimization(mixed_assignment, "dead-helper-argument-store-forwarding"),
            "dead final argument stores should be forwarded directly to the helper stack entry");
    require(count_steps_with_comment_prefix_and_opcode(
                mixed_assignment,
                "expr pow10(left) + int(pow10(0.226 * right)) + bias stack entry",
                0x53) >= 2,
            "compatible stored helper calls should share one primary stack entry");

    // Store forwarding must use the continuation of the enclosing source
    // construct, not just the lexical suffix after the helper expression.
    const std::string live_argument_state = R"mkpro(
  state {
    left: packed = 1
    right: packed = 2
    source_left: packed = 3
    source_right: packed = 4
    bias: packed = 5
    out: packed = 0
    observed: packed = 0
    remaining: counter 0..2 = 2
  }
)mkpro";
    const std::string live_argument_body = R"mkpro(
    left = source_right
    right = source_left
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    left = source_left
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
)mkpro";
    const std::vector<std::pair<std::string, std::string>> live_argument_sources = {
        {"program CallerObservesArguments {\n" + live_argument_state +
            "  loop { fill()\n observe() }\n"
            "  fn fill() {\n" + live_argument_body + "  }\n"
            "  fn observe() { halt(out + 10 * left + right) }\n}\n", "21065"},
        {"program BranchJoinObservesArguments {\n" + live_argument_state +
            "  loop {\n if source_left > 0 {\n" + live_argument_body +
            "    }\n halt(out + 10 * left + right)\n }\n}\n", "21065"},
        {"program BackedgeObservesArguments {\n" + live_argument_state +
            "  while remaining >= 1 {\n observed = 10 * left + right\n" +
            live_argument_body + "    remaining--\n  }\n halt(out + observed)\n}\n", "42096"},
    };
    for (const auto& [source, expected_value] : live_argument_sources) {
      const CompileResult live = compile_source(source, stack_entry_options);
      require_clean_compile(live, "helper arguments live beyond their lexical block");
      require(has_optimization(live, "stored-assignment-helper-stack-entry"),
              "live argument fixture must exercise the stored helper entry lowering: " +
                  source.substr(0, source.find('\n')) + "\n" + live.listing);
      require(!has_optimization(live, "dead-helper-argument-store-forwarding"),
              "caller, branch-join or backedge observations must prevent dropping live stores");
      require(live.steps.size() <= 105U,
              "live argument regression must run on a physical standard MK-61");
      std::vector<int> codes;
      for (const ResolvedStep& step : live.steps)
        codes.push_back(step.opcode);
      emulator::MK61 calculator;
      require(calculator.load_program(codes).diagnostics.empty(),
              "live argument fixture must load without virtual addresses");
      for (const PreloadReport& preload : live.preloads) {
        require(preload.register_name != "f", "standard fixture must not allocate MK61S Rf");
        calculator.set_register(preload.register_name, preload.value);
      }
      calculator.press_sequence({"В/О", "С/П"});
      require(calculator.run_until_stable(20000, 8).stopped,
              "live argument fixture must terminate");
      emulator::MK61 expected;
      expected.input_number(expected_value, true);
      require(calculator.display_text() == expected.display_text(),
              "live helper arguments must remain 3 and 4 across their real continuation: " +
                  calculator.display_text());
    }

    const std::string late_stack_entry_source = R"mkpro(
program LateStackHelperEntry {
  state {
    left: packed = 1
    right: packed = 2
    source_left: packed = 3
    source_right: packed = 4
    bias: packed = 5
    out: packed = 0
  }

  loop {
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    left = source_left
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    left = source_left
    right = source_right
    out += pow10(left) + int(pow10(right * 0.226)) + bias
    halt(out)
  }
}
)mkpro";
    const CompileResult late_stack_entry =
        compile_source(late_stack_entry_source, stack_entry_options);
    require_clean_compile(late_stack_entry, "late stack-helper entry fail-closed case");
    require(!has_optimization(late_stack_entry,
                              "expression-helper-stack-entry-materialized-call") &&
                !has_optimization(late_stack_entry, "expression-helper-stack-entry-primary"),
            "a call emitted before any stack-entry proof must retain the regular helper entry");

    CompileOptions late_single_x_options = stack_entry_options;
    late_single_x_options.single_x_expression_helper_entries = true;
    const CompileResult late_single_x =
        compile_source(late_stack_entry_source, late_single_x_options);
    require_clean_compile(late_single_x, "late single-X helper-entry fail-closed case");
    require(late_single_x.steps.size() < late_stack_entry.steps.size() &&
                has_optimization(late_single_x, "expression-helper-single-x-entry"),
            "a prior regular call should retain its entry while later proved calls use a "
            "smaller secondary single-X ABI and expose its continuation for generic sharing");

    CompileOptions selected_options;
    selected_options.analysis = true;
    selected_options.budget = 999999;
    selected_options.disable_aggressive_post_layout = true;
    const CompileResult selected = compile_source(stack_helper_abi_source, selected_options);
    require_clean_compile(selected, "candidate-searched stack helper argument-entry variant");
    const CandidateReport* stack_entry_candidate =
        find_candidate(selected.rejected_candidates, "stack-resident-helper-entries");
    require(stack_entry_candidate != nullptr && !stack_entry_candidate->selected &&
                stack_entry_candidate->steps == static_cast<int>(stack_entry.steps.size()),
            "candidate search should evaluate stack helper argument-entry lowering even when a "
            "larger shared-body rewrite wins");
  }

  {
    const std::string stack_function_entry_source = R"mkpro(
program StackFunctionEntry {
  state {
    x: packed = 2
    y: packed = 3
    out: packed = 0
  }

  fn combine(a, b) {
    return a + b
  }

  loop {
    out = combine(x, y)
    out += combine(y, x)
    out += combine(x, 4)
    halt(out)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(stack_function_entry_source, baseline_options);
    require_clean_compile(baseline, "stack function entry baseline");
    require(count_steps_with_comment(baseline, "arg a for combine") == 3 &&
                count_steps_with_comment(baseline, "arg b for combine") == 3,
            "baseline should materialize combine arguments in registers at each call site");

    CompileOptions stack_entry_options = baseline_options;
    stack_entry_options.stack_resident_temps = true;
    stack_entry_options.stack_argument_function_entries = true;
    const CompileResult stack_entry =
        compile_source(stack_function_entry_source, stack_entry_options);
    require_clean_compile(stack_entry, "stack function argument-entry variant");
    require(stack_entry.steps.size() < baseline.steps.size(),
            "stack function argument-entry variant should reduce caller argument stores");
    require(has_optimization(stack_entry, "function-stack-entry-primary"),
            "stack function argument-entry variant should emit a callee stack entry");
    require(count_steps_with_comment(stack_entry, "function regular entry") == 0,
            "primary stack-entry combine should not reserve a secondary regular entry");
    require(has_optimization(stack_entry, "function-stack-entry-call"),
            "stack function argument-entry variant should route safe calls through the stack "
            "entry");
    require(count_steps_with_comment(stack_entry, "arg a for combine") == 0 &&
                count_steps_with_comment(stack_entry, "arg b for combine") == 0,
            "stack-entry combine calls should not store caller arguments");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_entry, "call function combine stack entry", 0x53) == 3,
            "all safe combine calls should use the function stack-entry label");
  }

  {
    const std::string nested_stack_function_entry_source = R"mkpro(
program StackFunctionNestedValueEntry {
  state {
    x: packed = 2
    y: packed = 3
    out: packed = 0
  }

  fn norm(n) {
    return n * n
  }

  fn combine(a, b) {
    return norm(a) + norm(b)
  }

  loop {
    out = combine(x, y)
    out += combine(y, x)
    out += combine(x, 4)
    halt(out)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline =
        compile_source(nested_stack_function_entry_source, baseline_options);
    require_clean_compile(baseline, "nested stack function entry baseline");

    CompileOptions stack_entry_options = baseline_options;
    stack_entry_options.stack_resident_temps = true;
    stack_entry_options.stack_argument_function_entries = true;
    const CompileResult stack_entry =
        compile_source(nested_stack_function_entry_source, stack_entry_options);
    require_clean_compile(stack_entry, "nested stack function argument-entry variant");
    require(stack_entry.steps.size() < baseline.steps.size(),
            "nested stack function argument-entry variant should reduce caller argument stores");
    require(has_optimization(stack_entry, "function-stack-entry-primary"),
            "nested stack function argument-entry variant should emit a callee stack entry");
    require(count_steps_with_comment(stack_entry, "function regular entry") == 0,
            "primary nested stack-entry combine should not reserve a secondary regular entry");
    require(has_optimization(stack_entry, "function-stack-entry-call"),
            "nested stack function argument-entry variant should route safe calls through the "
            "stack entry");
    require(has_optimization(stack_entry, "function-stack-entry-nested-call"),
            "nested stack function argument-entry variant should inline nested current-X value "
            "calls");
    require(has_optimization(stack_entry, "stack-resident-value-pipeline"),
            "nested stack function argument-entry variant should evaluate value terms through "
            "X/Y");
    require(count_steps_with_comment(stack_entry, "arg a for combine") == 0 &&
                count_steps_with_comment(stack_entry, "arg b for combine") == 0,
            "nested stack-entry combine calls should not store caller arguments");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_entry, "call function combine stack entry", 0x53) == 3,
            "all safe nested combine calls should use the function stack-entry label");
  }

  {
    const std::string packed_score_function_entry_source = R"mkpro(
program StackFunctionPackedScoreEntry {
  state {
    line: packed = 44444.4
    index: counter 0..7 = 3
    other_line: packed = 33333.3
    other_index: counter 0..7 = 2
    out: packed = 0
  }

  fn score(value_line, value_index) {
    return packed_score(value_line, value_index, 0.41200076)
  }

  loop {
    out = score(line, index)
    out += score(other_line, other_index)
    out += score(line, other_index)
    halt(out)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline =
        compile_source(packed_score_function_entry_source, baseline_options);
    require_clean_compile(baseline, "packed_score function entry baseline");
    require(count_steps_with_comment(baseline, "arg value_line for score") == 0 &&
                count_steps_with_comment(baseline, "arg value_index for score") == 3,
            "baseline packed_score value function should forward the current-X line while "
            "materializing the remaining index parameter");

    CompileOptions stack_entry_options = baseline_options;
    stack_entry_options.stack_resident_temps = true;
    stack_entry_options.stack_argument_function_entries = true;
    const CompileResult stack_entry =
        compile_source(packed_score_function_entry_source, stack_entry_options);
    require_clean_compile(stack_entry, "packed_score function argument-entry variant");
    require(stack_entry.steps.size() < baseline.steps.size(),
            "packed_score function stack-entry variant should reduce parameter traffic");
    require(has_optimization(stack_entry, "function-stack-entry-primary"),
            "packed_score function stack-entry variant should emit a callee stack entry");
    require(count_steps_with_comment(stack_entry, "function regular entry") == 0,
            "primary packed_score stack-entry should not reserve a secondary regular entry");
    require(has_optimization(stack_entry, "function-stack-entry-call"),
            "packed_score function stack-entry variant should route calls through the stack entry");
    require(has_optimization(stack_entry, "packed-score-inline-stack-argument-lowering"),
            "packed_score function stack-entry should lower the shared entry body from stack "
            "args");
    require(count_steps_with_comment(stack_entry, "arg value_line for score") == 0 &&
                count_steps_with_comment(stack_entry, "arg value_index for score") == 0,
            "packed_score function stack-entry calls should not store caller arguments");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_entry, "call function score stack entry", 0x53) == 3,
            "safe packed_score value-function calls should use the stack-entry label");
  }

  {
    const std::string packed_score_sum_entry_source = R"mkpro(
program StackFunctionPackedScoreSumEntry {
  state {
    line: packed = 44444.4
    index: counter 0..7 = 3
    other_line: packed = 33333.3
    other_index: counter 0..7 = 2
    anchor_line: packed = 22222.2
    anchor_index: counter 0..7 = 1
    out: packed = 0
  }

  fn score(value_line, value_index) {
    return packed_score(value_line, value_index, 0.41200076) + packed_score(anchor_line, anchor_index, 0.41200076) + packed_score(other_line, other_index, 0.41200076)
  }

  loop {
    out = score(line, index)
    out += score(other_line, other_index)
    out += score(line, other_index)
    halt(out)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.disable_candidate_search = true;
    baseline_options.packed_score_accumulator_helpers = true;
    const CompileResult baseline =
        compile_source(packed_score_sum_entry_source, baseline_options);
    require_clean_compile(baseline, "packed_score sum function entry baseline");
    require(count_steps_with_comment(baseline, "arg value_line for score") == 3 &&
                count_steps_with_comment(baseline, "arg value_index for score") == 3,
            "baseline packed_score sum value function should materialize both parameters");

    CompileOptions stack_entry_options = baseline_options;
    stack_entry_options.stack_resident_temps = true;
    stack_entry_options.stack_argument_function_entries = true;
    const CompileResult stack_entry =
        compile_source(packed_score_sum_entry_source, stack_entry_options);
    require_clean_compile(stack_entry, "packed_score sum function argument-entry variant");
    require(stack_entry.steps.size() < baseline.steps.size(),
            "packed_score sum function stack-entry variant should reduce parameter traffic");
    require(has_optimization(stack_entry, "function-stack-entry-primary"),
            "packed_score sum function stack-entry variant should emit a callee stack entry");
    require(count_steps_with_comment(stack_entry, "function regular entry") == 0,
            "primary packed_score sum stack-entry should not reserve a secondary regular entry");
    require(has_optimization(stack_entry, "function-stack-entry-call"),
            "packed_score sum function stack-entry variant should route calls through the stack "
            "entry");
    require(has_optimization(stack_entry, "packed-score-stack-resident-sum-accumulator"),
            "packed_score sum function stack-entry should start an accumulator pipeline from the "
            "stack-resident term");
    require(has_optimization(stack_entry, "packed-score-accumulator-helper"),
            "packed_score sum function stack-entry should reuse the accumulator helper for the "
            "remaining terms");
    require(count_steps_with_comment(stack_entry, "arg value_line for score") == 0 &&
                count_steps_with_comment(stack_entry, "arg value_index for score") == 0,
            "packed_score sum stack-entry calls should not store caller arguments");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_entry, "call function score stack entry", 0x53) == 3,
            "safe packed_score sum value-function calls should use the stack-entry label");
  }

  {
    const std::string packed_score_pair_sum_entry_source = R"mkpro(
program StackFunctionPackedScorePairSumEntry {
  state {
    line_a: packed = 44444.4
    index_a: counter 0..7 = 3
    line_b: packed = 33333.3
    index_b: counter 0..7 = 2
    line_c: packed = 22222.2
    index_c: counter 0..7 = 1
    anchor_line: packed = 11111.1
    anchor_index: counter 0..7 = 4
    out: packed = 0
  }

  fn score(value_line_a, value_index_a, value_line_b, value_index_b) {
    return packed_score(value_line_a, value_index_a, 0.41200076) + packed_score(value_line_b, value_index_b, 0.41200076) + packed_score(anchor_line, anchor_index, 0.41200076)
  }

  loop {
    out = score(line_a, index_a, line_b, index_b)
    out += score(line_c, index_c, line_a, index_a)
    halt(out)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.disable_candidate_search = true;
    baseline_options.packed_score_accumulator_helpers = true;
    const CompileResult baseline =
        compile_source(packed_score_pair_sum_entry_source, baseline_options);
    require_clean_compile(baseline, "packed_score pair-sum function entry baseline");
    require(count_steps_with_comment(baseline, "arg value_line_a for score") == 2 &&
                count_steps_with_comment(baseline, "arg value_index_a for score") == 2 &&
                count_steps_with_comment(baseline, "arg value_line_b for score") == 2 &&
                count_steps_with_comment(baseline, "arg value_index_b for score") == 2,
            "baseline packed_score pair-sum value function should materialize all parameters");

    CompileOptions stack_entry_options = baseline_options;
    stack_entry_options.stack_resident_temps = true;
    stack_entry_options.stack_argument_function_entries = true;
    const CompileResult stack_entry =
        compile_source(packed_score_pair_sum_entry_source, stack_entry_options);
    require_clean_compile(stack_entry, "packed_score pair-sum function argument-entry variant");
    require(stack_entry.steps.size() < baseline.steps.size(),
            "packed_score pair-sum stack-entry variant should reduce parameter traffic");
    require(has_optimization(stack_entry, "function-stack-entry-primary"),
            "packed_score pair-sum stack-entry variant should emit a callee stack entry");
    require(has_optimization(stack_entry, "function-stack-entry-call"),
            "packed_score pair-sum stack-entry variant should route calls through the stack "
            "entry");
    require(has_optimization(stack_entry, "packed-score-stack-resident-pair-accumulator"),
            "packed_score pair-sum stack-entry should schedule two stack-resident argument "
            "pairs");
    require(count_steps_with_comment(stack_entry, "arg value_line_a for score") == 0 &&
                count_steps_with_comment(stack_entry, "arg value_index_a for score") == 0 &&
                count_steps_with_comment(stack_entry, "arg value_line_b for score") == 0 &&
                count_steps_with_comment(stack_entry, "arg value_index_b for score") == 0,
            "packed_score pair-sum stack-entry calls should not store caller arguments");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_entry, "call function score stack entry", 0x53) == 2,
            "safe packed_score pair-sum calls should use the function stack-entry label");
  }

  {
    const CompileResult result = compile_stack_analysis(R"mkpro(
program ValueAwareDirectStackInputNestedCall {
  state {
    x: packed
    seed: packed
    scratch: packed = 0
    score: packed = 0
  }

  fn cold() {
    scratch += seed + 1
  }

  fn hot() {
    score = sum(x, x, x, x)
    cold()
  }

  loop {
    hot()
    hot()
    cold()
    halt(score + scratch)
  }
}
)mkpro");
    require_clean_compile(result, "direct stack-input nested-call attribution");
    const SizeHelperSummaryReport* hot = find_size_helper(result, "hot");
    require(hot != nullptr, "size attribution should summarize the hot helper");
    require(hot->details.contains("valueAwareNestedCallLabels") &&
                hot->details.at("valueAwareNestedCallLabels").find("cold") !=
                    std::string::npos,
            "hot helper should expose its nested cold call");
    require(hot->details.contains("valueAwareDirectStackInputNames") &&
                hot->details.at("valueAwareDirectStackInputNames").find("x") !=
                    std::string::npos,
            "x should be classified as directly schedulable before the nested call");
    require(hot->details.contains("valueAwareStackInputMaterializeCellsByName") &&
                hot->details.at("valueAwareStackInputMaterializeCellsByName").find(
                    "x:2m/0e/2c") != std::string::npos,
            "direct stack input attribution should expose inserted/existing/callsite "
            "materialization cost");
    require(hot->details.contains("valueAwareDirectStackInputMaterialization") &&
                hot->details.at("valueAwareDirectStackInputMaterialization") ==
                    "x:2insert/0existing" &&
                hot->details.contains("valueAwareDirectStackInputMaterializationStatus") &&
                hot->details.at("valueAwareDirectStackInputMaterializationStatus") ==
                    "needs-inserted-callsite-recalls",
            "direct stack input attribution should summarize the remaining callsite recall plan");
    require(!hot->details.contains("valueAwareCallPreservationInputNames"),
            "x should not require call-preserving proof when it is not recalled after cold");
    require(hot->details.contains("valueAwareStackInputPlanStatus") &&
                hot->details.at("valueAwareStackInputPlanStatus") == "direct-stack-fit",
            "nested calls should not block profitable stack inputs that are dead before them");
  }

  {
    const std::string source = R"mkpro(
program RuleStackInputPredicateEntryProbe {
  state {
    x: packed = 0
    out: packed = 0
    scratch: packed = 0
  }

  fn cold() {
    scratch = scratch + 1
  }

  fn hot() {
    if 3 == x {
      out = 1
    }
    else {
      out = 2
    }
    cold()
    cold()
    cold()
  }

  loop {
    x = 3
    hot()
    x = 4
    hot()
    halt(out)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "rule stack-input predicate baseline");
    require(count_steps_with_comment(baseline, "recall x") == 1,
            "baseline helper should recall x for the first predicate");
    require(count_steps_with_comment(baseline, "set x") == 2,
            "baseline should materialize x before regular helper calls");

    CompileOptions stack_input_options = baseline_options;
    stack_input_options.stack_argument_function_entries = true;
    const CompileResult stack_input = compile_source(source, stack_input_options);
    require_clean_compile(stack_input, "rule stack-input predicate entry variant");
    require(stack_input.steps.size() + 3U == baseline.steps.size(),
            "predicate stack-input entry should remove the helper recall and now-dead x stores");
    require(has_optimization(stack_input, "rule-stack-input-entry-primary"),
            "predicate stack-input entry variant should compile hot as a primary stack-input entry");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_input, "proc call hot stack-input entry", 0x53) == 2,
            "both natural current-X hot calls should use the stack-input entry");
    require(count_steps_with_comment(stack_input, "recall x") == 0 &&
                count_steps_with_comment(stack_input, "set x") == 0,
            "predicate stack-input entry should consume x directly from X without helper "
            "recalls or dead stores");
  }

  {
    const std::string source = R"mkpro(
program GuardedValueFunctionStackEntryProbe {
  state {
    left: packed = 7
    right: packed = 0
  }

  fn reduce(value, delta) {
    if value == 0 {
      return value
    }
    return abs(value - delta)
  }

  loop {
    left = reduce(left, 1)
    right = reduce(right, 2)
    halt(left + right)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "guarded value function stack-entry baseline");

    CompileOptions stack_entry_options = baseline_options;
    stack_entry_options.stack_argument_function_entries = true;
    const CompileResult stack_entry = compile_source(source, stack_entry_options);
    require_clean_compile(stack_entry, "guarded value function stack entry");
    require(stack_entry.steps.size() + 5U <= baseline.steps.size(),
            "guarded stack entry should remove parameter stores and callee recalls");
    require(has_optimization(stack_entry, "function-stack-entry-guarded-return"),
            "guarded value function should preserve its arguments across both return paths");
    require(count_steps_with_comment(stack_entry, "arg value for reduce") == 0 &&
                count_steps_with_comment(stack_entry, "arg delta for reduce") == 0,
            "guarded stack-entry calls should not materialize parameter registers");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_entry, "call function reduce stack entry", 0x53) == 2,
            "both guarded value function calls should use the stack entry");
  }

  {
    const std::string source = R"mkpro(
program StackSsaGuardedPackedDigitProbe {
  state {
    changed: packed = 0
    unchanged: packed = 0
    pad1: packed = 0
    pad2: packed = 0
    pad3: packed = 0
  }

  fn adjust(packet, delta) {
    if packet == 0 {
      return packet
    }
    return digit_set(
      packet,
      int(lg(packet)) + 1,
      abs(digit_at(packet, int(lg(packet)) + 1) - delta))
  }

  loop {
    changed = adjust(12345678, 4)
    unchanged = adjust(0, 7)
    pad1 = 1
    pad2 = 2
    pad3 = 3
    halt(changed + unchanged + pad1 + pad2 + pad3)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.stack_argument_function_entries = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "guarded stack-SSA function-entry baseline");

    CompileOptions optimized_options = baseline_options;
    optimized_options.stack_through_function_entries = true;
    optimized_options.stack_ssa_function_entries = true;
    const CompileResult optimized = compile_source(source, optimized_options);
    require_clean_compile(optimized, "guarded stack-SSA function entry");
    require(optimized.steps.size() < baseline.steps.size(),
            "guarded stack-SSA entry should remove the deferred parameter spill");
    require(has_optimization(optimized, "function-stack-ssa-guarded-entry"),
            "guarded function should use the generic stack-SSA ABI");
    require(has_optimization(optimized, "current-xy-packed-digit-rmw"),
            "packed-digit RMW should consume its single-use operand from Y");
    require(count_steps_with_comment(optimized,
                                     "stack-ssa false-path spill param delta") == 0,
            "single-use Y operand should not be materialized");
    require(count_steps_with_comment(optimized, "recall delta") == 0,
            "single-use Y operand should not be recalled");
  }

  {
    const std::string source = R"mkpro(
program BranchCarriedPayloadProbe {
  state {
    seed: packed = 0.25
    guard: packed = 0
    payload: packed = 0
    left: packed = 10
    right: packed = 20
  }

  fn draw(scale) {
    seed = frac(seed * 7 + pi())
    return int(seed * scale)
  }

  fn distribute() {
    guard = draw(2)
    payload = draw(5)
    if guard == 0 {
      left += payload
    }
    else {
      right += payload
    }
  }

  loop {
    distribute()
    halt(left + right)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "branch-carried payload baseline");

    CompileOptions optimized_options = baseline_options;
    optimized_options.branch_y_payload_forwarding = true;
    const CompileResult optimized = compile_source(source, optimized_options);
    require_clean_compile(optimized, "branch-carried payload forwarding");
    require(has_optimization(optimized, "branch-y-payload-forwarding"),
            "two-way single-use payload should remain below its zero-tested guard");
    require(optimized.steps.size() < baseline.steps.size(),
            "branch-carried payload forwarding should reduce machine cells");
    require(count_steps_with_comment(optimized, "set payload") == 0 &&
                count_steps_with_comment(optimized, "recall payload") == 0,
            "branch-carried payload should not be materialized or recalled");

    CompileOptions stack_call_options = optimized_options;
    stack_call_options.stack_resident_temps = true;
    stack_call_options.stack_argument_function_entries = true;
    stack_call_options.stack_through_function_entries = true;
    const CompileResult stack_call = compile_source(source, stack_call_options);
    require_clean_compile(stack_call, "interprocedural Y-value forwarding");
    require(has_optimization(stack_call, "interprocedural-y-value-forwarding"),
            "a proved one-result stack call should preserve the previous producer in Y");
    require(count_steps_with_comment(stack_call, "recall guard") == 0,
            "a guard carried through a stack call should not be recalled");
    require(count_steps_with_comment(stack_call, "set guard") == 0,
            "ordinary DSE should remove the now-unread guard store");

    const CompileResult guard_clobber = compile_source(R"mkpro(
program BranchCarriedGuardClobberNegative {
  state {
    guard: packed = 0
    payload: packed = 0
    left: packed = 10
    right: packed = 20
  }

  fn first(scale) {
    return scale - 2
  }

  fn rewrite_guard(scale) {
    guard = 1
    return guard + scale
  }

  fn distribute() {
    guard = first(2)
    payload = rewrite_guard(5)
    if guard == 0 {
      left += payload
    }
    else {
      right += payload
    }
  }

  loop {
    distribute()
    halt(left + right)
  }
}
)mkpro",
                                                       stack_call_options);
    require_clean_compile(guard_clobber,
                          "interprocedural Y-value guard-clobber negative probe");
    require(!has_optimization(guard_clobber, "interprocedural-y-value-forwarding"),
            "a payload call that accesses the guard must not forward its caller value through Y");
    require(count_steps_with_comment(guard_clobber, "recall guard") == 1,
            "a clobbered guard must still be recalled from its authoritative register");

    const CompileResult impure_payload = compile_source(R"mkpro(
program BranchCarriedPayloadNonCommutativeNegative {
  state {
    seed: packed = 0.25
    guard: packed = 0
    payload: packed = 0
    left: packed = 10
    right: packed = 20
  }

  fn draw(scale) {
    seed = frac(seed * 7 + pi())
    return int(seed * scale)
  }

  fn distribute() {
    guard = draw(2)
    payload = random()
    if guard == 0 {
      left -= payload
    }
    else {
      right += payload
    }
  }

  loop {
    distribute()
    halt(left + right)
  }
}
)mkpro",
                                                        optimized_options);
    require_clean_compile(impure_payload,
                          "branch-carried noncommutative payload negative probe");
    require(!has_optimization(impure_payload, "branch-y-payload-forwarding"),
            "noncommutative branch payload consumption must fail closed");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.disable_candidate_search = true;
    options.branch_y_payload_forwarding = true;
    const std::string distribution = R"mkpro(
program PayloadLifetime {
  state {
    left: packed = 2
    right: packed = 4
    payload: packed = 0
    guard: packed = 0
  }
  fn distribute() {
    guard = random()
    payload = random()
    if guard == 0 {
      left += payload
    } else {
      right += payload
    }
  }
  loop {
    distribute()
)mkpro";
    const std::string observe = "    halt(payload)\n  }\n}\n";
    const auto reused = compile_source(
        distribution + "    payload = left + right\n" + observe, options);
    const auto live = compile_source(distribution + observe, options);
    require_clean_compile(reused, "caller overwrites the payload");
    require_clean_compile(live, "caller observes the payload");
    require(has_optimization(reused, "branch-y-payload-forwarding"),
            "a read of the next definition must not force a spill in the callee");
    require(!has_optimization(live, "branch-y-payload-forwarding"),
            "a caller read of the reaching definition must keep the store");
  }

  {
    const std::string source = R"mkpro(
program StackSsaThreeParameterNegativeProbe {
  state {
    out: packed = 0
  }

  fn adjust(packet, delta, bias) {
    if packet == 0 {
      return packet
    }
    return digit_set(
      packet,
      int(lg(packet)) + 1,
      abs(digit_at(packet, int(lg(packet)) + 1) - delta)) + bias
  }

  loop {
    out = adjust(12345678, 4, 1)
    halt(out)
  }
}
)mkpro";
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.stack_argument_function_entries = true;
    options.stack_through_function_entries = true;
    options.stack_ssa_function_entries = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(source, options);
    require_clean_compile(result, "three-parameter guarded stack-SSA negative probe");
    require(!has_optimization(result, "function-stack-ssa-guarded-entry"),
            "guarded stack-SSA ABI must fail closed for unsupported arity");
    require(!has_optimization(result, "current-xy-packed-digit-rmw"),
            "current-X/Y packed lowering must not run without a proved two-value ABI");
  }

  {
    const std::string source = R"mkpro(
program StackThroughFunctionEntryProbe {
  state {
    seed: packed = 0.25
    left: packed = 0
    right: packed = 0
    pad1: packed = 0
    pad2: packed = 0
    pad3: packed = 0
  }

  fn scaled(scale) {
    seed = frac(7 * seed + pi())
    return int(seed * scale)
  }

  loop {
    left = scaled(2)
    right = scaled(5)
    pad1 = 1
    pad2 = 2
    pad3 = 3
    halt(left + right + pad1 + pad2 + pad3)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.stack_argument_function_entries = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "materialized single-parameter function entry baseline");
    require(has_optimization(baseline, "function-stack-entry-materialized-params"),
            "baseline should materialize the carried parameter in the shared callee");

    CompileOptions stack_through_options = baseline_options;
    stack_through_options.stack_through_function_entries = true;
    const CompileResult stack_through = compile_source(source, stack_through_options);
    require_clean_compile(stack_through, "stack-through function entry");
    require(stack_through.steps.size() < baseline.steps.size(),
            "stack-through entry should remove the shared parameter spill and recall");
    require(has_optimization(stack_through, "function-stack-through-param"),
            "independent producer should carry the entry parameter through Y");
    require(count_steps_with_comment(stack_through, "stack-entry param scale") == 0,
            "stack-through entry should not materialize its parameter");
  }

  {
    const std::string source = R"mkpro(
program StackThroughObservableTailNegativeProbe {
  state {
    seed: packed = 0.25
    out: packed = 0
  }

  fn scaled(scale) {
    seed = frac(7 * seed + pi())
    return int(seed * scale)
  }

  loop {
    out = scaled(2)
    halt(out)
  }
}
)mkpro";
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.stack_argument_function_entries = true;
    options.stack_through_function_entries = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(source, options);
    require(!result.implemented,
            "stack-through entry must fail closed when halt observes a lower-stack difference");
    require(std::any_of(result.diagnostics.begin(), result.diagnostics.end(),
                        [](const Diagnostic& diagnostic) {
                          return diagnostic.severity == DiagnosticSeverity::Error &&
                                 diagnostic.message.find(
                                     "Stack-through function entry rejected") !=
                                     std::string::npos;
                        }),
            "unsafe stack-through continuation should report its failed proof");
  }

  {
    const std::string source = R"mkpro(
program MaterializedFunctionStackEntryProbe {
  state {
    left: packed = 7
    right: packed = 3
    score: packed = 0
  }

  fn apply(value, delta) {
    score += value
    return value - delta
  }

  loop {
    left = apply(left, 1)
    right = apply(right, 2)
    left = apply(left, 1)
    halt(left + right + score)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "materialized function stack-entry baseline");

    CompileOptions stack_entry_options = baseline_options;
    stack_entry_options.stack_argument_function_entries = true;
    const CompileResult stack_entry = compile_source(source, stack_entry_options);
    require_clean_compile(stack_entry, "materialized function stack entry");
    require(stack_entry.steps.size() + 2U == baseline.steps.size(),
            "shared two-parameter materialization should save two cells across three calls");
    require(has_optimization(stack_entry, "function-stack-entry-materialized-params"),
            "general function body should use the materialized stack-entry ABI");
    require(count_steps_with_comment(stack_entry, "arg value for apply") == 0 &&
                count_steps_with_comment(stack_entry, "arg delta for apply") == 0,
            "materialized stack-entry calls should remove caller parameter stores");
    require(count_steps_with_comment(stack_entry, "stack-entry param value") == 1 &&
                count_steps_with_comment(stack_entry, "stack-entry param delta") == 1,
            "shared stack-entry prologue should materialize each parameter exactly once");
  }

  {
    const std::string source = R"mkpro(
program TailCallFunctionStackEntryNegativeProbe {
  state {
    x: packed = 7
    y: packed = 3
    out: packed = 0
  }

  fn target(value, delta) {
    return value - delta
  }

  fn forward(value, delta) {
    return target(value, delta)
  }

  loop {
    out = target(x, y)
    out += target(x, 1)
    out += forward(x, 2)
    halt(out)
  }
}
)mkpro";
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.stack_argument_function_entries = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(source, options);
    require_clean_compile(result, "tail-call function stack-entry negative");
    require(count_steps_with_comment_prefix_and_opcode(
                result, "call function target stack entry", 0x53) == 0,
            "a direct tail-call target must retain its register entry ABI");
    require(count_steps_with_comment(result, "arg value for target") > 0,
            "tail-call target arguments must remain materialized for every entry path");
  }

  {
    const std::string source = R"mkpro(
program RuleStackInputEntryRetainedStateReadProbe {
  state {
    x: packed = 3
    score: packed = 0
    flag: packed = 0
  }

  fn uses_x() {
    score = score + x
  }

  fn hot() {
    if x == 1 {
      flag = 1
    }
    else {
      uses_x()
    }
  }

  loop {
    hot()
    x--
    hot()
    x++
    hot()
    halt(score + x + flag)
  }
}
)mkpro";
    CompileOptions stack_input_options;
    stack_input_options.budget = 999999;
    stack_input_options.stack_resident_temps = true;
    stack_input_options.stack_argument_function_entries = true;
    stack_input_options.disable_candidate_search = true;
    const CompileResult stack_input = compile_source(source, stack_input_options);
    require_clean_compile(stack_input, "rule stack-input retained state read variant");
    require(has_optimization(stack_input, "rule-stack-input-entry-secondary"),
            "secondary stack-input entry should still handle the first predicate from X");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_input, "proc call hot stack-input entry", 0x53) == 0,
            "retained stores should keep secondary stack-input calls on the regular entry");
    require(count_steps_with_comment(stack_input, "regular stack-input preload x") == 1,
            "the ordinary hot call should use the regular preload entry");
    require(count_steps_with_comment(stack_input, "set x") == 2,
            "stack-carried updates must keep x stores when the callee reads x after entry");
    require(!has_optimization(stack_input, "stack-carried-update"),
            "stored-state reads after entry should block no-store stack-carried updates");
    require(count_steps_with_comment(stack_input, "recall x") >= 1,
            "the later nested state read should still recall the stored x value");
  }

  {
    const std::string source = R"mkpro(
program RuleStackInputUpdateEntryProbe {
  state {
    x: packed = 0
    score: packed = 10
    scratch: packed = 0
  }

  fn cold() {
    scratch = scratch + 1
  }

  fn hot() {
    score += x + 1
    cold()
    cold()
    cold()
  }

  loop {
    x = 3
    hot()
    x = 4
    hot()
    halt(score)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "rule stack-input update baseline");
    require(count_steps_with_comment(baseline, "recall x") == 1,
            "baseline helper should recall x for the first update");
    require(count_steps_with_comment(baseline, "set x") == 2,
            "baseline should materialize x before regular helper calls");

    CompileOptions stack_input_options = baseline_options;
    stack_input_options.stack_argument_function_entries = true;
    const CompileResult stack_input = compile_source(source, stack_input_options);
    require_clean_compile(stack_input, "rule stack-input update entry variant");
    require(stack_input.steps.size() + 3U == baseline.steps.size(),
            "update stack-input entry should remove the helper recall and now-dead x stores");
    require(has_optimization(stack_input, "rule-stack-input-entry-primary"),
            "update stack-input entry variant should compile hot as a primary stack-input entry");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_input, "proc call hot stack-input entry", 0x53) == 2,
            "both natural current-X hot calls should use the stack-input entry");
    require(count_steps_with_comment(stack_input, "recall x") == 0 &&
                count_steps_with_comment(stack_input, "set x") == 0,
            "update stack-input entry should consume x directly from X without helper recalls "
            "or dead stores");
    require(count_steps_with_comment(stack_input, "stack-input update +=") == 1,
            "update stack-input entry should use the direct update pipeline");
  }

  {
    const std::string source = R"mkpro(
program RuleStackInputSubUpdateEntryProbe {
  state {
    x: packed = 0
    score: packed = 20
    scratch: packed = 0
  }

  fn cold() {
    scratch = scratch + 1
  }

  fn hot() {
    score -= x
    cold()
    cold()
    cold()
  }

  loop {
    x = 3
    hot()
    x = 4
    hot()
    halt(score)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "rule stack-input subtract update baseline");
    require(count_steps_with_comment(baseline, "recall x") == 1,
            "baseline helper should recall x for the subtract update");
    require(count_steps_with_comment(baseline, "set x") == 2,
            "baseline should materialize x before regular helper calls");

    CompileOptions stack_input_options = baseline_options;
    stack_input_options.stack_argument_function_entries = true;
    const CompileResult stack_input = compile_source(source, stack_input_options);
    require_clean_compile(stack_input, "rule stack-input subtract update entry variant");
    require(stack_input.steps.size() + 2U == baseline.steps.size(),
            "subtract update stack-input entry should account for the needed operand-order swap");
    require(has_optimization(stack_input, "rule-stack-input-entry-primary"),
            "subtract update stack-input entry variant should compile hot as a primary "
            "stack-input entry");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_input, "proc call hot stack-input entry", 0x53) == 2,
            "both natural current-X hot calls should use the subtract stack-input entry");
    require(count_steps_with_comment(stack_input, "recall x") == 0 &&
                count_steps_with_comment(stack_input, "set x") == 0,
            "subtract update stack-input entry should consume x directly from X without helper "
            "recalls or dead stores");
    require(count_steps_with_comment(stack_input, "stack-input update operand order") == 1,
            "subtract update stack-input entry should preserve target-minus-delta order");
    require(count_steps_with_comment(stack_input, "stack-input update -=") == 1,
            "subtract update stack-input entry should use the direct subtract pipeline");
  }

  // The repeated input must survive x + 1. Dropping its last store
  // used to add the stale Y value 6 instead of x = 5, yielding 17.
  // With an independent second operand the store is still redundant.
  for (const bool reuse_x : {false, true}) {
    const std::string source = std::string{R"mkpro(
program RuleStackInputDelayedAssignmentEntryProbe {
  state {
    x: packed = 0
    seed: packed = 2
    guard: flag = 0
    score: packed = 0
    scratch: packed = 0
  }

  fn cold() {
    scratch = scratch + 1
  }

  fn hot() {
    score = x + 1
    cold()
    cold()
    cold()
  }

  fn use_x() {
    scratch = x + 1
    scratch += )mkpro"} + (reuse_x ? "x" : "seed") + R"mkpro(
  }

  loop {
    x = seed + 1
    if guard {
    }
    hot()
    x = seed + 2
    if guard {
    }
    hot()
    x = seed + 3
    use_x()
    halt(score + scratch)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "rule delayed stack-input assignment baseline");
    const int stores = count_steps_with_comment(baseline, "set x");
    require(stores == 2 || (reuse_x && stores == 3),
            "only a shared operand may need the final inline use_x store");
    control_flow::check_display(baseline, {}, reuse_x ? 16 : 13,
                                "baseline must add the original second operand");
    require(count_steps_with_comment(baseline, "recall x") >= 1,
            "baseline should retain the ordinary hot helper recall");

    CompileOptions stack_input_options = baseline_options;
    stack_input_options.stack_argument_function_entries = true;
    const CompileResult stack_input = compile_source(source, stack_input_options);
    require_clean_compile(stack_input, "rule delayed stack-input assignment variant");
    require(stack_input.steps.size() + 3U <= baseline.steps.size(),
            "delayed stack-input entry should remove at least the hot recall "
            "and two delayed x stores");
    require(has_optimization(stack_input, "rule-stack-input-entry-primary"),
            "delayed stack-input entry should compile hot as a primary stack-input entry");
    require(has_optimization(stack_input, "stack-carried-assignment-delayed"),
            "delayed stack-input callsites should reuse the delayed stack-carried assignment");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_input, "proc call hot stack-input entry", 0x53) == 2,
            "both delayed hot calls should use the stack-input entry");
    require(count_steps_with_comment(stack_input, "set x") == stores - 2,
            "stack-input calls should eliminate both delayed stores");
    control_flow::check_display(stack_input, {}, reuse_x ? 16 : 13,
                                "stack-input entry must add the original second operand");
    require(count_steps_with_comment(stack_input, "recall x") + 1 ==
                count_steps_with_comment(baseline, "recall x"),
            "hot should no longer recall x inside its helper body");
  }

  {
    const std::string source = R"mkpro(
program RuleStackInputEntryProbe {
  state {
    x: packed = 0
    score: packed = 0
    scratch: packed = 0
  }

  fn cold() {
    scratch = scratch + 1
  }

  fn hot() {
    score = x + 1
    cold()
    cold()
    cold()
  }

  loop {
    x = 3
    hot()
    x = 4
    hot()
    halt(score)
  }
}
)mkpro";
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline = compile_source(source, baseline_options);
    require_clean_compile(baseline, "rule stack-input baseline");
    require(count_steps_with_comment(baseline, "recall x") == 1,
            "baseline helper should recall x inside hot");
    require(count_steps_with_comment(baseline, "set x") == 2,
            "baseline should materialize x before regular helper calls");

    CompileOptions stack_input_options = baseline_options;
    stack_input_options.stack_argument_function_entries = true;
    const CompileResult stack_input = compile_source(source, stack_input_options);
    require_clean_compile(stack_input, "rule stack-input entry variant");
    require(stack_input.steps.size() + 3U == baseline.steps.size(),
            "rule stack-input entry should remove the helper recall and now-dead x stores");
    require(has_optimization(stack_input, "rule-stack-input-entry-primary"),
            "rule stack-input entry variant should compile hot as a primary stack-input entry");
    require(count_steps_with_comment_prefix_and_opcode(
                stack_input, "proc call hot stack-input entry", 0x53) == 2,
            "both natural current-X hot calls should use the stack-input entry");
    require(count_steps_with_comment(stack_input, "recall x") == 0 &&
                count_steps_with_comment(stack_input, "set x") == 0,
            "stack-input entry should consume x directly from X without helper recalls or "
            "dead stores");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.shared_bit_mask_helper_calls = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(R"mkpro(
program StackBitMaskHelperArg {
  state {
    index: counter 0..7 = 3
    guard: flag = 0
    tmp: counter 0..7 = 0
    out: packed = 0
  }

  fn hot() {
    tmp = index
    if guard {
    }
    out = bit_mask(tmp)
  }

  loop {
    hot()
    hot()
    halt(out)
  }
}
)mkpro",
                                                options);
    require_clean_compile(result, "stack-resident bit_mask helper argument");
    require(has_optimization(result, "stack-carried-assignment-delayed"),
            "bit_mask(tmp) should be recognized as a delayed current-X consumer");
    require(has_optimization(result, "bit-mask-helper-stack-argument-call"),
            "bit_mask(tmp) should call the shared helper with tmp restored directly to X");
    require(has_optimization(result, "bit-mask-helper-call"),
            "stack-resident bit_mask should still use the shared bit-mask helper");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-resident bit_mask helper argument should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-resident bit_mask helper argument should not recall tmp");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(R"mkpro(
program StackPackedScoreHelperIndexArg {
  state {
    line: packed = 44444.4
    index: counter 0..7 = 3
    guard: flag = 0
    tmp: counter 0..7 = 0
    out: packed = 0
  }

  fn hot() {
    tmp = index
    if guard {
    }
    out += packed_score(line, tmp, 0.41200076)
    out += packed_score(line, index, 0.41200076)
    out += packed_score(line, index + 1, 0.41200076)
  }

  loop {
    hot()
    halt(out)
  }
}
)mkpro",
                                                options);
    require_clean_compile(result, "stack-resident packed_score helper index argument");
    require(has_optimization(result, "stack-carried-assignment-delayed"),
            "packed_score(line, tmp, 0.41200076) should be recognized as a delayed current-X consumer");
    require(has_optimization(result, "packed-score-helper-stack-argument-call"),
            "packed_score(line, tmp, 0.41200076) should call the shared helper with tmp restored directly");
    require(has_optimization(result, "packed-score-current-x-update"),
            "packed_score(line, tmp, 0.41200076) update should add the accumulator after current-X scoring");
    require(has_optimization(result, "packed-score-stack-helper"),
            "stack-resident packed_score should still use the shared packed_score helper body");
    require(count_steps_with_comment_prefix_and_opcode(result, "packed_score helper", 0x53) == 3,
            "stack-resident packed_score should emit one helper call per hot() call");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-resident packed_score helper argument should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-resident packed_score helper argument should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackPackedScoreInlineCurrentXIndexArg {
  state {
    line: packed = 44444.4
    index: counter 0..7 = 3
    guard: flag = 0
    tmp: counter 0..7 = 0
    out: packed = 0
  }

  fn hot() {
    tmp = index
    if guard {
    }
    out += packed_score(line, tmp, 0.41200076)
  }

  loop {
    hot()
    halt(out)
  }
}
)mkpro");
    require_clean_compile(result, "stack-resident inline packed_score current-X index argument");
    require(has_optimization(result, "stack-carried-assignment-delayed"),
            "inline packed_score(line, tmp, 0.41200076) should be recognized as a delayed current-X "
            "consumer without requiring the shared helper");
    require(has_optimization(result, "packed-score-inline-stack-argument-lowering"),
            "inline packed_score(line, tmp, 0.41200076) should consume tmp directly from X");
    require(has_optimization(result, "packed-score-current-x-update"),
            "inline packed_score(line, tmp, 0.41200076) update should add the accumulator after current-X "
            "scoring");
    require(!has_optimization(result, "packed-score-stack-helper"),
            "single inline current-X packed_score should not force the shared helper body");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "inline current-X packed_score index argument should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "inline current-X packed_score index argument should not recall tmp");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.stack_resident_temps = true;
    options.packed_score_accumulator_helpers = true;
    options.disable_candidate_search = true;
    const CompileResult result = compile_source(R"mkpro(
program StackPackedScoreCurrentXSumAccumulator {
  state {
    line: packed = 44444.4
    index: counter 0..7 = 3
    other: counter 0..7 = 4
    guard: flag = 0
    tmp: counter 0..7 = 0
    warm: packed = 0
    out: packed = 0
  }

  fn hot() {
    tmp = index
    if guard {
    }
    warm += packed_score(line, tmp, 0.41200076)
    tmp = index
    if guard {
    }
    out = packed_score(line, tmp, 0.41200076) + packed_score(line, index, 0.41200076) + packed_score(line, other, 0.41200076)
  }

  loop {
    hot()
    halt(out + warm)
  }
}
)mkpro",
                                                options);
    require_clean_compile(result, "stack-resident packed_score sum current-X accumulator");
    require(has_optimization(result, "stack-carried-assignment-delayed"),
            "packed_score sum should delay tmp materialization until the sum consumer");
    require(has_optimization(result, "packed-score-current-x-sum-accumulator"),
            "packed_score sum should start the accumulator pipeline from current-X tmp");
    require(has_optimization(result, "packed-score-helper-stack-argument-call"),
            "packed_score sum should enter the existing helper with tmp in X");
    require(has_optimization(result, "packed-score-accumulator-helper"),
            "remaining packed_score terms should still use the accumulator helper");
    require(count_steps_with_comment_prefix_and_opcode(result, "packed_score helper", 0x53) == 2,
            "packed_score sum should reuse the existing non-accumulator helper for the "
            "current-X stack term instead of duplicating the helper body inline");
    require(count_steps_with_comment(result, "pow10()") == 0,
            "current-X packed_score sum should not inline a duplicate packed_score body when "
            "the non-accumulator helper is already available");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "current-X packed_score sum should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "current-X packed_score sum should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackPackedScoreInlineCurrentXLineArg {
  state {
    line: packed = 44444.4
    index: counter 0..7 = 3
    guard: flag = 0
    tmp_line: packed = 0
    out: packed = 0
  }

  fn hot() {
    tmp_line = line
    if guard {
    }
    out += packed_score(tmp_line, index, 0.41200076)
  }

  loop {
    hot()
    halt(out)
  }
}
)mkpro");
    require_clean_compile(result, "stack-resident inline packed_score current-X line argument");
    require(has_optimization(result, "stack-carried-assignment-delayed"),
            "inline packed_score(tmp_line, index, 0.41200076) should keep the line value in X until the "
            "score update");
    require(has_optimization(result, "packed-score-inline-stack-argument-lowering"),
            "inline packed_score(tmp_line, index, 0.41200076) should consume the line argument directly "
            "from X");
    require(has_optimization(result, "packed-score-current-x-update"),
            "inline packed_score(tmp_line, index, 0.41200076) update should add the accumulator after "
            "current-X scoring");
    require(!has_optimization(result, "packed-score-stack-helper"),
            "single inline current-X packed_score line argument should not force the shared "
            "helper body");
    require(count_steps_with_comment(result, "set tmp_line") == 0,
            "inline current-X packed_score line argument should not store tmp_line");
    require(count_steps_with_comment(result, "recall tmp_line") == 0,
            "inline current-X packed_score line argument should not recall tmp_line");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedPowAlias {
  state {
    index: counter 0..7 = 3
    guard: flag = 0
    tmp: counter 0..7 = 0
    out: packed = 0
  }

  loop {
    tmp = index
    if guard {
    }
    out = pow(10, tmp)
    halt(out)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried pow(10, tmp) alias");
    require(has_optimization(result, "stack-carried-assignment-delayed"),
            "pow(10, tmp) should be recognized as a delayed current-X consumer");
    require(has_optimization(result, "pow10-opcode-lowering"),
            "pow(10, tmp) should still lower through the native pow10 opcode");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried pow(10, tmp) should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried pow(10, tmp) should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackResidentRepeatedSum {
  state {
    x: packed = 2
    y: packed = 3
    tmp: packed = 0
    out: packed = 0
    guard: flag = 0
  }

  loop {
    tmp = x + y
    if guard {
    }
    out = sum(tmp, tmp, tmp, tmp)
    halt(out)
  }
}
)mkpro");
    require_clean_compile(result, "stack-resident repeated sum");
    require(has_optimization(result, "stack-resident-repeated-sum"),
            "repeated sum should use stack-resident duplication instead of recalling tmp");
    require(count_steps_with_comment(result, "duplicate repeated stack input") == 3,
            "sum(tmp, tmp, tmp, tmp) should duplicate the stack-resident temp three times");
    require(count_steps_with_comment(result, "stack-resident repeated sum") == 3,
            "sum(tmp, tmp, tmp, tmp) should use three stack-resident additions");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-resident repeated sum should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-resident repeated sum should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedImmediateConsumer {
  state {
    x: packed = 2
    y: packed = 3
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(tmp)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried immediate consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "immediate consumer should keep tmp in X instead of storing it");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried immediate consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried immediate consumer should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedDelayedThroughSafeControlFlow {
  state {
    x: packed = 2
    y: packed = 3
    z: packed
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    if z == 0 {
    }
    halt(tmp + z)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "delayed stack-carried assignment");
    require(has_optimization(result, "stack-carried-assignment-delayed"),
            "safe intervening control flow should delay the assignment until its consumer");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "delayed assignment consumer should reuse tmp from current X");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "delayed stack-carried assignment should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "delayed stack-carried assignment should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedDelayedRejectsOperandWrite {
  state {
    x: packed = 2
    y: packed = 3
    z: packed = 4
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    x += 1
    halt(tmp + z)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "delayed stack-carried assignment operand write reject");
    require(!has_optimization(result, "stack-carried-assignment-delayed"),
            "delayed assignment must reject intervening writes to producer operands");
    require(count_steps_with_comment(result, "set tmp") == 1,
            "unsafe delayed assignment should keep the original tmp store");
    require(count_steps_with_comment(result, "recall tmp") == 1,
            "unsafe delayed assignment should recall the stored tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedExpressionConsumer {
  state {
    x: packed = 2
    y: packed = 3
    z: packed = 4
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(tmp + z)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried expression consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "expression consumer should keep tmp in X instead of storing it");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "expression consumer should reuse tmp already in X for the following expression");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried expression consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried expression consumer should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedRegisterPressure {
  state {
    v0: packed = 1
    v1: packed = 2
    v2: packed = 3
    v3: packed = 4
    v4: packed = 5
    v5: packed = 6
    v6: packed = 7
    v7: packed = 8
    v8: packed = 9
    v9: packed = 10
    v10: packed = 11
    v11: packed = 12
    v12: packed = 13
    v13: packed = 14
    v14: packed = 15
  }

  loop {
    tmp = v0 + v1
    halt(sum(tmp, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14))
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried register pressure");
    require(has_optimization(result, "stack-carried-assignment"),
            "register-pressure temp should use stack-carried assignment");
    require(has_optimization(result, "stack-only-state-field"),
            "register-pressure temp should be proven stack-only before allocation");
    require(!result.registers.contains("tmp"),
            "register-pressure stack-only temp should not allocate a physical register");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "register-pressure stack-only temp should not be stored");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "register-pressure stack-only temp should not be recalled");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedReadRegisterPressure {
  state {
    v0: packed = 1
    v1: packed = 2
    v2: packed = 3
    v3: packed = 4
    v4: packed = 5
    v5: packed = 6
    v6: packed = 7
    v7: packed = 8
    v8: packed = 9
    v9: packed = 10
    v10: packed = 11
    v11: packed = 12
    v12: packed = 13
    v13: packed = 14
    v14: packed = 15
  }

  loop {
    key = read()
    halt(sum(key, v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14))
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried read register pressure");
    require(has_optimization(result, "stack-carried-read"),
            "register-pressure read target should use stack-carried read");
    require(has_optimization(result, "stack-only-state-field"),
            "register-pressure read target should be proven stack-only before allocation");
    require(!result.registers.contains("key"),
            "register-pressure read target should not allocate a physical register");
    require(count_steps_with_comment(result, "read key") == 1,
            "register-pressure read target should not emit a following store");
    require(count_steps_with_comment(result, "recall key") == 0,
            "register-pressure read target should not be recalled");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedShowReadRegisterPressure {
  state {
    v0: packed
    v1: packed
    v2: packed
    v3: packed
    v4: packed
    v5: packed
    v6: packed
    v7: packed
    v8: packed
    v9: packed
    v10: packed
    v11: packed
    v12: packed
    v13: packed
    v14: packed
  }

  loop {
    pause(v0)
    key = read()
    if key != 1 {
      halt(v1)
    }
    pause(v2)
    key = read()
    if key != 3 {
      halt(v3)
    }
    halt(sum(v2, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14))
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried show/read register pressure");
    require(has_optimization(result, "show-read-fusion"),
            "register-pressure show/read target should still fuse show and read");
    require(has_optimization(result, "stack-carried-read"),
            "register-pressure show/read target should be carried from the fused stop");
    require(has_optimization(result, "stack-only-state-field"),
            "register-pressure show/read target should be proven stack-only before allocation");
    require(!result.registers.contains("key"),
            "register-pressure show/read target should not allocate a physical register");
    require(count_steps_with_comment(result, "read key") == 0,
            "register-pressure show/read target should not be stored");
    require(count_steps_with_comment(result, "recall key") == 0,
            "register-pressure show/read target should not be recalled");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program ShowReadWithoutRegisterPressureKeepsStore {
  state {
    screen: packed = 1
  }

  loop {
    pause(screen)
    key = read()
    if key != 1 {
      halt(screen)
    }
    pause(screen)
    key = read()
    if key != 2 {
      halt(screen)
    }
    halt(0)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "show/read without register pressure");
    require(has_optimization(result, "show-read-fusion"),
            "non-pressure show/read target should still fuse show and read");
    require(!has_optimization(result, "stack-carried-read"),
            "non-pressure show/read target should not use the separator-costly stack-only path");
    require(!has_optimization(result, "stack-only-state-field"),
            "non-pressure show/read target should keep ordinary storage");
    require(result.registers.contains("key"),
            "non-pressure show/read target should keep a physical register");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedInlineExpressionOperandConsumer {
  state {
    x: packed = 2
    y: packed = 3
    z: packed = 4
    w: packed = 5
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(tmp + (z + w))
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried inline expression operand consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "inline expression operand consumer should keep tmp in X");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "inline expression operand consumer should reuse tmp while lowering the other "
            "operand inline");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "inline expression operand consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "inline expression operand consumer should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedRightInlineExpressionOperandConsumer {
  state {
    x: packed = 8
    y: packed = 3
    z: packed = 20
    w: packed = 7
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt((z + w) - tmp)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried right inline expression operand consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "right inline expression operand consumer should keep tmp in X");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "right inline expression operand consumer should reuse tmp for a noncommutative "
            "expression");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "right inline expression operand consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "right inline expression operand consumer should not recall tmp");
    require(count_steps_with_comment(result, "current-X operand order") == 1,
            "right inline expression operand consumer should swap after lowering the other "
            "operand");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedUnaryConsumer {
  state {
    x: packed = 2
    y: packed = 3
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(-tmp)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried unary consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "unary consumer should keep tmp in X instead of storing it");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried unary consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried unary consumer should not recall tmp");
    require(count_steps_with_comment(result, "unary minus") == 1,
            "stack-carried unary consumer should apply unary minus to the current X value");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedUnaryBuiltinConsumer {
  state {
    x: packed = -8
    y: packed = 3
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(abs(tmp))
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried unary builtin consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "unary builtin consumer should keep tmp in X instead of storing it");
    require(has_optimization(result, "current-x-unary-derivation"),
            "unary builtin consumer should derive abs() from current X");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried unary builtin consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried unary builtin consumer should not recall tmp");
    require(count_steps_with_comment(result, "current-X abs") == 1,
            "stack-carried unary builtin consumer should apply abs() to current X");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackOnlyXParamReturnDirectHaltConsumer {
  state {
    x: packed = 2
    y: packed = 3
    line: packed = 0
  }

  fn normalize(raw_line) {
    line = frac((raw_line + 3) / 4) * 4 + 1
  }

  loop {
    normalize(x + y)
    halt(line + 1)
    normalize(x - y)
    halt(line + 2)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-only X-param return direct halt consumer");
    require(has_optimization(result, "stack-carried-return"),
            "direct halt consumer should keep returned line in X");
    require(has_optimization(result, "stack-only-state-field"),
            "direct halt consumer should prove returned line stack-only");
    require(!result.registers.contains("line"),
            "direct halt consumer should not allocate a register for line");
    require(count_steps_with_comment(result, "set line") == 0,
            "direct halt consumer should not store line");
    require(count_steps_with_comment(result, "recall line") == 0,
            "direct halt consumer should not recall line");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackOnlyNoArgPackedDigitConsumer {
  state {
    lines: packed[4..7] = [44444.4, 44444.4, 44444.4, 44444.4]
    x: counter 0..7 = 2
    y: counter 0..7 = 3
    line: packed = 0
    slot: counter 0..8 = 8
    best_score: packed = 1
  }

  fn mark_one() {
    slot--
    lines[slot] = packed_add(lines[slot], line, best_score)
  }

  loop {
    line = x
    mark_one()
    line = y
    mark_one()
    halt(0)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-only no-arg packed digit consumer");
    require(has_optimization(result, "stack-only-state-field"),
            "no-arg packed digit consumer should prove line stack-only before allocation");
    require(!result.registers.contains("line"),
            "no-arg packed digit consumer should not allocate a register for line");
    require(count_steps_with_comment(result, "set line") == 0,
            "no-arg packed digit consumer should not store line");
    require(count_steps_with_comment(result, "recall line") == 0,
            "no-arg packed digit consumer should not recall line");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedUnaryDerivationBinaryConsumer {
  state {
    x: packed = -8
    y: packed = 3
    z: packed = 4
    tmp: packed = 0
  }

  loop {
    tmp = x * y
    halt(abs(tmp) + z)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried unary derivation binary consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "unary derivation binary consumer should keep tmp in X instead of storing it");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "unary derivation binary consumer should report current-X scheduling");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried unary derivation binary consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried unary derivation binary consumer should not recall tmp");
    require(count_steps_with_comment(result, "current-X abs") == 1,
            "stack-carried unary derivation binary consumer should derive abs() from current X");
    require(count_steps_with_comment(result, "expr +") == 1,
            "stack-carried unary derivation binary consumer should emit one addition");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedLeftNonCommutativeConsumer {
  state {
    x: packed = 8
    y: packed = 3
    z: packed = 2
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(tmp - z)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried left noncommutative consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "left noncommutative consumer should keep tmp in X instead of storing it");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "left noncommutative consumer should report current-X scheduling");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried left noncommutative consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried left noncommutative consumer should not recall tmp");
    require(count_steps_with_comment(result, "expr -") == 1,
            "stack-carried left noncommutative consumer should emit one subtraction");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedRightNonCommutativeConsumer {
  state {
    x: packed = 8
    y: packed = 3
    z: packed = 20
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(z - tmp)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried right noncommutative consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "right noncommutative consumer should keep tmp in X instead of storing it");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "right noncommutative consumer should report current-X scheduling");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried right noncommutative consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried right noncommutative consumer should not recall tmp");
    require(count_steps_with_comment(result, "current-X operand order") == 1,
            "right noncommutative consumer should swap stack order without recalling tmp");
    require(count_steps_with_comment(result, "expr -") == 1,
            "stack-carried right noncommutative consumer should emit one subtraction");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedRightUnaryDerivationNonCommutativeConsumer {
  state {
    x: packed = 8.75
    y: packed = 3
    z: packed = 20
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(z - frac(tmp))
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried right unary derivation noncommutative consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "right unary derivation noncommutative consumer should keep tmp in X");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "right unary derivation noncommutative consumer should report current-X scheduling");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "right unary derivation noncommutative consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "right unary derivation noncommutative consumer should not recall tmp");
    require(count_steps_with_comment(result, "current-X frac") == 1,
            "right unary derivation noncommutative consumer should derive frac() from current X");
    require(count_steps_with_comment(result, "current-X operand order") == 1,
            "right unary derivation noncommutative consumer should swap stack order");
    require(count_steps_with_comment(result, "expr -") == 1,
            "right unary derivation noncommutative consumer should emit one subtraction");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedAssignmentConsumer {
  state {
    x: packed = 2
    y: packed = 3
    scale: packed = 4
    tmp: packed = 0
    out: packed = 0
  }

  loop {
    tmp = x + y
    out = tmp * scale
    halt(out)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried assignment consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "assignment consumer should keep tmp in X for the following expression");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "assignment consumer should reuse tmp already in X for the assigned expression");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried assignment consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried assignment consumer should not recall tmp");
    require(count_steps_with_comment(result, "set out") == 0,
            "immediately consumed assignment output should also stay in X");
    require(count_steps_with_comment(result, "recall out") == 0,
            "immediately consumed assignment output should not be recalled");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedUnaryAssignmentConsumer {
  state {
    x: packed = 2
    y: packed = 3
    tmp: packed = 0
    out: packed = 0
  }

  loop {
    tmp = x + y
    out = -tmp
    halt(out)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried unary assignment consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "unary assignment consumer should keep tmp in X for the following expression");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried unary assignment consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried unary assignment consumer should not recall tmp");
    require(count_steps_with_comment(result, "unary minus") == 1,
            "stack-carried unary assignment consumer should apply unary minus to current X");
    require(count_steps_with_comment(result, "set out") == 0,
            "immediately consumed unary assignment output should also stay in X");
    require(count_steps_with_comment(result, "recall out") == 0,
            "immediately consumed unary assignment output should not be recalled");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedUnaryBuiltinAssignmentConsumer {
  state {
    x: packed = 8.75
    y: packed = 3
    tmp: packed = 0
    out: packed = 0
  }

  loop {
    tmp = x + y
    out = frac(tmp)
    halt(out)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried unary builtin assignment consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "unary builtin assignment consumer should keep tmp in X for the following expression");
    require(has_optimization(result, "current-x-unary-derivation"),
            "unary builtin assignment consumer should derive frac() from current X");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried unary builtin assignment consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried unary builtin assignment consumer should not recall tmp");
    require(count_steps_with_comment(result, "current-X frac") == 1,
            "stack-carried unary builtin assignment consumer should apply frac() to current X");
    require(count_steps_with_comment(result, "set out") == 0,
            "immediately consumed unary builtin assignment output should also stay in X");
    require(count_steps_with_comment(result, "recall out") == 0,
            "immediately consumed unary builtin assignment output should not be recalled");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedSumConsumer {
  state {
    x: packed = 2
    y: packed = 3
    left: packed = 10
    right: packed = 20
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(sum(left, tmp, right))
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried sum consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "sum consumer should keep tmp in X for the following sum(...) expression");
    require(has_optimization(result, "sum-primitive-lowering"),
            "sum consumer should lower through the explicit sum primitive");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "sum consumer should reuse tmp already in X inside the addition chain");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried sum consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried sum consumer should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedSumInlineExpressionConsumer {
  state {
    x: packed = 2
    y: packed = 3
    left: packed = 10
    right: packed = 20
    tail: packed = 5
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(sum(left + tail, tmp, right))
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried sum inline expression consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "sum inline expression consumer should keep tmp in X");
    require(has_optimization(result, "sum-primitive-lowering"),
            "sum inline expression consumer should lower through the explicit sum primitive");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "sum inline expression consumer should reuse tmp inside the addition chain");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried sum inline expression consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried sum inline expression consumer should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedRepeatedSumConsumer {
  state {
    x: packed = 2
    y: packed = 3
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(sum(tmp, tmp))
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried repeated sum consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "sum consumer should keep repeated current-X reads and duplicate explicitly");
    require(has_optimization(result, "sum-primitive-lowering"),
            "repeated sum consumer should lower through the explicit sum primitive");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "repeated sum consumer should report current-X stack scheduling");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "repeated sum consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "repeated sum consumer should not recall tmp");
    require(count_steps_with_comment(result, "duplicate repeated operand through stack") == 1,
            "repeated sum consumer should duplicate the current X value through the stack");
    require(count_steps_with_comment(result, "expr +") == 2,
            "repeated sum consumer should emit one source addition and one duplicated addition");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedRightDivisionAssignmentConsumer {
  state {
    x: packed = 8
    y: packed = 2
    z: packed = 100
    tmp: packed = 0
    out: packed = 0
  }

  loop {
    tmp = x + y
    out = z / tmp
    halt(out)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried right division assignment consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "right division assignment consumer should keep tmp in X for the following expression");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "right division assignment consumer should report current-X scheduling");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried right division assignment consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried right division assignment consumer should not recall tmp");
    require(count_steps_with_comment(result, "current-X operand order") == 1,
            "right division assignment consumer should swap stack order without recalling tmp");
    require(count_steps_with_comment(result, "expr /") == 1,
            "stack-carried right division assignment consumer should emit one division");
    require(count_steps_with_comment(result, "set out") == 0,
            "immediately consumed division assignment output should also stay in X");
    require(count_steps_with_comment(result, "recall out") == 0,
            "immediately consumed division assignment output should not be recalled");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedUpdateConsumer {
  state {
    x: packed = 2
    y: packed = 3
    score: packed = 10
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    score += tmp
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried update consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "update consumer should keep tmp in X for the following += update");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "update consumer should reuse tmp already in X while updating score");
    require(has_optimization(result, "stack-carried-update"),
            "update consumer should keep the updated score in X for halt(score)");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried update consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried update consumer should not recall tmp");
    require(count_steps_with_comment(result, "set score") == 0,
            "stack-carried update consumer should not store immediately consumed score");
    require(count_steps_with_comment(result, "recall score") == 1,
            "stack-carried update consumer should recall score only to compute the update");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedDirectUpdateConsumer {
  state {
    score: packed = 10
    delta: packed = 4
  }

  loop {
    score += delta
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried direct update consumer");
    require(has_optimization(result, "stack-carried-update"),
            "direct update consumer should keep updated score in X for halt(score)");
    require(count_steps_with_comment(result, "set score") == 0,
            "direct update consumer should not store immediately consumed score");
    require(count_steps_with_comment(result, "recall score") == 1,
            "direct update consumer should recall score only to compute the update");
    require(count_steps_with_comment(result, "recall delta") == 1,
            "direct update consumer should recall delta once");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedUpdateBranchConsumer {
  state {
    score: packed = 10
    delta: packed = 4
    target: packed = 14
  }

  loop {
    score += delta
    if score == target {
      halt(1)
    }
    halt(0)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried update branch consumer");
    require(has_optimization(result, "stack-carried-update"),
            "branch consumer should keep updated score in X for the following condition");
    require(has_optimization(result, "condition-current-x-reuse"),
            "branch consumer should compare the updated score from current X");
    require(count_steps_with_comment(result, "set score") == 0,
            "branch-consumed update should not store the updated score");
    require(count_steps_with_comment(result, "recall score") == 1,
            "branch-consumed update should recall score only to compute the update");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedDelayedUpdateConsumer {
  state {
    score: packed = 10
    delta: packed = 4
    gate: packed
  }

  loop {
    score += delta
    if gate == 0 {
    }
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "delayed stack-carried update consumer");
    require(has_optimization(result, "stack-carried-update-delayed"),
            "safe intervening control flow should delay the update until its consumer");
    require(count_steps_with_comment(result, "set score") == 0,
            "delayed stack-carried update should not store the updated score");
    require(count_steps_with_comment(result, "recall score") == 1,
            "delayed stack-carried update should recall score only to compute the update");
    require(count_steps_with_comment(result, "recall delta") == 1,
            "delayed stack-carried update should recall delta once");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedDelayedUpdateBranchConsumer {
  state {
    score: packed = 10
    delta: packed = 4
    gate: packed
    target: packed = 14
  }

  loop {
    score += delta
    if gate == 0 {
    }
    if score == target {
      halt(1)
    }
    halt(0)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "delayed stack-carried update branch consumer");
    require(has_optimization(result, "stack-carried-update-delayed"),
            "safe intervening control flow should delay the update until the branch consumer");
    require(has_optimization(result, "condition-current-x-reuse"),
            "delayed branch consumer should compare the updated score from current X");
    require(count_steps_with_comment(result, "set score") == 0,
            "delayed branch-consumed update should not store the updated score");
    require(count_steps_with_comment(result, "recall score") == 1,
            "delayed branch-consumed update should recall score only to compute the update");
    require(count_steps_with_comment(result, "recall delta") == 1,
            "delayed branch-consumed update should recall delta once");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedDelayedUpdateRejectsDeltaWrite {
  state {
    score: packed = 10
    delta: packed = 4
  }

  loop {
    score += delta
    delta += 1
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "delayed stack-carried update delta write reject");
    require(!has_optimization(result, "stack-carried-update-delayed"),
            "delayed update must reject intervening writes to delta operands");
    require(count_steps_with_comment(result, "set score") == 1,
            "unsafe delayed update should keep the original score store");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedUnitIncrementConsumer {
  state {
    score: packed = 10
  }

  loop {
    score += 1
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried unit increment consumer");
    require(has_optimization(result, "stack-carried-update"),
            "unit increment consumer should keep updated score in X for halt(score)");
    require(count_steps_with_comment(result, "set score") == 0,
            "unit increment consumer should not store immediately consumed score");
    require(count_steps_with_comment(result, "recall score") == 1,
            "unit increment consumer should recall score only to compute the update");
    require(count_steps_with_comment(result, "expr +") == 1,
            "unit increment consumer should still emit the arithmetic increment");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedIndirectUnitDecrementConsumer {
  state {
    score: counter 1..14 = 10
  }

  loop {
    score -= 1
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried indirect unit decrement consumer");
    require(has_optimization(result, "indirect-incdec-counter"),
            "unit decrement consumer should keep the compact indirect decrement");
    require(has_optimization(result, "stack-carried-update"),
            "unit decrement consumer should keep decremented score in X for halt(score)");
    require(count_steps_with_comment(result, "decrement score") == 1,
            "unit decrement consumer should emit one indirect decrement");
    require(count_steps_with_comment(result, "set score") == 0,
            "unit decrement consumer should not add a store after indirect decrement");
    require(count_steps_with_comment(result, "recall score") == 1,
            "an indirect decrement returns selected memory, so its value consumer must "
            "recall the updated counter");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedUnaryUpdateConsumer {
  state {
    x: packed = 2.75
    y: packed = 3
    score: packed = 10
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    score -= frac(tmp)
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried unary update consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "unary update consumer should keep tmp in X for the following -= update");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "unary update consumer should reuse tmp already in X while updating score");
    require(has_optimization(result, "stack-carried-update"),
            "unary update consumer should keep the updated score in X for halt(score)");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried unary update consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried unary update consumer should not recall tmp");
    require(count_steps_with_comment(result, "current-X frac") == 1,
            "stack-carried unary update consumer should derive frac() from current X");
    require(count_steps_with_comment(result, "current-X operand order") == 1,
            "unary -= update consumer should swap stack order without recalling tmp");
    require(count_steps_with_comment(result, "set score") == 0,
            "stack-carried unary update consumer should not store immediately consumed score");
    require(count_steps_with_comment(result, "recall score") == 1,
            "stack-carried unary update consumer should recall score only to compute the update");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedReadAssignmentConsumer {
  state {
    key: packed = 0
    base: packed = 9
    out: packed = 0
  }

  loop {
    key = read()
    out = base - key
    halt(out)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried read assignment consumer");
    require(has_optimization(result, "stack-carried-read"),
            "read consumer should keep key in X for the following expression");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "read consumer should reuse key already in X");
    require(count_steps_with_comment(result, "read key") == 1,
            "stack-carried read consumer should not store key");
    require(count_steps_with_comment(result, "recall key") == 0,
            "stack-carried read consumer should not recall key");
    require(count_steps_with_comment(result, "set out") == 0,
            "immediately consumed read-derived assignment should stay in X");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedReadFutureReadRejected {
  state {
    key: packed = 0
    base: packed = 9
    out: packed = 0
  }

  loop {
    key = read()
    out = base - key
    halt(key + out)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried read future-read rejection");
    require(!has_optimization(result, "stack-carried-read"),
            "future read before write should keep the read target stored");
    require(has_optimization(result, "intent-read-lowering"),
            "stored read path should still report intent-read-lowering");
    require(count_steps_with_comment(result, "read key") == 2,
            "future read before write should emit both the read stop and key store");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedIfZeroConsumer {
  state {
    x: packed = 2
    y: packed = -2
    score: packed = 0
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    if tmp == 0 {
      score += 1
    }
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried if-zero consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "if-zero consumer should keep tmp in X for the following branch");
    require(has_optimization(result, "zero-condition-test"),
            "if-zero consumer should branch directly on the current X value");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried if-zero consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried if-zero consumer should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedIfEqualityConsumer {
  state {
    x: packed = 2
    y: packed = 3
    target: packed = 5
    score: packed = 0
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    if target == tmp {
      score += 1
    }
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried if-equality consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "if-equality consumer should keep tmp in X for the following branch");
    require(has_optimization(result, "condition-current-x-reuse"),
            "if-equality consumer should compare against the current X value");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "stack-carried if-equality consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "stack-carried if-equality consumer should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedIfInlineExpressionConsumer {
  state {
    x: packed = 2
    y: packed = 3
    z: packed = 4
    w: packed = 1
    score: packed = 0
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    if tmp == z + w {
      score += 1
    }
    halt(score)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried if inline expression consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "if inline expression consumer should keep tmp in X for the following branch");
    require(has_optimization(result, "condition-current-x-reuse"),
            "if inline expression consumer should compare the inline operand against current X");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "if inline expression consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "if inline expression consumer should not recall tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedIfBodyReadBeforeWriteRejected {
  state {
    command: packed = 7
    step: packed = 0
  }

  loop {
    step = command - 5
    if step == 0 {
      halt(0)
    } else {
      step = int(1 / step)
      halt(step)
    }
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried if body read before write rejection");
    require(!has_optimization(result, "stack-carried-assignment"),
            "branch body read before write should keep the temporary stored");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedRepeatedConsumer {
  state {
    x: packed = 2
    y: packed = 3
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(tmp / tmp)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried repeated consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "repeated expression consumer should keep tmp in X and duplicate it explicitly");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "repeated expression consumer should report current-X stack scheduling");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "repeated expression consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "repeated expression consumer should not recall tmp");
    require(count_steps_with_comment(result, "duplicate repeated operand through stack") == 1,
            "repeated expression consumer should duplicate the current X value through the stack");
    require(count_steps_with_comment(result, "expr /") == 1,
            "repeated expression consumer should emit one division after duplication");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedRepeatedSquareConsumer {
  state {
    x: packed = 2
    y: packed = 3
    tmp: packed = 0
  }

  loop {
    tmp = x + y
    halt(tmp * tmp)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried repeated square consumer");
    require(has_optimization(result, "stack-carried-assignment"),
            "repeated square consumer should keep tmp in X");
    require(has_optimization(result, "square-expression-lowering"),
            "repeated square consumer should use F x^2 instead of a register spill");
    require(count_steps_with_comment(result, "set tmp") == 0,
            "repeated square consumer should not store tmp");
    require(count_steps_with_comment(result, "recall tmp") == 0,
            "repeated square consumer should not recall tmp");
    require(count_steps_with_comment(result, "square repeated operand") == 1,
            "repeated square consumer should square the current X value");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackCarriedLoopPrefixRead {
  state {
    x: packed = 2
    y: packed = 3
    tmp: packed = 0
  }

  loop {
    pause(tmp)
    tmp = x + y
    pause(tmp)
  }
}
)mkpro",
                                                       false);
    require_clean_compile(result, "stack-carried loop prefix read");
    require(!has_optimization(result, "stack-carried-assignment"),
            "loop-carried read before the next write should keep the tmp store");
    require(count_steps_with_comment(result, "set tmp") == 1,
            "loop-carried read before write should store tmp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackTempProcOverwrite {
  state {
    cells: packed[1..2] = [1, 2]
    index: counter 1..2 = 1
    tmp: packed = 0
    out: packed = 0
  }

  loop {
    tmp = 3
    cells[index] = cells[index] + tmp
    reset_tmp()
    halt(cells[index] + out)
  }

  fn reset_tmp() {
    tmp = 0
    out = tmp
  }
}
)mkpro",
                                                       true);
    require_clean_compile(result, "indexed stack temp overwritten before read");
    require(has_optimization(result, "stack-resident-indexed-temp"),
            "indexed stack temp should report stack-resident-indexed-temp");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackTempProcReadBeforeWrite {
  state {
    cells: packed[1..2] = [1, 2]
    index: counter 1..2 = 1
    tmp: packed = 0
    out: packed = 0
  }

  loop {
    tmp = 3
    cells[index] = cells[index] + tmp
    use_tmp()
    halt(cells[index] + out)
  }

  fn use_tmp() {
    out = tmp
    tmp = 0
  }
}
)mkpro",
                                                       true);
    require_clean_compile(result, "indexed stack temp read before write");
    require(!has_optimization(result, "stack-resident-indexed-temp"),
            "indexed stack temp should not fire when a later proc reads before writing");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program CrossFlowIf {
  state {
    x: packed = 1
    y: packed = 2
    z: packed = 0
    gate: packed
  }
  loop {
    a = x
    b = y
    if gate == 1 {
      loop {
      }
    }
    z += a + b
    halt(z)
  }
}
)mkpro",
                                                       true);
    require_clean_compile(result, "stack-resident control-flow fusion");
    require(has_optimization(result, "stack-resident-control-flow"),
            "stack-resident control-flow fusion should report stack-resident-control-flow");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackResidentRepeatedSumControlFlow {
  state {
    x: packed = 2
    gate: packed
    z: packed = 0
  }
  loop {
    a = x
    if gate == 1 {
      loop {
      }
    }
    z += sum(a, a)
    halt(z)
  }
}
)mkpro",
                                                       true);
    require_clean_compile(result, "stack-resident repeated sum control-flow");
    require(has_optimization(result, "stack-resident-control-flow"),
            "single temp across control flow should stay stack-resident");
    require(has_optimization(result, "sum-primitive-lowering"),
            "stack-resident repeated sum should lower through sum(...)");
    require(count_steps_with_comment(result, "duplicate repeated operand through stack") == 1,
            "stack-resident repeated sum should duplicate the restored temp through the stack");
    require(count_steps_with_comment(result, "recall a") == 0,
            "stack-resident repeated sum should not recall the temp from memory");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program StackResidentUnaryCallControlFlow {
  state {
    x: packed = 8.75
    y: packed = 3
    gate: packed
    z: packed = 0
  }
  loop {
    a = x
    b = y
    if gate == 1 {
      loop {
      }
    }
    z += frac(a) + b
    halt(z)
  }
}
)mkpro",
                                                       true);
    require_clean_compile(result, "stack-resident unary call control-flow");
    require(has_optimization(result, "stack-resident-control-flow"),
            "unary call over stack temps should stay stack-resident across control flow");
    require(count_steps_with_comment(result, "stack-resident frac") +
                    count_steps_with_comment(result, "current-X value frac") +
                    count_steps_with_comment(result, "frac()") ==
                1,
            "stack-resident unary call should apply frac() to the restored stack temp");
    require(count_steps_with_comment(result, "recall a") == 0,
            "stack-resident unary call should not recall the temp from memory");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.disable_candidate_search = true;
    options.stack_resident_temps = true;
    options.stack_argument_function_entries = true;
    options.branch_y_payload_forwarding = true;
    const CompileResult result = compile_source(R"mkpro(
program DirectStackAbiCallerY {
  state {
    seed: packed = 4
    left: packed = 0
    right: packed = 0
  }

  fn adjust(value) {
    return value + 3
  }

  loop {
    guard = seed
    payload = adjust(5)
    if guard == 0 {
      left += payload
    } else {
      right += payload
    }
    halt(left + right)
  }
}
)mkpro", options);
    require_clean_compile(result, "direct stack ABI caller-Y forwarding");
    require(has_optimization(result, "function-stack-abi-caller-y") ||
                has_optimization(result, "function-current-x-value-inline"),
            "direct stack-expression ABI should expose its proved caller-Y fact or be replaced "
            "by the stronger current-X-only lowering");
    require(!has_optimization(result, "interprocedural-y-value-forwarding"),
            "caller-Y alone must not imply recall-equivalent X1/Z/T effects");
    require(count_steps_with_comment(result, "recall guard") == 1,
            "direct stack ABI must retain recall until the full stack signature is proved");
  }

  {
    CompileOptions options;
    options.budget = 999999;
    options.disable_candidate_search = true;
    options.stack_resident_temps = true;
    options.stack_argument_function_entries = true;
    options.branch_y_payload_forwarding = true;
    const CompileResult result = compile_source(R"mkpro(
program DirectStackAbiCallerYNegative {
  state {
    seed: packed = 4
    left: packed = 0
    right: packed = 0
  }

  fn reverse_subtract(value) {
    return 3 - value
  }

  loop {
    guard = seed
    payload = reverse_subtract(5)
    if guard == 0 {
      left += payload
    } else {
      right += payload
    }
    halt(left + right)
  }
}
)mkpro", options);
    require_clean_compile(result, "direct stack ABI caller-Y negative");
    require(!has_optimization(result, "function-stack-abi-caller-y"),
            "operand reversal must not claim caller-Y preservation");
    require(!has_optimization(result, "interprocedural-y-value-forwarding"),
            "an operand-reversing ABI must not claim caller-Y preservation");
    require(count_steps_with_comment(result, "recall guard") == 1,
            "an unproved caller Y must retain the ordinary guard recall");
  }

  {
    const CompileResult result = compile_stack_variant(R"mkpro(
program IndexedSubtractIndirectYReuse {
  state {
    floor: counter 1..2 = 1
    pos: packed
    rows: group(1..2) {
      row: packed = 8.5555555
    }
    out: packed = 0
  }

  loop {
    rows[floor].row -= frac(bit_and(rows[floor].row, 5 * (pos + 1))) / pos * pos
    out = frac(bit_and(rows[floor].row, 5 * (pos + 1))) / pos
    halt(out)
  }
}
)mkpro");
    require_clean_compile(result, "indexed subtract indirect-Y reuse");
    require(has_optimization(result, "indexed-subtract-indirect-y-reuse"),
            "indexed subtract should reuse the helper-preserved indexed row from Y");
    require(has_optimization(result, "expression-helper"),
            "digit extraction should be shared so the Y-preservation proof matches the emitted helper");
    require(count_steps_with_comment_prefix_and_opcode(result, "indexed recall rows.row", 0xdd) == 1,
            "only the shared digit helper body should recall the indexed row through Rd");
  }
}

} // namespace mkpro::tests
