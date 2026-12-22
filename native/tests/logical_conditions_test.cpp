#include "mkpro/compiler.hpp"
#include "mkpro/core/flow_sensitive_call_domains.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <map>
#include <string>
#include <vector>

namespace mkpro::tests {
namespace {

CompileResult compile_probe(const std::string& source) {
  const auto result = compile_source(source);
  for (const auto& diagnostic : result.diagnostics)
    require(diagnostic.severity != DiagnosticSeverity::Error, diagnostic.message);
  require(result.implemented, "logical condition probe must compile");
  return result;
}

void check_display(const CompileResult& program, const std::map<std::string, int>& inputs,
                   int expected, const std::string& description) {
  emulator::MK61 calc;
  std::vector<int> codes;
  for (const auto& step : program.steps)
    codes.push_back(step.opcode);
  require(calc.load_program(codes).diagnostics.empty(), "probe must fit in the MK-61");
  for (const auto& preload : program.preloads)
    calc.set_register(preload.register_name, preload.value);
  for (const auto& [name, value] : inputs)
    calc.set_register(program.registers.at(name), std::to_string(value));
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(1000, 6).stopped, description + " did not stop");
  const auto wanted = std::to_string(expected) + ",";
  require(calc.display_text() == wanted,
          description + " expected " + wanted + " got " + calc.display_text());
}

} // namespace

void parser_logical_conditions() {
  const auto ast = parse_program(R"mkpro(
program Grouped {
  if a != 0 ||
     !(b in cells || c) && (n + 1) * 2 >= f(array[i + 1]) {
    halt(1)
  } else if !!x {
    halt(2)
  }
}
)mkpro");
  const auto& branch = ast.v2->body.at(0);
  const auto& either = branch.body.at(0);
  require(either.op == "||" && either.body.size() == 2 && either.line == 3,
          "a continued condition must keep the original line and outer disjunction");
  require(either.body[0].predicate->op == "!=", "!= must remain a comparison");
  const auto& both = either.body[1];
  require(both.op == "&&" && both.body.size() == 2, "&& must bind more tightly than ||");
  const auto& group = both.body[0];
  require(group.negated && group.op == "||" && group.body.at(0).predicate->kind == "v2_contains",
          "negation must apply to the entire parenthesized group");
  require(both.body[1].predicate->left == "(n + 1) * 2" &&
              both.body[1].predicate->right == "f(array[i + 1])",
          "arithmetic, calls and indices must stay inside one comparison");
  require(!branch.else_body.at(0).negated && branch.else_body.at(0).predicate->left == "x",
          "two negations cancel in else if");

  for (const std::string condition : {"a &&", "|| b", "a && || b", "!", "()", "(a]", "a & b",
                                      "a | b", "a && (b || )", "a != 2 && b == 1 == c"}) {
    try {
      (void)parse_program("program Bad {\n if " + condition + " { halt(0) }\n}");
    } catch (const ParseError& error) {
      require(error.line() == 2, "condition error must point at the if line");
      continue;
    }
    throw std::runtime_error("invalid condition was accepted: " + condition);
  }
}

void logical_condition_call_domains() {
  const auto ast = parse_program(R"mkpro(
program Ranges {
  state {
    x: packed
    n: packed = 1
    result: packed
  }
  fn save(a) { result = a }
  fn finish(a) { result = a }
  unless x != 2 && x != 4 { save(x) }
  while n >= 1 && n < 4 { n++ }
  finish(n)
  halt(result)
}
)mkpro");
  const auto domains = core::prove_flow_sensitive_call_domains(*ast.v2, {"save", "finish"});
  const auto& saved = domains.at("save");
  require(saved.valid && saved.domain.minimum == 2 && saved.domain.maximum == 4,
          "the negated conjunction must join both ways to reach save");
  const auto& finished = domains.at("finish");
  require(finished.valid && finished.domain.minimum == 4 && finished.domain.maximum == 4,
          "the loop exit must use the false paths of the final test");
}

void emulator_logical_conditions() {
  const auto precedence = compile_probe(R"mkpro(
program Precedence {
  state {
    a: packed
    b: packed
    c: packed
  }
  if a || b && !c { halt(1) }
  else { halt(2) }
}
)mkpro");
  require(precedence.steps.size() <= 10 && precedence.registers.size() == 3,
          "three tests and two halts must fit in ten cells without a Boolean temporary");
  const auto grouped = compile_probe(R"mkpro(
program Grouped {
  state {
    a: packed
    b: packed
    c: packed
  }
  fn test() {
    unless (a || b) && !c { return 2 }
    else { return 1 }
  }
  halt(test())
}
)mkpro");
  for (int mask = 0; mask < 8; ++mask) {
    const int a = mask & 1, b = mask & 2, c = mask & 4;
    const std::map<std::string, int> inputs{{"a", a}, {"b", b}, {"c", c}};
    check_display(precedence, inputs, a || (b && !c) ? 1 : 2, "precedence " + std::to_string(mask));
    check_display(grouped, inputs, (a || b) && !c ? 1 : 2, "grouped " + std::to_string(mask));
  }

  const auto guarded = compile_probe(R"mkpro(
program Guarded {
  state { x: packed }
  if x && (10 / x) > 2 { halt(1) }
  else if !x || 20 / x == 4 { halt(2) }
  else { halt(3) }
}
)mkpro");
  check_display(guarded, {{"x", 0}}, 2, "both divisions by zero are skipped");
  check_display(guarded, {{"x", 2}}, 1, "first division");
  check_display(guarded, {{"x", 5}}, 2, "second division");
  check_display(guarded, {{"x", 6}}, 3, "fallthrough to else");

  const auto membership = compile_probe(R"mkpro(
program Membership {
  field: board(0..9, 0..9)
  state {
    cell: coord(field)
    foxes: coord_list(field, 1) = 0
    ready: flag
  }
  if ready && !(cell in foxes) { halt(1) }
  else { halt(2) }
}
)mkpro");
  check_display(membership, {{"ready", 1}, {"cell", 0}}, 2, "negated membership hit");
  check_display(membership, {{"ready", 1}, {"cell", 3}}, 1, "negated membership miss");
  check_display(membership, {{"ready", 0}, {"cell", 3}}, 2, "skipped membership");

  const auto effects = compile_probe(R"mkpro(
program Effects {
  state {
    enabled: flag
    calls: packed = 0
  }
  fn record(digit) {
    calls = calls * 10 + digit
    return digit
  }
  if !(enabled && record(1) || record(2)) { halt(9) }
  else { halt(calls) }
}
)mkpro");
  check_display(effects, {{"enabled", 1}}, 1, "true left side of || skips second call");
  check_display(effects, {{"enabled", 0}}, 2, "false left side of && skips first call");

  const auto chain = compile_probe(R"mkpro(
program Chain {
  state { calls: packed = 0 }
  fn record(digit) {
    calls = calls * 10 + digit
    return digit
  }
  if record(1) && record(2) && !record(3) && record(4) { halt(9) }
  else { halt(calls) }
}
)mkpro");
  check_display(chain, {}, 123, "chained calls run once in order until the first false test");

  const auto bypass = compile_probe(R"mkpro(
program Bypass {
  state {
    enabled: flag
    value: packed
  }
  fn replace() {
    value = 9
    return 1
  }
  value = 7
  if enabled && replace() { value++ }
  halt(value)
}
)mkpro");
  check_display(bypass, {{"enabled", 0}}, 7, "the skipped call must preserve the previous store");
  check_display(bypass, {{"enabled", 1}}, 10, "the executed call updates the state");

  const auto loop = compile_probe(R"mkpro(
program Repeat {
  state {
    remaining: packed
    calls: packed = 0
  }
  fn visit() {
    calls++
    return calls - 3
  }
  while remaining && visit() {
    remaining--
  }
  halt(calls)
}
)mkpro");
  check_display(loop, {{"remaining", 0}}, 0, "zero iterations");
  check_display(loop, {{"remaining", 2}}, 2, "last loop test skips visit");
  check_display(loop, {{"remaining", 5}}, 3, "loop exits through visit");

  const auto negated = compile_probe(R"mkpro(
program Negated {
  state { n: packed }
  while !(n >= 3) { n++ }
  halt(n)
}
)mkpro");
  check_display(negated, {{"n", 1}}, 3, "negated while rechecks the comparison");
  check_display(negated, {{"n", 4}}, 4, "negated while skips its body");
}

} // namespace mkpro::tests
