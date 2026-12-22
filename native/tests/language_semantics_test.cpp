#include "mkpro/core/parser.hpp"

#include "control_flow_test_support.hpp"

namespace mkpro::tests {
using control_flow::check_display;
using control_flow::compile_probe;

void emulator_indexed_operand_order() {
  const auto bank = [](const std::string& expression) {
    return compile_probe("program Bank {\nstate {\nslots: packed[0..1] = [3,4]\n"
                         "i: packed\nx: packed\n}\nhalt(" +
                         expression + ")\n}");
  };
  const auto check = [&](const std::string& expr, int first, int second) {
    const auto test = bank(expr);
    check_display(test, {{"i", 0}, {"x", 12}}, first, expr + " with index zero");
    check_display(test, {{"i", 1}, {"x", 12}}, second, expr + " with index one");
  };
  check("x + slots[i]", 15, 16);
  check("slots[i] + x", 15, 16);
  check("x - slots[i]", 9, 8);
  check("x * slots[i]", 36, 48);
  check("x / slots[i]", 4, 3);
  check("x + (slots[i] * 2)", 18, 20);
  check("x + slots[1 - i]", 16, 15);
  check("x + slots[i] + slots[1 - i]", 19, 19);
  check_display(bank("10 + slots[i]"), {{"i", 1}}, 14, "a selector must not replace 10");
  check_display(bank("slots[i] - slots[1 - i]"), {{"i", 0}}, -1, "two different selectors");
  check_display(bank("i + slots[i]"), {{"i", 1}}, 5, "index is also a value");
}

void emulator_expression_effects() {
  const auto calls = [](const std::string& action) {
    return compile_probe("program Calls {\nstate { n: packed = 0 }\n"
                         "fn tick() {\nn++\nreturn n\n}\n" +
                         action + "\n}");
  };
  check_display(calls("halt(tick() + tick())"), {}, 3, "add two successive results");
  check_display(calls("halt(10 * tick() + tick())"), {}, 12, "evaluate calls left to right");
  check_display(calls("halt(tick() - tick())"), {}, -1, "subtraction cannot cancel two calls");
  check_display(calls("halt(tick() == tick())"), {}, 0, "compare two successive results");
  check_display(calls("a = tick()\nb = tick()\nhalt(a == b)"), {}, 0,
                "repeated assignments must call the function twice");
  check_display(calls("halt(10 * n + tick())"), {}, 1, "read state before a call changes it");
  check_display(calls("halt(10 * n + (tick() != 0))"), {}, 1, "read before comparison");
  for (const auto& [action, expected] : std::map<std::string, int>{
           {"= 5", 5}, {"= 1 < 2", 1}, {"++", 5}, {"+= 1", 5}, {"%= 3", 1}}) {
    const auto write = compile_probe("program Write {\nstate {\nslots: packed[0..1] = [3,4]\n"
                                     "calls: packed = 0\n}\nfn index() {\ncalls++\nreturn 1\n}\n"
                                     "slots[index()] " +
                                     action + "\nhalt(10 * slots[1] + calls)\n}");
    check_display(write, {}, 10 * expected + 1,
                  "write the cell and evaluate the index once for " + action);
  }
  for (const std::string name : {"abs", "sign", "sqr", "pow10", "frac", "int"}) {
    const auto test =
        compile_probe("program Shadow {\nstate { a: packed = -3 }\nfn " + name +
                      "(x) { return 7 }\nhalt(" + name + "(-3) + " + name + "(a))\n}");
    check_display(test, {}, 14, "user definition shadows " + name + " for both argument kinds");
  }
  const auto rounded = [](const std::string& formula) {
    return compile_probe("program Round {\nstate {\na: packed = 1\nb: packed = 1E12\n"
                         "c: packed = 1E12\n}\nhalt(" +
                         formula + ")\n}");
  };
  check_display(rounded("a + (b - c)"), {}, 1, "parentheses protect the subtraction");
  check_display(rounded("a + (b - c) + 1"), {}, 2, "outer sum must preserve parentheses");
  check_display(rounded("a + b - c"), {}, 0, "left associative rounding");
}

void compiler_compact_conditional_values() {
  const auto program = [](const std::string& body) {
    return compile_probe("program Points {\nstate {\na: packed\nb: packed\nscore: packed\n}\n" +
                         body + "\n}");
  };
  const auto check = [&](const std::string& body, const std::string& reference, bool update,
                         int yes, int no) {
    const auto compiled = program(body);
    const auto other = program(reference);
    require(compiled.steps.size() <= other.steps.size() &&
                compiled.registers.size() <= other.registers.size(),
            "conditional formula must fit the explicit branch: " + body);
    std::map<std::string, int> inputs{{"a", 3}, {"b", 2}};
    if (update)
      inputs.emplace("score", 10);
    check_display(compiled, inputs, yes, body);
    inputs["a"] = 0;
    check_display(compiled, inputs, no, body);
  };
  check("score = score + (a > b) * 8\nhalt(score)", "score += (a > b) * 8\nhalt(score)", true, 18,
        10);
  check("score += (a > b) * -8\nhalt(score)", "score -= (a > b) * 8\nhalt(score)", true, 2, 10);
  check("halt((a > b) * 8)", "if a > b { halt(8) }\nelse { halt(0) }", false, 8, 0);
  check("halt(8 * (a != 0 && a > b))", "if a != 0 && a > b { halt(8) }\nelse { halt(0) }", false, 8,
        0);
}

void parser_named_ranges_and_match_cases() {
  const auto program = parse_program(R"mkpro(
program Ranges {
  const LOW = 1
  const HIGH = LOW + 2
  const STEP = -2
  board field(LOW..HIGH, -HIGH..HIGH)
  state {
    count: counter -HIGH..HIGH = 0
    slots: packed[LOW..HIGH] = 0
    pair: group(LOW..HIGH) {
      value: packed = 0
    }
    points: coord_list(field, HIGH)
  }
  for count in HIGH..LOW step STEP { slots[count]++ }
  match count {
    -HIGH..LOW => halt(1)
    otherwise => halt(0)
  }
}
)mkpro");
  const auto& p = *program.v2;
  require(p.boards.front().width == 3 && p.boards.front().height == 7 && p.state[0].min == -3 &&
              p.state[0].max == 3 && p.state[1].bank->max == 3 && p.state[2].bank->min == 1 &&
              p.state[3].count == 3 && p.body.at(1).predicate->op == ">=" &&
              p.body.at(1).body.back().expr == "2" && p.body.back().cases[0].values.size() == 5,
          "all static integer bounds must share constant resolution");
  const auto rejected = [](const std::string& body, int line, const std::string& fragment) {
    try {
      (void)parse_program("program Bad {\nconst N = 3\n" + body + "\n}");
    } catch (const ParseError& e) {
      require(e.line() == line && std::string(e.what()).find(fragment) != std::string::npos,
              "wrong range or match diagnostic: " + std::string(e.what()));
      return;
    }
    throw std::runtime_error("invalid bound or duplicate case was accepted: " + body);
  };
  rejected("state { x: counter 0..unknown }", 3, "unknown");
  rejected("const F = 0.5\nboard field(0..F, 0..N)", 4, "integer");
  rejected("const Z = 0\nfor i in 1..3 step Z { halt(i) }", 4, "zero");
  rejected("match x {\n1..3 => halt(1)\n3 => halt(2)\n}", 5, "Duplicate");
  rejected("match x {\n1..N => halt(1)\nN..5 => halt(2)\n}", 5, "Duplicate");
  rejected("match x {\nN, 3 => halt(1)\n}", 4, "Duplicate");
  rejected("match x {\n3 => halt(1)\n2 + 1 => halt(2)\n}", 5, "Duplicate");
  rejected("fn abs(x) { return 7 }\nconst X = abs(-3)", 4, "user function");
  rejected("fn abs(x) { return 7 }\nstate { y: packed = abs(-3) }", 4, "user function");
  const auto strict = compile_source("program Add {\nfn f(x) { return x + 1 }\nhalt(f(3))\n}",
                                     CompileOptions{.strict = true});
  require(strict.implemented && strict.diagnostics.empty(), "function parameters are explicit");
  check_display(strict, {}, 4, "strict function parameter");
  const auto param_read =
      compile_source("program Read {\nfn f(x) {\nx = read()\nreturn x\n}\nhalt(f(2))\n}",
                     CompileOptions{.strict = true});
  require(param_read.implemented && param_read.diagnostics.empty(), "read into declared parameter");
  const auto global = compile_source("program Bad {\nfn f(x) { return x }\nx = 3\nhalt(f(x))\n}",
                                     CompileOptions{.strict = true});
  require(!global.implemented, "a parameter cannot declare a global with the same name");
}

} // namespace mkpro::tests
