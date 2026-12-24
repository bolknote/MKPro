#include "mkpro/core/flow_sensitive_call_domains.hpp"
#include "mkpro/core/parser.hpp"

#include "control_flow_test_support.hpp"

namespace mkpro::tests {
using control_flow::check_display;
using control_flow::compile_probe;

void parser_logical_conditions() {
  const auto left = parse_expression("!x + 1", 1);
  const auto right = parse_expression("x <= !y", 1);
  require(left.op == "+" && left.left->op == "!" && right.op == "<=" && right.right->op == "!",
          "logical negation is a unary operand on either side");
  const auto membership = parse_expression("!x in cells", 1);
  const auto item = parse_expression("(!x) in cells", 1);
  require(membership.op == "!" && membership.expr->op == "in" &&
              item.op == "in" && item.left->op == "!",
          "explicit parentheses distinguish negating membership from negating its item");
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

  const auto domain_of = [](const std::string& expression) {
    const auto sample = parse_program(R"mkpro(
program Limits {
  state {
    key: packed
    a: packed = -8
    b: packed = -2
    selected: packed
    result: packed
  }
  fn record(value) { result = value }
  if key == 0 { a = 4 }
  if key == 1 { b = 9 }
  selected = )mkpro" + expression + R"mkpro(
  record(selected)
  halt(result)
}
)mkpro");
    return core::prove_flow_sensitive_call_domains(*sample.v2, {"record"}).at("record");
  };
  const auto expect = [&](const std::string& expression, int low, int high) {
    const auto proof = domain_of(expression);
    require(proof.valid && proof.decimal_derivation_exact && proof.domain.minimum == low &&
                proof.domain.maximum == high,
            "wrong interval for " + expression);
  };
  expect("min(a, b)", -8, 4);
  expect("min(b, a)", -8, 4);
  expect("max(a, b)", -2, 9);
  expect("max(b, a)", -2, 9);
  expect("max(-5, min(a, 2))", -5, 2);
  expect("min(0, max(0, b))", 0, 0);
  const auto signed_zero = domain_of("min(-a, 2)");
  require(signed_zero.valid && !signed_zero.zero_canonical_positive,
          "selection must not certify the sign of a possible negative zero");
  const auto rounded = domain_of("max(99999999 + 2 - 99999999, 3)");
  require(!rounded.valid || !rounded.decimal_derivation_exact,
          "a narrow extremum cannot repair an inexact intermediate");
  require(!domain_of("min(random(), 2)").valid && !domain_of("max(2, random())").valid,
          "an unknown operand is not an integer interval");
  expect("min0(a, b)", -8, 4);
  expect("max0(b, a)", -2, 9);
  expect("min0(a, -3)", -8, 0);
  expect("max0(3, b)", 0, 9);
  expect("min0(max(0, a), -4)", -4, 0);
  expect("max0(min(0, b), 5)", 0, 5);
  expect("min0(0, b)", 0, 0);
  expect("max0(a, 0)", 0, 0);
  expect("max0(-3, -5)", -3, -3);
  expect("min0(5, 3)", 3, 3);
  const auto raw_zero = domain_of("min0(-a, 2)");
  require(raw_zero.valid && !raw_zero.zero_canonical_positive,
          "a raw extremum must not launder a possible negative zero");
  const auto raw_rounded = domain_of("max0(99999999 + 2 - 99999999, 0)");
  require(!raw_rounded.valid || !raw_rounded.decimal_derivation_exact,
          "absorbing zero must not launder lost decimal precision");
  require(!domain_of("min0(random(), 3)").valid && !domain_of("max0(4, random())").valid,
          "a raw extremum cannot manufacture a missing operand domain");

  auto loop = parse_program(R"mkpro(
program Capped {
  state { n: counter -2..15 = 1 }
  loop {
    preview(frame("22222222", n))
    n = min(n + 2, 7)
  }
}
)mkpro");
  core::FrameFieldDomains fields;
  core::fold_finite_return_tables(*loop.v2, true, fields);
  require(fields.contains({"frame", "n"}) &&
              fields.at({"frame", "n"}) == std::pair{1, 7},
          "the frame range must include every iteration, not just initialization");
}

void emulator_logical_conditions() {
  const auto lower = compile_probe(R"mkpro(
program RawLower {
  state { x: packed }
  halt(min0(x, -2))
}
)mkpro");
  const auto upper = compile_probe(R"mkpro(
program RawUpper {
  state { x: packed }
  halt(max0(2, x))
}
)mkpro");
  for (const int value : {-3, -2, -1, 0, 1, 2, 3}) {
    check_display(lower, {{"x", value}}, value == 0 ? 0 : value < -2 ? value : -2,
                  "min0 with an absorbing zero at " + std::to_string(value));
    check_display(upper, {{"x", value}}, value == 0 ? 0 : value > 2 ? value : 2,
                  "max0 with an absorbing zero at " + std::to_string(value));
  }

  const auto clamp = compile_probe(R"mkpro(
program Clamp {
  state { x: packed }
  halt(min(7, max(x, -2)))
}
)mkpro");
  for (const int value : {-3, -2, -1, 0, 1, 7, 8})
    check_display(clamp, {{"x", value}}, value < -2 ? -2 : value > 7 ? 7 : value,
                  "nested min/max at " + std::to_string(value));

  const auto negation = compile_probe(R"mkpro(
program Negation {
  state {
    x: packed
    score: packed
  }
  score = !x + 1
  if !x == 0 { score += x + !x }
  halt(score)
}
)mkpro");
  check_display(negation, {{"x", 2}}, 3, "unary ! in condition, assignment and update");
  check_display(negation, {{"x", 0}}, 2, "unary ! of zero");
  const auto right = compile_probe("program Right {\nstate { x: packed }\nhalt(x <= !x)\n}");
  check_display(right, {{"x", 0}}, 1, "negation on the right of a comparison");
  check_display(right, {{"x", 2}}, 0, "positive operand compared with its negation");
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
  board field(0..9, 0..9)
  state {
    cell: coord(field)
    foxes: coord_list(field, 1) = 0
    ready: flag
  }
  if ready && !cell in foxes { halt(1) }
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
