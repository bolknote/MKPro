#include "control_flow_test_support.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace mkpro::tests {

namespace {

// These programs are independent of changes to the generator. The numbers
// refer to the original seed 61 corpus in tests/emulator/mkpro-fuzz.cjs.
struct Example {
  int index;
  std::string fields;
  std::string expression;
  int result;
  int counter;
  std::size_t max_cells = 105;
};

std::string program(const Example& example) {
  const auto& expr = example.expression;
  std::string source = "program Regression {\n  state {\n" + example.fields + "\n";
  if (expr.contains("result"))
    source += "    result: packed\n";
  source += "  }\n";
  if (expr.contains("tick("))
    source += "  fn tick() {\n    n++\n    return n\n  }\n";
  if (expr.contains("first("))
    source += "  fn first(x, y) { return x }\n";
  if (expr.contains("last("))
    source += "  fn last(x, y) { return y }\n";
  if (expr.contains("pair("))
    source += "  fn pair(x, y) { return x * 10 + y }\n";
  source += "  " + expr + "\n";
  if (!expr.starts_with("pause("))
    source += expr.starts_with("a +=") ? "  pause(a)\n" : "  pause(result)\n";
  return source + "  halt(n)\n}\n";
}

void check_example(const Example& example, bool disable_search) {
  CompileOptions options;
  options.strict = true;
  options.disable_candidate_search = disable_search;
  const auto compiled = compile_source(program(example), options);
  const auto label = "case " + std::to_string(example.index) +
                     (disable_search ? " without search" : " with search");
  for (const auto& issue : compiled.diagnostics)
    require(issue.severity != DiagnosticSeverity::Error, label + " " + issue.message);
  require(compiled.implemented && !compiled.steps.empty(), label + " failed to compile");
  if (!disable_search)
    require(compiled.steps.size() <= example.max_cells, label + " grew in size");
  emulator::MK61 calc({.extended = true, .angle_mode = "grad"});
  if (compiled.setup_program)
    control_flow::run_listing(calc, compiled.setup_program->steps, label + " setup");
  else
    for (const auto& preload : compiled.preloads)
      calc.set_register(preload.register_name, preload.value);
  control_flow::run_listing(calc, compiled.steps, label);
  require(calc.display_text() == std::to_string(example.result) + ",",
          label + " displayed " + calc.display_text() + "\n" + compiled.listing);
  calc.press("С/П");
  require(calc.run_until_stable(2000, 6).stopped &&
              calc.display_text() == std::to_string(example.counter) + ",",
          label + " lost a side effect or continuation\n" + compiled.listing);
}

} // namespace

void language_expression_regressions_match_rom() {
  const std::vector<Example> cases{
      {51, "a: packed = -1\nn: packed = 0", "a += ((!0) * n <= 3)", 0, 0, 14},
      {54, "n: packed = 0", "result = !abs(tick())", 0, 1},
      {197, "a: packed = 3\nn: packed = 3",
       "if (a * first(a, a)) <= (n != n) { result = 1 }\n  else { result = 0 }", 0, 3},
      {203, "a: packed = 5\nn: packed = 4", "a += tick() + int((n + (1 || tick())) / 3)", 12, 5,
       20},
      {385, "a: packed = -1\nb: packed = 1\nn: packed = 3",
       "a += int((n - sum(b, sum(-4, tick()))) / 4)", -1, 4, 21},
      {746, "a: packed = -4\nn: packed = 1", "a += sum(tick(), a == n)", -2, 2, 20},
      {833, "a: packed = 0\nn: packed = 1",
       "if first(a, 5 - 3) == abs(tick()) { result = 1 }\n  else { result = 0 }", 0, 2},
      {1281, "n: packed = 1", "if pair(5, 0) != sum(-1, n) { result = 1 }\n  else { result = 0 }",
       1, 1},
      {1837, "n: packed = 2", "if ((tick() != 9) % 5) > n { result = 1 }\n  else { result = 0 }", 0,
       3},
      {2024, "a: packed = -1\nb: packed = 3\nn: packed = 0", "a += first(a, sum(a, b)) + 2", 0, 0},
      {2080, "a: packed = -4\nn: packed = 2", "pause(first(-4 * n, first(n, last(a, 2))))", -8, 2},
      {2354, "a: packed = 0\nn: packed = 1",
       "if (2 * a) <= (a > a) { result = 1 }\n  else { result = 0 }", 1, 1},
      {3484, "n: packed = 3", "if int(1 / 9) == n { result = 1 }\n  else { result = 0 }", 0, 3},
      {5282, "b: packed = 0\nn: packed = 0",
       "if (b * b) == (n == n) { result = 1 }\n  else { result = 0 }", 0, 0},
      {6805, "b: packed = 3\nn: packed = 5", "pause(last(n, last(b, !(n <= b))))", 1, 5},
      {6894, "n: packed = 5", "result = pair(9, 0)", 90, 5},
      {8659, "a: packed = -1\nn: packed = 5", "a += max(tick(), int(n / 6) % 5)", 5, 6},
      {9265, "a: packed = 9\nn: packed = 4", "a += first(a, n > min(n, -4)) + 2", 20, 4},
      {9687, "n: packed = 2", "result = pair(1, 0) && n", 1, 2},
  };
  for (const bool disable_search : {true, false})
    for (const auto& example : cases)
      check_example(example, disable_search);
}

void compiler_enforces_final_cell_budget() {
  const std::string source = "program Budget {\n  halt(42)\n}\n";
  for (const bool disable_search : {true, false}) {
    CompileOptions options;
    options.disable_candidate_search = disable_search;
    options.budget = 1;
    for (const bool ordinary : {false, true}) {
      options.ordinary_decimal_keyboard_input = ordinary;
      const auto rejected = compile_source(source, options);
      require(!rejected.implemented &&
                  std::ranges::any_of(rejected.diagnostics,
                                      [](const auto& issue) {
                                        return issue.code == "BUDGET_EXCEEDED" &&
                                               issue.severity == DiagnosticSeverity::Error;
                                      }),
              "a completed search cannot publish two cells for a one-cell budget");
    }
    options.ordinary_decimal_keyboard_input = false;
    options.analysis = true;
    const auto analysis = compile_source(source, options);
    require(analysis.implemented && analysis.steps.size() == 2,
            "analysis must retain oversized layouts");
    options.analysis = false;
    options.budget = 2;
    require(compile_source(source, options).implemented, "the last cell of the budget is usable");
  }
  std::string large = "program Large {\n";
  for (int i = 0; i < 60; ++i)
    large += "  pause(" + std::to_string(i % 10) + ")\n";
  large += "  halt(0)\n}\n";
  CompileOptions stock;
  stock.disable_candidate_search = true;
  require(!compile_source(large, stock).implemented, "stock MK-61 must enforce the default limit");
}

} // namespace mkpro::tests
