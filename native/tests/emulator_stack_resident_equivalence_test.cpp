#include "mkpro/compiler.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace mkpro::tests {

namespace {

std::string trim_ascii(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0)
    value.erase(value.begin());
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0)
    value.pop_back();
  return value;
}

std::string mk61_hex_literal(const std::string& text) {
  std::string out;
  for (char ch : text) {
    switch (static_cast<char>(std::toupper(static_cast<unsigned char>(ch)))) {
      case 'A':
        out.push_back('-');
        break;
      case 'B':
        out.push_back('L');
        break;
      case 'C':
        out += "С";
        break;
      case 'D':
        out += "Г";
        break;
      case 'E':
        out += "Е";
        break;
      case 'F':
        out.push_back('_');
        break;
      default:
        out.push_back(ch);
        break;
    }
  }
  return out;
}

std::vector<int> step_opcodes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> codes;
  codes.reserve(steps.size());
  for (const ResolvedStep& step : steps)
    codes.push_back(step.opcode);
  return codes;
}

bool has_optimization(const CompileResult& result, const std::string& name) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                     [&](const OptimizationReport& entry) { return entry.name == name; });
}

bool has_error_diagnostic(const CompileResult& result) {
  return std::any_of(result.diagnostics.begin(), result.diagnostics.end(),
                     [](const Diagnostic& diagnostic) {
                       return diagnostic.severity == DiagnosticSeverity::Error;
                     });
}

std::string read_file(const std::filesystem::path& path) {
  std::ifstream input(path);
  if (!input) {
    throw std::runtime_error("cannot read fixture: " + path.string());
  }
  std::ostringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

struct Observation {
  std::string display;
  bool stopped = false;
  std::map<std::string, std::string> registers;
  std::map<std::string, std::string> stack;
};

Observation observe(const std::vector<int>& codes, const std::vector<std::string>& keys,
                   const std::vector<PreloadReport>& preloads,
                   const std::set<std::string>& registers_to_compare,
                   bool compare_stack = false) {
  emulator::MK61 calc;
  for (const PreloadReport& preload : preloads)
    calc.set_register(preload.register_name, mk61_hex_literal(preload.value));
  const emulator::ProgramLoadResult loaded = calc.load_program(codes);
  require(loaded.diagnostics.empty(), "stack-resident equivalence run should load without diagnostics");
  calc.press_sequence(keys);
  const emulator::RunResult run = calc.run_until_stable(800, 5);

  std::map<std::string, std::string> register_values;
  for (const std::string& register_name : registers_to_compare)
    register_values[register_name] = trim_ascii(calc.read_register(register_name));

  std::map<std::string, std::string> stack_values;
  if (compare_stack) {
    for (const std::string& stack_name : {"X1", "X", "Y", "Z", "T"})
      stack_values[stack_name] = trim_ascii(calc.read_register(stack_name));
  }

  return Observation{
      .display = trim_ascii(calc.display_text()),
      .stopped = run.stopped,
      .registers = std::move(register_values),
      .stack = std::move(stack_values),
  };
}

void require_same_observation(const Observation& actual, const Observation& expected,
                             const std::string& context) {
  require(actual.stopped == expected.stopped, context + " stopped state should match");
  require(actual.display == expected.display,
          context + " expected display " + expected.display + ", got " + actual.display);
  require(actual.registers == expected.registers, context + " registers should match");
  std::string stack_difference;
  if (actual.stack != expected.stack) {
    for (const std::string& name : {"X1", "X", "Y", "Z", "T"}) {
      const auto actual_value = actual.stack.find(name);
      const auto expected_value = expected.stack.find(name);
      if (actual_value == actual.stack.end() || expected_value == expected.stack.end() ||
          actual_value->second == expected_value->second) {
        continue;
      }
      stack_difference += " " + name + "=" + actual_value->second +
                          " (expected " + expected_value->second + ")";
    }
  }
  require(actual.stack == expected.stack,
          context + " X1/X/Y/Z/T stack should match:" + stack_difference);
}

CompileResult compile_variant(const std::string& source, bool stack_resident, bool canonicalize_arg_temps) {
  CompileOptions options;
  options.budget = 999999;
  options.stack_resident_temps = stack_resident;
  options.canonicalize_repeated_unary_update_args = canonicalize_arg_temps;
  options.disable_candidate_search = true;
  return compile_source(source, options);
}

} // namespace

void emulator_stack_resident_equivalence_matches_typescript_contract() {
  const std::string dual_stack_source = R"mkpro(
program DualStackEq {
  state {
    x: packed = 3
    y: packed = 4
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
    const CompileResult baseline = compile_variant(dual_stack_source, false, false);
    const CompileResult optimized = compile_variant(dual_stack_source, true, false);

    require(baseline.implemented, "baseline dual-stack variant should compile");
    require(optimized.implemented, "stack-resident dual-stack variant should compile");
    
    require(has_optimization(optimized, "stack-resident-temps") ||
                has_optimization(optimized, "stack-current-x-scheduling"),
            "stack-resident variant should report a stack scheduling optimization");
    require(optimized.steps.size() <= baseline.steps.size(),
            "stack-resident dual-stack variant should not grow");

    const std::vector<int> baseline_codes = step_opcodes(baseline.steps);
    const std::vector<int> optimized_codes = step_opcodes(optimized.steps);
    const std::string baseline_z = baseline.registers.at("z");
    const std::string optimized_z = optimized.registers.at("z");
    require(baseline_z == optimized_z, "dual-stack stack-resident registers should match");

    const Observation baseline_observation = observe(baseline_codes, {"В/О", "С/П"}, baseline.preloads,
                                                    {baseline_z});
    const Observation optimized_observation = observe(optimized_codes, {"В/О", "С/П"},
                                                     optimized.preloads, {optimized_z});
    require_same_observation(optimized_observation, baseline_observation,
                            "dual-stack stack-resident");
  }

  const std::string register_helper_source = R"mkpro(
program RegisterHelperStackEq {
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
    // The next iteration reads out: its register is observable across this stop.
    pause(out)
  }

  fn part_a() {
    sx = x
    sy = y
    line = cell_mask(sx, sy)
    out += line
    sx = y
    sy = x
    line = cell_mask(sx, sy)
    out += line
  }

  fn part_b() {
    sx = x
    sy = y
    line = cell_mask(sx, sy)
    out += line
    sx = y
    sy = x
    line = cell_mask(sx, sy)
    out += line
  }

  fn part_c() {
    sx = x
    sy = y
    line = cell_mask(sx, sy)
    out += line
    sx = y
    sy = x
    line = cell_mask(sx, sy)
    out += line
  }
}
)mkpro";

  {
    const CompileResult baseline = compile_variant(register_helper_source, false, false);
    const CompileResult optimized = compile_variant(register_helper_source, true, false);

    require(baseline.implemented, "baseline register-helper variant should compile");
    for (const Diagnostic& diagnostic : optimized.diagnostics) {
      require(diagnostic.severity != DiagnosticSeverity::Error,
              "stack-resident register-helper variant should not report errors: " +
                  diagnostic.message);
    }
    require(optimized.implemented, "stack-resident register-helper variant should compile");
    require(has_optimization(optimized, "stack-resident-helper-abi-blocked"),
            "register-helper variant should report its blocked stack ABI");

    const std::string baseline_out = baseline.registers.at("out");
    const std::string optimized_out = optimized.registers.at("out");
    const Observation baseline_observation =
        observe(step_opcodes(baseline.steps), {"В/О", "С/П"}, baseline.preloads, {baseline_out});
    const Observation optimized_observation = observe(
        step_opcodes(optimized.steps), {"В/О", "С/П"}, optimized.preloads, {optimized_out});
    require_same_observation(optimized_observation, baseline_observation,
                             "register-helper stack materialization");
  }

  const std::string control_flow_source = R"mkpro(
program CrossFlowEq {
  state {
    x: packed = 3
    y: packed = 4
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
)mkpro";

  {
    const CompileResult baseline = compile_variant(control_flow_source, false, false);
    const CompileResult optimized = compile_variant(control_flow_source, true, false);

    require(baseline.implemented, "control-flow baseline should compile");
    require(optimized.implemented, "control-flow stack-resident variant should compile");
    require(has_optimization(optimized, "stack-resident-control-flow"),
            "control-flow stack variant should report stack-resident-control-flow");

    const std::vector<int> baseline_codes = step_opcodes(baseline.steps);
    const std::vector<int> optimized_codes = step_opcodes(optimized.steps);

    const Observation baseline_observation = observe(baseline_codes, {"В/О", "С/П"},
                                                    baseline.preloads, {});
    const Observation optimized_observation = observe(optimized_codes, {"В/О", "С/П"},
                                                     optimized.preloads, {});
    require_same_observation(optimized_observation, baseline_observation,
                             "control-flow stack-resident");
  }

  const std::string repeated_unary_source = R"mkpro(
program RepeatedUnaryArgEq {
  state {
    a: packed = 2
    b: packed = 5
    c: packed = 100
    d: packed = 0
  }
  loop {
    c -= sqr(a)
    d = a + b
    c -= sqr(b)
    pause(c)
  }
}
)mkpro";

  {
    const CompileResult baseline = compile_variant(repeated_unary_source, false, false);
    const CompileResult optimized = compile_variant(repeated_unary_source, false, true);
    require(optimized.implemented, "canonicalized repeated-unary variant should compile");
    require(has_optimization(optimized, "repeated-unary-update-arg-temp"),
            "repeated-unary variant should report repeated-unary-update-arg-temp");
    const std::vector<int> baseline_codes = step_opcodes(baseline.steps);
    const std::vector<int> optimized_codes = step_opcodes(optimized.steps);
    const std::string baseline_c = baseline.registers.at("c");
    const std::string optimized_c = optimized.registers.at("c");

    const Observation before = observe(baseline_codes, {"В/О", "С/П"}, baseline.preloads, {baseline_c});
    const Observation after = observe(optimized_codes, {"В/О", "С/П"}, optimized.preloads,
                                    {optimized_c});
    require(after.display == before.display, "repeated unary canonicalization display should match");
    require(after.stopped == before.stopped, "repeated unary canonicalization stop state should match");
    require(after.registers.at(optimized_c) == before.registers.at(baseline_c),
            "repeated unary canonicalization registers should match");
  }

  const std::string impure_arg_source = R"mkpro(
program ImpureArgGuard {
  state {
    c: packed = 100
    seed: packed = 7
  }
  loop {
    c -= sqr(random(seed))
    c -= sqr(random(seed))
    halt(c)
  }
}
)mkpro";

  {
    const CompileResult canonicalized = compile_variant(impure_arg_source, false, true);
    require(!has_error_diagnostic(canonicalized),
            "impure-arg canonicalization should have no errors");
    require(!has_optimization(canonicalized, "repeated-unary-update-arg-temp"),
            "impure arg must not trigger repeated-unary-update-arg-temp");
    const bool has_scratch = std::any_of(canonicalized.registers.begin(),
                                         canonicalized.registers.end(), [](const auto& entry) {
                                           return entry.first.rfind("__mkpro_unary_arg_", 0) == 0;
                                         });
    require(!has_scratch, "impure-arg canonicalization should not allocate unary arg scratch");
  }

  const std::string multi_group_prefix = R"mkpro(
program MultiGroupUnaryEq {
  state {
    a: packed = 3
    b: packed = 5
    c: packed = 200
    d: packed = 50
  }
  loop {
    c -= sqr(a + 1)
    d -= abs(a - b)
    c -= sqr(b + 1)
    d -= abs(b - a)
    c = c + d
)mkpro";

  // A final halt only consumes X. To compare the stored value too, make
  // c live across a pause that can replace X with a keyboard answer.
  for (const bool live_across_pause : {false, true}) {
    const auto multi_group_source = multi_group_prefix +
        (live_across_pause ? "    pause(c)\n    halt(c + d)" : "    halt(c)") + "\n  }\n}\n";
    const CompileResult baseline = compile_variant(multi_group_source, false, false);
    const CompileResult canonicalized = compile_variant(multi_group_source, false, true);
    require(!has_error_diagnostic(canonicalized),
            "multi-group canonicalized stack-resident should compile");
    require(has_optimization(canonicalized, "repeated-unary-update-arg-temp"),
            "multi-group canonicalization should report repeated-unary-update-arg-temp");

    std::size_t scratch_count = 0;
    for (const auto& [name, _value] : canonicalized.registers) {
      if (name.rfind("__mkpro_unary_arg_", 0) == 0)
        ++scratch_count;
    }
    require(scratch_count == 1, "multi-group canonicalization should use one unary arg scratch");

    const std::vector<int> baseline_codes = step_opcodes(baseline.steps);
    const std::vector<int> canonicalized_codes = step_opcodes(canonicalized.steps);
    const std::string baseline_c = baseline.registers.at("c");
    const std::string canonicalized_c = canonicalized.registers.at("c");
    const Observation before = observe(baseline_codes, {"В/О", "С/П"}, baseline.preloads, {baseline_c});
    const Observation after =
        observe(canonicalized_codes, {"В/О", "С/П"}, canonicalized.preloads, {canonicalized_c});
    require(before.stopped && after.stopped, "both multi-group variants must stop");
    require(before.display == "194," && after.display == before.display,
            "both multi-group variants must show (200 - 16 - 36) + (50 - 2 - 2)");
    if (live_across_pause) {
      require(before.registers.at(baseline_c) == "194," &&
                  after.registers.at(canonicalized_c) == before.registers.at(baseline_c),
              "multi-group canonicalization must preserve the live register across pause");
    }
  }

  const std::string packed_score_pair_sum_source = R"mkpro(
program StackFunctionPackedScorePairSumEq {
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

  {
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.disable_candidate_search = true;
    baseline_options.packed_score_accumulator_helpers = true;
    const CompileResult baseline = compile_source(packed_score_pair_sum_source, baseline_options);

    CompileOptions optimized_options = baseline_options;
    optimized_options.stack_argument_function_entries = true;
    const CompileResult optimized = compile_source(packed_score_pair_sum_source, optimized_options);

    require(baseline.implemented, "packed_score pair-sum baseline should compile");
    require(optimized.implemented, "packed_score pair-sum stack-entry variant should compile");
    require(has_optimization(optimized, "packed-score-stack-resident-pair-accumulator"),
            "packed_score pair-sum stack-entry variant should use the two-pair scheduler");
    require(optimized.steps.size() < baseline.steps.size(),
            "packed_score pair-sum stack-entry variant should shrink the program");

    const std::string baseline_out = baseline.registers.at("out");
    const std::string optimized_out = optimized.registers.at("out");
    const Observation before =
        observe(step_opcodes(baseline.steps), {"В/О", "С/П"}, baseline.preloads, {baseline_out});
    const Observation after = observe(step_opcodes(optimized.steps), {"В/О", "С/П"},
                                      optimized.preloads, {optimized_out});
    require(after.display == before.display,
            "packed_score pair-sum stack-entry display should match baseline");
    require(after.stopped == before.stopped,
            "packed_score pair-sum stack-entry stop state should match baseline");
    require(after.registers.at(optimized_out) == before.registers.at(baseline_out),
            "packed_score pair-sum stack-entry out register should match baseline");
  }

  {
    const std::string source = R"mkpro(
program BranchCarriedPayloadEquivalence {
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
    CompileOptions optimized_options = baseline_options;
    optimized_options.stack_resident_temps = true;
    optimized_options.stack_argument_function_entries = true;
    optimized_options.stack_through_function_entries = true;
    optimized_options.branch_y_payload_forwarding = true;
    const CompileResult optimized = compile_source(source, optimized_options);
    require(baseline.implemented && optimized.implemented,
            "branch-carried payload equivalence variants should compile");
    require(has_optimization(optimized, "branch-y-payload-forwarding"),
            "branch-carried payload equivalence variant should use Y forwarding");
    require(has_optimization(optimized, "interprocedural-y-value-forwarding"),
            "branch-carried payload equivalence variant should carry the first call result in Y");
    require(std::none_of(optimized.steps.begin(), optimized.steps.end(),
                         [](const ResolvedStep& step) {
                           return step.comment == "set guard" || step.comment == "recall guard";
                         }),
            "interprocedural Y forwarding should remove guard register traffic");

    const std::set<std::string> baseline_registers{baseline.registers.at("left"),
                                                   baseline.registers.at("right")};
    const std::set<std::string> optimized_registers{optimized.registers.at("left"),
                                                    optimized.registers.at("right")};
    const Observation before = observe(step_opcodes(baseline.steps), {"В/О", "С/П"},
                                       baseline.preloads, baseline_registers);
    const Observation after = observe(step_opcodes(optimized.steps), {"В/О", "С/П"},
                                      optimized.preloads, optimized_registers);
    require(after.display == before.display && after.stopped == before.stopped,
            "branch-carried payload forwarding should preserve terminal behavior");
    require(after.registers.at(optimized.registers.at("left")) ==
                before.registers.at(baseline.registers.at("left")) &&
                after.registers.at(optimized.registers.at("right")) ==
                    before.registers.at(baseline.registers.at("right")),
            "branch-carried payload forwarding should preserve both branch targets");
  }

  const std::string stack_ssa_guarded_packed_digit_source = R"mkpro(
program StackSsaGuardedPackedDigitEq {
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

  {
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.stack_argument_function_entries = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline =
        compile_source(stack_ssa_guarded_packed_digit_source, baseline_options);

    CompileOptions optimized_options = baseline_options;
    optimized_options.stack_through_function_entries = true;
    optimized_options.stack_ssa_function_entries = true;
    const CompileResult optimized =
        compile_source(stack_ssa_guarded_packed_digit_source, optimized_options);

    require(baseline.implemented, "guarded stack-SSA baseline should compile");
    require(optimized.implemented, "guarded stack-SSA variant should compile");
    require(has_optimization(optimized, "function-stack-ssa-guarded-entry"),
            "guarded stack-SSA variant should use its shared stack entry");
    require(has_optimization(optimized, "current-xy-packed-digit-rmw"),
            "guarded stack-SSA variant should consume the deferred operand from Y");
    require(optimized.steps.size() < baseline.steps.size(),
            "guarded stack-SSA variant should shrink the program");

    const std::array<const char*, 2> logical_registers{"changed", "unchanged"};
    std::set<std::string> baseline_registers;
    std::set<std::string> optimized_registers;
    for (const char* name : logical_registers) {
      baseline_registers.insert(baseline.registers.at(name));
      optimized_registers.insert(optimized.registers.at(name));
    }
    const Observation before =
        observe(step_opcodes(baseline.steps), {"В/О", "С/П"}, baseline.preloads,
                baseline_registers, true);
    const Observation after =
        observe(step_opcodes(optimized.steps), {"В/О", "С/П"}, optimized.preloads,
                optimized_registers, true);
    require(after.stopped == before.stopped,
            "guarded stack-SSA stopped state should match");
    require(after.display == before.display,
            "guarded stack-SSA display should match");
    require(after.stack == before.stack,
            "guarded stack-SSA X1/X/Y/Z/T state should match");
    for (const char* name : logical_registers) {
      const std::string& actual = after.registers.at(optimized.registers.at(name));
      const std::string& expected = before.registers.at(baseline.registers.at(name));
      require(actual == expected,
              std::string("guarded stack-SSA register ") + name +
                  " should match: expected " + expected + ", got " + actual);
    }
  }

  const std::string stack_through_function_entry_source = R"mkpro(
program StackThroughFunctionEntryEq {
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

  {
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.stack_resident_temps = true;
    baseline_options.stack_argument_function_entries = true;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline =
        compile_source(stack_through_function_entry_source, baseline_options);

    CompileOptions optimized_options = baseline_options;
    optimized_options.stack_through_function_entries = true;
    const CompileResult optimized =
        compile_source(stack_through_function_entry_source, optimized_options);

    require(baseline.implemented, "stack-through function-entry baseline should compile");
    require(optimized.implemented, "stack-through function-entry variant should compile");
    require(has_optimization(optimized, "function-stack-through-param"),
            "stack-through function-entry variant should carry its parameter in Y");
    require(optimized.steps.size() < baseline.steps.size(),
            "stack-through function-entry variant should shrink the program");

    const std::array<const char*, 6> logical_registers{
        "seed", "left", "right", "pad1", "pad2", "pad3"};
    std::set<std::string> baseline_registers;
    std::set<std::string> optimized_registers;
    for (const char* name : logical_registers) {
      baseline_registers.insert(baseline.registers.at(name));
      optimized_registers.insert(optimized.registers.at(name));
    }
    const Observation before =
        observe(step_opcodes(baseline.steps), {"В/О", "С/П"}, baseline.preloads,
                baseline_registers, true);
    const Observation after =
        observe(step_opcodes(optimized.steps), {"В/О", "С/П"}, optimized.preloads,
                optimized_registers, true);
    require(after.stopped == before.stopped,
            "stack-through function-entry stopped state should match");
    require(after.display == before.display,
            "stack-through function-entry display should match");
    require(after.stack == before.stack,
            "stack-through function-entry X1/X/Y/Z/T state should match");
    for (const char* name : logical_registers) {
      require(after.registers.at(optimized.registers.at(name)) ==
                  before.registers.at(baseline.registers.at(name)),
              "stack-through function-entry logical register " + std::string(name) +
                  " should match");
    }
  }

  const std::string direct_stack_abi_caller_y_source = R"mkpro(
program DirectStackAbiCallerYEq {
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
)mkpro";

  {
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.disable_candidate_search = true;
    baseline_options.stack_resident_temps = true;
    baseline_options.stack_argument_function_entries = true;
    const CompileResult baseline =
        compile_source(direct_stack_abi_caller_y_source, baseline_options);

    CompileOptions optimized_options = baseline_options;
    optimized_options.branch_y_payload_forwarding = true;
    const CompileResult optimized =
        compile_source(direct_stack_abi_caller_y_source, optimized_options);

    require(baseline.implemented, "direct stack ABI caller-Y baseline should compile");
    require(optimized.implemented, "direct stack ABI caller-Y variant should compile");
    require(has_optimization(optimized, "function-stack-abi-caller-y"),
            "direct stack ABI should publish its caller-Y fact");
    require(!has_optimization(optimized, "interprocedural-y-value-forwarding"),
            "direct stack ABI must reject recall elision without X1/Z/T proof");
    require(optimized.steps.size() <= baseline.steps.size(),
            "a proved direct stack ABI must not enlarge the program when recall elision is "
            "rejected");

    const Observation before =
        observe(step_opcodes(baseline.steps), {"В/О", "С/П"}, baseline.preloads, {}, true);
    const Observation after =
        observe(step_opcodes(optimized.steps), {"В/О", "С/П"}, optimized.preloads, {}, true);
    require_same_observation(after, before, "direct stack ABI recall-elision rejection");
  }

  const std::string materialized_function_stack_entry_source = R"mkpro(
program MaterializedFunctionStackEntryEq {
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

  {
    CompileOptions baseline_options;
    baseline_options.budget = 999999;
    baseline_options.disable_candidate_search = true;
    const CompileResult baseline =
        compile_source(materialized_function_stack_entry_source, baseline_options);

    CompileOptions optimized_options = baseline_options;
    optimized_options.stack_resident_temps = true;
    optimized_options.stack_argument_function_entries = true;
    const CompileResult optimized =
        compile_source(materialized_function_stack_entry_source, optimized_options);

    require(baseline.implemented, "materialized function stack-entry baseline should compile");
    require(optimized.implemented,
            "materialized function stack-entry optimized variant should compile");
    require(has_optimization(optimized, "function-stack-entry-materialized-params"),
            "materialized function stack-entry variant should use the shared prologue");
    require(optimized.steps.size() < baseline.steps.size(),
            "materialized function stack-entry variant should shrink the program");

    const std::set<std::string> baseline_registers{
        baseline.registers.at("left"), baseline.registers.at("right"),
        baseline.registers.at("score")};
    const std::set<std::string> optimized_registers{
        optimized.registers.at("left"), optimized.registers.at("right"),
        optimized.registers.at("score")};
    const Observation before =
        observe(step_opcodes(baseline.steps), {"В/О", "С/П"}, baseline.preloads,
                baseline_registers, true);
    const Observation after =
        observe(step_opcodes(optimized.steps), {"В/О", "С/П"}, optimized.preloads,
                optimized_registers, true);
    require_same_observation(after, before, "materialized function stack entry");
  }

  const std::filesystem::path root = std::filesystem::current_path();
  const std::array<const char*, 4> pending_programs = {
      "examples/tic-tac-toe.mkpro",
      "examples/cave-treasure.mkpro",
      "examples/giants-country.mkpro",
      "examples/tic-tac-toe-4x4.mkpro",
  };
  for (const char* file : pending_programs) {
    CompileOptions options;
    options.stack_resident_temps = true;
    options.analysis = true;
    options.budget = 999999;
    const CompileResult result = compile_source(read_file(root / file), options);
    require(result.implemented, "stack-resident example should implement " + std::string(file));
    require(!has_error_diagnostic(result), "stack-resident example should not emit errors: " +
                                             std::string(file));
    require(!result.steps.empty(), "stack-resident example should emit steps: " + std::string(file));
  }
}

} // namespace mkpro::tests
