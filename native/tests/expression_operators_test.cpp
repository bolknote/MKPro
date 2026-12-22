#include "mkpro/core/parser.hpp"

#include "control_flow_test_support.hpp"

#include <algorithm>

namespace mkpro::tests {
using control_flow::check_display;
using control_flow::compile_probe;

namespace {

CompileResult formula(const std::string& text) {
  return compile_probe("program Formula {\n state {\n a: packed\n b: packed\n }\n halt(" + text +
                       ")\n}");
}

void same_code(const CompileResult& a, const CompileResult& b, const std::string& label) {
  require(std::equal(a.steps.begin(), a.steps.end(), b.steps.begin(), b.steps.end(),
                     [](const auto& x, const auto& y) { return x.opcode == y.opcode; }),
          label + " must keep the compact listing");
}

void check_random_initializer(const std::string& expression, const std::string& expected) {
  const auto setup =
      compile_probe("program Draw {\n state { n: packed = " + expression + " }\n halt(n)\n}");
  require(setup.setup_program.has_value(), "a random initializer must run in setup");
  std::vector<int> codes;
  for (const auto& step : setup.setup_program->steps)
    codes.push_back(step.opcode);
  require(std::count(codes.begin(), codes.end(), 0x3b) == 1, "evaluate a random draw once");
  emulator::MK61 calc;
  require(calc.load_program(codes).diagnostics.empty(), "setup must fit on the MK-61");
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(1000, 6).stopped &&
              calc.read_register(setup.registers.at("n")) == expected,
          "setup must compute " + expression + " correctly");
}

} // namespace

void parser_expression_operators() {
  const auto power = parse_expression("-a^b**-c");
  require(power.kind == "unary" && power.expr->callee == "pow" &&
              power.expr->args.at(1).callee == "pow" &&
              power.expr->args.at(1).args.at(1).kind == "unary",
          "power must associate to the right, bind before unary minus and allow a signed exponent");
  const auto mod = parse_expression("a + b * c % d / e");
  require(mod.op == "+" && mod.right->op == "/" && mod.right->left->op == "%" &&
              mod.right->left->left->op == "*",
          "*, / and % must have the same precedence and associate to the left");
  const auto program = parse_program(R"mkpro(
program Tests {
  text = "a != b && c in d"
  hit = (a % 2 == 0)
  ready = !hit || (b > 0 && c in cells)
  score = ((a != b) * 8 + score - 7)
  same = (a < b) == (c > d)
  if (a == b) + (b == c) >= 1 { halt(1) }
  value = f(a >= b, weight[c != d])
}
)mkpro");
  const auto& body = program.v2->body;
  require(body[0].kind == "v2_assign" && body[1].predicate->op == "==" &&
              body[1].then_body.at(0).expr == "1" && body[1].else_body.at(0).expr == "0" &&
              body[2].kind == "v2_logical_if",
          "only a condition on the complete right-hand side should become conditional assignment");
  require(body[3].kind == "v2_assign" && body[4].predicate->op == "==" &&
              body[4].predicate->left == "(a < b)" && body[4].predicate->right == "(c > d)" &&
              body[5].predicate->op == ">=" && body[5].predicate->left == "(a == b) + (b == c)" &&
              body[6].kind == "v2_assign",
          "only top-level operators split a condition or determine the type of an assignment");
  const auto call = parse_expression(body[6].expr.value());
  require(call.callee == "f" && call.args.size() == 2 && call.args[0].op == ">=" &&
              call.args[1].index && call.args[1].index->op == "!=",
          "function arguments and array indices may contain comparisons");
  const auto comparison = parse_expression("a + b < c % 2");
  require(comparison.op == "<" && comparison.left->op == "+" && comparison.right->op == "%",
          "comparison binds less tightly than arithmetic on both sides");
  for (const std::string bad : {"a %", "** b", "a ^ ^ b", "a *** b", "a % % b", "a < b < c",
                                "a == b != c", "(a >= ) * 2", "a < = b"}) {
    try {
      (void)parse_expression(bad, 4);
    } catch (const ParseError& e) {
      require(e.line() == 4, "invalid expression must retain the source line");
      continue;
    }
    throw std::runtime_error("invalid expression accepted: " + bad);
  }
}

void emulator_expression_operators() {
  same_code(formula("a ^ 2"), formula("sqr(a)"), "square");
  same_code(formula("a ** b"), formula("pow(a, b)"), "general power");
  same_code(formula("10 ^ a"), formula("pow10(a)"), "decimal power");
  same_code(formula("7 % 2"), formula("1"), "constant remainder");
  same_code(formula("a % 1"), formula("frac(a)"), "fractional part");
  require(formula("a % 2").steps.size() <= formula("frac(a / 2) * 2").steps.size(),
          "parity must fit the fractional quotient listing");
  check_display(formula("2 ^ 3 ** 2"), {}, 512, "right-associative powers");
  check_display(formula("-a ^ 2"), {{"a", 3}}, -9, "negated square");
  check_display(formula("(-a) ** 2"), {{"a", 3}}, 9, "signed base");
  check_display(formula("2 ^ -2 * 100"), {}, 25, "signed exponent");
  check_display(compile_probe(R"mkpro(
program Fold {
  const C = 2 ** 3 % 5
  const D = 0.3 % 0.1
  halt(C + 10 * (D + 7.5 % 2))
}
)mkpro"),
                {}, 18, "exact decimal remainder and named constants");

  const auto dynamic = formula("a % b");
  require(dynamic.steps.size() <= 9 && dynamic.registers.size() == 2,
          "a variable remainder should keep the dividend on the stack and reload the divisor");
  for (const int a : {-23, -7, 0, 7, 23}) {
    for (const int b : {-3, 2, 7}) {
      check_display(dynamic, {{"a", a}, {"b", b}}, a % b, "signed remainder");
    }
  }
  check_display(formula("a % 3"), {{"a", 7}}, 1, "recurring decimal quotient");
  check_display(formula("a % 4"), {{"a", -7}}, -3, "signed power of two remainder");
  check_display(formula("b * (a % 3)"), {{"a", 7}, {"b", 5}}, 5, "grouped right remainder");
  check_display(formula("a % (b % 4)"), {{"a", 7}, {"b", 7}}, 1, "nested remainder");
  check_display(formula("a % (b + 1)"), {{"a", 23}, {"b", 6}}, 2, "computed divisor");
  check_display(formula("a % 3.5"), {{"a", 23}}, 2, "fractional divisor");
  check_display(formula("a % int(random(3, 4, 0.25))"), {{"a", 23}}, 2,
                "seeded draw must preserve the dividend");
  check_random_initializer("int(random(7, 8, 0.3)) % 3", "1,");
  const auto invalid = compile_source("program Bad {\n halt(7 % 0)\n}");
  require(std::any_of(invalid.diagnostics.begin(), invalid.diagnostics.end(),
                      [](const auto& diagnostic) {
                        return diagnostic.severity == DiagnosticSeverity::Error;
                      }),
          "a zero divisor must be diagnosed");
}

void emulator_comparison_expressions() {
  const auto compare = [](const std::string& op, int less, int equal, int greater) {
    const auto test = formula("8 * (a / 10 " + op + " b / 10)");
    check_display(test, {{"a", -2}, {"b", -1}}, less * 8, "-0.2 " + op + " -0.1");
    check_display(test, {{"a", -1}, {"b", -1}}, equal * 8, "-0.1 " + op + " -0.1");
    check_display(test, {{"a", 0}, {"b", -1}}, greater * 8, "0 " + op + " -0.1");
  };
  compare("==", 0, 1, 0);
  compare("!=", 1, 0, 1);
  compare("<", 1, 0, 0);
  compare(">", 0, 0, 1);
  compare("<=", 1, 1, 0);
  compare(">=", 0, 1, 1);
  same_code(formula("8 * (a != b)"), formula("8 * sign(abs(a - b))"), "comparison as a factor");
  same_code(formula("8 * (1 + 2 > 2)"), formula("8"), "constant comparison");
  same_code(formula("0 < a"), formula("a > 0"), "zero on either side");
  same_code(formula("0 == a % 2"), formula("a % 2 == 0"), "symmetric divisibility test");
  check_display(compile_probe(R"mkpro(
program Shadow {
  const BONUS = 8 * (2 < 3)
  state { a: packed }
  fn sign(n) { return 7 }
  fn abs(n) { return 8 }
  halt((a != 2) * BONUS)
}
)mkpro"),
                {{"a", 3}}, 8, "user-defined functions cannot replace comparison operations");
  const auto nested = formula("((a < b) == (a != b)) * 7");
  check_display(nested, {{"a", 3}, {"b", 4}}, 7, "parenthesized comparison operands");
  check_display(nested, {{"a", 4}, {"b", 3}}, 0, "unequal comparison operands");
  const auto indexed = compile_probe(R"mkpro(
program Lookup {
  state {
    a: packed
    b: packed
    values: packed[0..1] = [3, 8]
  }
  halt(values[a < b])
}
)mkpro");
  check_display(indexed, {{"a", 2}, {"b", 5}}, 8, "true comparison selects index one");
  check_display(indexed, {{"a", 2}, {"b", 2}}, 3, "false comparison selects index zero");
  same_code(formula("a % 2 == 0"), formula("frac(a / 2) == 0"), "divisibility as a value");
  const auto sum = formula("(a > b) + (a == b) * 2");
  check_display(sum, {{"a", 3}, {"b", 3}}, 2, "two comparison results");
  check_display(sum, {{"a", 4}, {"b", 3}}, 1, "strict comparison in a sum");
  const auto score = compile_probe(R"mkpro(
program Score {
  state {
    a: packed
    b: packed
    score: packed
  }
  score += (a != b) * 8
  halt(score)
}
)mkpro");
  check_display(score, {{"a", 4}, {"b", 4}, {"score", 10}}, 10, "unchanged score");
  check_display(score, {{"a", 3}, {"b", 4}, {"score", 10}}, 18, "score update");
  require(score.registers.size() == 3, "inline comparison needs no temporary flag register");
  const auto formula_assignment = compile_probe(R"mkpro(
program Miss {
  state {
    player: packed
    prediction: packed
  }
  change = ((player != prediction) * 8 - 7)
  halt(change)
}
)mkpro");
  check_display(formula_assignment, {{"player", 2}, {"prediction", 2}}, -7,
                "an arithmetic assignment must keep the entire number");
  check_display(formula_assignment, {{"player", 4}, {"prediction", 2}}, 1, "missed prediction");
  check_random_initializer("(random(7, 8, 0.3) >= 7) * 8", "8,");
}

void emulator_condition_assignments() {
  const auto assigned = compile_probe(R"mkpro(
program Assign {
  state {
    a: packed
    b: packed
    hit: flag
  }
  hit = a != b
  halt(hit)
}
)mkpro");
  check_display(assigned, {{"a", 4}, {"b", 4}}, 0, "false comparison");
  check_display(assigned, {{"a", 4}, {"b", 5}}, 1, "true comparison");
  const auto guard = compile_probe(R"mkpro(
program Assign {
  state { a: packed }
  a = a != 0 && !(10 / a <= 2)
  halt(a)
}
)mkpro");
  check_display(guard, {{"a", 0}}, 0, "skipped division and self assignment");
  check_display(guard, {{"a", 2}}, 1, "true negated comparison");
  check_display(guard, {{"a", 5}}, 0, "false negated comparison");
  const auto effects = compile_probe(R"mkpro(
program Effects {
  state {
    enabled: flag
    result: flag
    calls: packed = 0
  }
  fn test() {
    calls++
    return 7
  }
  result = enabled || (test() >= 7) * 8 == 8
  halt(10 * result + calls)
}
)mkpro");
  check_display(effects, {{"enabled", 1}}, 10, "skip a call on true disjunction");
  check_display(effects, {{"enabled", 0}}, 11, "evaluate the required call exactly once");
  const auto member = compile_probe(R"mkpro(
program Member {
  board field(0..9, 0..9)
  state {
    cell: coord(field)
    foxes: coord_list(field, 1) = 0
  }
  hit = cell in foxes
  halt(hit)
}
)mkpro");
  check_display(member, {{"cell", 0}}, 1, "membership hit");
  check_display(member, {{"cell", 3}}, 0, "membership miss");
  const auto parity = [](const std::string& test) {
    return compile_probe("program Parity {\n state { n: packed }\n if " + test +
                         " { halt(1) }\n else { halt(2) }\n}");
  };
  same_code(parity("n % 2 == 0"), parity("frac(n / 2) == 0"), "divisibility");
  const auto even = compile_probe(R"mkpro(
program Parity {
  state {
    n: packed
    even: flag
  }
  even = n % 2 == 0
  halt(even)
}
)mkpro");
  check_display(even, {{"n", 6}}, 1, "divisibility must test the fractional part of n / 2");
  check_display(even, {{"n", -7}}, 0, "odd negative input");
}

} // namespace mkpro::tests
