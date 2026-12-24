#include "control_flow_test_support.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace mkpro::tests {

namespace {

// The numeric IDs allow replay of the original and expanded seed 61 corpora.
// Hand-written reductions have separate descriptive labels.
struct Example {
  std::string label;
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
    source += expr.starts_with("a ") ? "  pause(a)\n" : "  pause(result)\n";
  return source + "  halt(n)\n}\n";
}

void check_example(const Example& example, bool disable_search) {
  CompileOptions options;
  options.strict = true;
  options.disable_candidate_search = disable_search;
  const auto compiled = compile_source(program(example), options);
  const auto label = "case " + example.label +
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

void check_board_and_prompt(bool disable_search) {
  CompileOptions options;
  options.strict = true;
  options.disable_candidate_search = disable_search;
  const auto compile = [&](const std::string& source) {
    const auto result = compile_source(source, options);
    for (const auto& issue : result.diagnostics)
      require(issue.severity != DiagnosticSeverity::Error, issue.message);
    require(result.implemented, "board or prompt probe did not compile");
    return result;
  };
  const auto run = [](emulator::MK61& calc, const CompileResult& result) {
    if (result.setup_program)
      control_flow::run_listing(calc, result.setup_program->steps, "probe setup");
    else
      for (const auto& preload : result.preloads)
        calc.set_register(preload.register_name, preload.value);
    control_flow::run_listing(calc, result.steps, "probe");
  };
  const auto resume = [](emulator::MK61& calc, int key, int expected, const std::string& label) {
    if (key >= 0)
      calc.input_number(std::to_string(key), true);
    calc.press("С/П");
    require(calc.run_until_stable(2000, 6).stopped, label + " did not stop");
    if (expected >= 0)
      require(calc.display_text() == std::to_string(expected) + ",",
              label + " got " + calc.display_text() + " expected " + std::to_string(expected));
  };
  for (const std::string op : {"bit_and", "bit_or", "bit_xor"}) {
    // The leading digit of every bitwise result is 8. The MK-61 retains
    // b in Y, so an unprotected addition would produce 4 + 8 instead.
    const auto bits = compile("program Bits {\n  state {\n    a: packed = 3\n"
                              "    b: packed = 4\n    c: packed = 5\n  }\n"
                              "  halt(a + " + op + "(b, c))\n}\n");
    control_flow::check_display(bits, {}, 11, op + " must preserve the left operand");
  }
  const auto prompt = compile(R"mkpro(
program Prompts {
  state {
    a: packed
    b: packed
  }
  fn ask() { pause(42) }
  fn again() { ask() }
  again()
  a = read()
  ask()
  b = read()
  halt(a * 10 + b)
}
)mkpro");
  emulator::MK61 calc;
  run(calc, prompt);
  require(calc.display_text() == "42,", "missing initial prompt");
  resume(calc, 3, 42, "nested prompt");
  resume(calc, 7, 37, "prompt inputs");
  const auto grid = compile(R"mkpro(
program Marked {
  board field(1..9, 0..6)
  state {
    marks: cells(field) = 0
    mark: coord(field) = 59
    probe: coord(field) = 59
  }
  marks += mark
  halt(1 + (probe in marks))
}
)mkpro");
  emulator::MK61 marked;
  run(marked, grid);
  require(marked.display_text() == "2,", "membership must not join adjacent digits");
  for (bool small : {false, true}) {
    const auto board = compile(std::string("program Board {\n  board field(") +
                               (small ? "1..3, 1..3" : "0..9, 0..9") + R"mkpro()
  state {
    marks: cells(field) = 0
    p: coord(field)
    q: coord(field)
  }
  p = read()
  marks += p
  q = read()
  pause(q in marks)
  marks += q
  marks -= p
  pause(p in marks)
  halt(q in marks)
}
)mkpro");
    const auto check = [&](int p, int q) {
      emulator::MK61 test;
      const auto label = "cells " + std::to_string(p) + " and " + std::to_string(q);
      run(test, board);
      resume(test, p, -1, label);
      resume(test, q, 0, label);
      resume(test, -1, 0, label);
      resume(test, -1, 1, label);
    };
    check(11, 12);
    if (!small) {
      check(0, 99);
      for (int end : {24, 49, 74})
        check(end, end + 1);
    }
  }
}

} // namespace

void language_expression_regressions_match_rom() {
  check_board_and_prompt(false);
  check_board_and_prompt(true);
  const auto tail = control_flow::compile_probe(R"mkpro(
program Continuation {
  state {
    b: packed = 2
    n: packed = 3
  }
  fn pair(x, y) { return x * 10 + y }
  halt((abs(1) > !pair(b, b == n)) * b)
}
)mkpro");
  control_flow::check_display(tail, {}, 2, "expanded 4691 must return to halt");
  const auto fractional = control_flow::compile_probe(R"mkpro(
program FlagLifetime {
  state {
    a: packed = 5
    n: packed = -0.5
    result: packed
  }
  fn tick() {
    n++
    return n
  }
  if ((a + n) || n) + tick() == (1 || n) % 9 { result = 1 }
  else { result = 0 }
  pause(result)
  halt(n)
}
)mkpro");
  control_flow::check_display(fractional, {}, 0, "the flag plus 0.5 is no longer a flag");

  for (const std::string type : {"flag", "counter 0..1", "packed"}) {
    const auto test = control_flow::compile_probe("program DeadFlag {\nstate {\na: " + type +
                                                  " = 1\nx: packed\n}\n"
                                                  "x = a + 0.5\nif x == 1 { halt(1) }\nhalt(0)\n}");
    control_flow::check_display(test, {}, 0, "the temporary contains 1.5 after " + type);
    require(test.steps.size() <= 10, "a packed comparison after " + type + " must fit ten cells");
  }

  const std::vector<Example> cases{
      {"reused flag", "a: flag = 1\nx: packed\nn: packed = 2",
       "x = a + 0.5\n  if x == 1 { result = 1 }\n  else { result = 0 }", 0, 2, 13},
      {"reused counter", "a: counter 0..1 = 1\nx: packed\nn: packed = 2",
       "x = a + 0.5\n  if x != 1 { result = 1 }\n  else { result = 0 }", 1, 2, 12},
      {"label changes selector", "n: packed = 0",
       "match n {\n    tick() => result = 1\n    otherwise => result = 0\n  }", 0, 1},
      {"expanded 3700", "n: packed = 0",
       "match n {\n    tick() => result = 0\n    otherwise => result = 1\n  }", 1, 1},
      {"expanded 3701", "n: packed = 0\nkey: packed",
       "key = n\n  if key == tick() { result = 0 }\n  else { result = 1 }", 1, 1},
      {"inverted inequality", "n: packed = 0\nkey: packed",
       "key = n\n  if key != tick() { result = 0 }\n  else { result = 1 }", 0, 1},
      {"next label uses original selector", "n: packed = 0",
       "match n {\n    tick() => result = 1\n    1 => result = 2\n    otherwise => result = 0\n  }",
       0, 1},
      {"nested call changes selector", "n: packed = 1",
       "fn nested() { return tick() }\n  match n {\n    nested() => result = 9\n"
       "    1..3 => result = 1\n    otherwise => result = 0\n  }", 1, 2},
      {"logical label", "n: packed = 0",
       "match n {\n    n || 1 => result = 1\n    otherwise => result = 0\n  }", 0, 0},
      {"lazy labels", "n: packed = 0",
       "match n {\n    n && tick(), tick() => result = 1\n    otherwise => result = 0\n  }",
       1, 0},
      {"expanded 640", "n: packed = 1",
       "match n + 1 {\n    (n && tick()) + 1 => result = 9\n    otherwise => result = 9\n  }",
       9, 2, 13},
      {"same arms skip the call", "n: packed = 0",
       "match n + 1 {\n    (n && tick()) + 1 => result = 9\n    otherwise => result = 9\n  }",
       9, 0, 13},
      {"negated label", "n: packed = 1",
       "match n {\n    !n => result = 1\n    otherwise => result = 0\n  }", 0, 1},
      {"range before call", "n: packed = 2",
       "match n {\n    !n, 1..3, tick() => result = 1\n    otherwise => result = 0\n  }",
       1, 2},
      {"selector and label calls", "n: packed = 0",
       "match tick() {\n    tick() => result = 1\n    n || tick() => result = 2\n"
       "    otherwise => result = 0\n  }", 2, 2},
      {"expanded 195", "a: packed = 2\nn: packed = 5", "a += a - (3 == sum(!!1, a))", 3, 5},
      {"single-use temp", "a: packed = 2\nn: packed = 5", "a = a + a - (3 == sum(!!1, a))", 3, 5},
      {"expanded 2926", "a: packed = 5\nn: packed = 4",
       "if ((a + n) || n) + tick() == (1 || n) % 9 { result = 1 }\n  else { result = 0 }", 0, 5, 26},
      {"expanded 930", "a: packed = 5\nb: packed = -1\nn: packed = 2",
       "result = sum(first(-4, b && a), max(tick() || 9, a))", 1, 3, 33},
      {"expanded 1748", "a: packed = 2\nb: packed = 3\nn: packed = 0",
       "if pair(a, a - sum(pair(n || b, b || b), a)) { result = 1 }\n  else { result = 0 }", 1, 0, 37},
      {"expanded 2023", "a: packed = -1\nb: packed = 5\nn: packed = 1",
       "if first(a, abs(n && int(b / 9))) == b { result = 1 }\n  else { result = 0 }", 0, 1, 24},
      {"expanded 6028", "n: packed = 5", "pause(last(max(0, (!0)), (1 || (n % 5))))", 1, 5},
      {"expanded 6049", "a: packed = -4\nb: packed = 3\nn: packed = 2",
       "result = tick() * a + (tick() * a + b) % 4", -13, 4},
      {"expanded 9971", "a: packed = 9\nn: packed = 4", "result = int(last(!(a != a), n >= n) / 3)", 0, 4},
      {"nested first", "a: packed = 1\nn: packed = 0",
       "pause(first(first(a, n || a), n || tick()))", 1, 1},
      {"nested last", "a: packed = 1\nn: packed = 0",
       "pause(last(last(a, n || a), a || tick()))", 1, 0},
      {"boolean identity", "n: packed = 2", "pause((n < 5) == 1)", 1, 2, 12},
      {"boolean complement", "n: packed = 2", "pause(0 == (n < 5))", 0, 2, 10},
      {"boolean range", "n: packed = 2", "pause((n < 5) <= -4)", 0, 2, 4},
      {"boolean left bound", "n: packed = 2", "pause(0 <= (n < 5))", 1, 2, 4},
      {"boolean decimal", "n: packed = 2", "pause((n < 5) > 0.5)", 1, 2, 12},
      {"boolean assignment", "n: packed = 2", "result = (n < 5) == 0", 0, 2},
      {"observable constant", "n: packed = 2", "pause((tick() < 5) <= -4)", 0, 3},
      {"observable inverse", "n: packed = 2", "pause((tick() < 5) == 0)", 0, 3},
      {"51", "a: packed = -1\nn: packed = 0", "a += ((!0) * n <= 3)", 0, 0, 14},
      {"54", "n: packed = 0", "result = !abs(tick())", 0, 1},
      {"197", "a: packed = 3\nn: packed = 3",
       "if (a * first(a, a)) <= (n != n) { result = 1 }\n  else { result = 0 }", 0, 3},
      {"203", "a: packed = 5\nn: packed = 4", "a += tick() + int((n + (1 || tick())) / 3)", 12, 5,
       20},
      {"385", "a: packed = -1\nb: packed = 1\nn: packed = 3",
       "a += int((n - sum(b, sum(-4, tick()))) / 4)", -1, 4, 21},
      {"746", "a: packed = -4\nn: packed = 1", "a += sum(tick(), a == n)", -2, 2, 20},
      {"833", "a: packed = 0\nn: packed = 1",
       "if first(a, 5 - 3) == abs(tick()) { result = 1 }\n  else { result = 0 }", 0, 2},
      {"1281", "n: packed = 1", "if pair(5, 0) != sum(-1, n) { result = 1 }\n  else { result = 0 }",
       1, 1},
      {"1837", "n: packed = 2", "if ((tick() != 9) % 5) > n { result = 1 }\n  else { result = 0 }", 0,
       3},
      {"2024", "a: packed = -1\nb: packed = 3\nn: packed = 0", "a += first(a, sum(a, b)) + 2", 0, 0},
      {"2080", "a: packed = -4\nn: packed = 2", "pause(first(-4 * n, first(n, last(a, 2))))", -8, 2},
      {"2354", "a: packed = 0\nn: packed = 1",
       "if (2 * a) <= (a > a) { result = 1 }\n  else { result = 0 }", 1, 1},
      {"3484", "n: packed = 3", "if int(1 / 9) == n { result = 1 }\n  else { result = 0 }", 0, 3},
      {"5282", "b: packed = 0\nn: packed = 0",
       "if (b * b) == (n == n) { result = 1 }\n  else { result = 0 }", 0, 0},
      {"6805", "b: packed = 3\nn: packed = 5", "pause(last(n, last(b, !(n <= b))))", 1, 5},
      {"6894", "n: packed = 5", "result = pair(9, 0)", 90, 5},
      {"8659", "a: packed = -1\nn: packed = 5", "a += max(tick(), int(n / 6) % 5)", 5, 6},
      {"9265", "a: packed = 9\nn: packed = 4", "a += first(a, n > min(n, -4)) + 2", 20, 4},
      {"9687", "n: packed = 2", "result = pair(1, 0) && n", 1, 2},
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
