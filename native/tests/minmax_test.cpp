#include "mkpro/compiler.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/v2_const.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mkpro::tests {

namespace {

std::string program(const std::string& function_name) {
  return R"mkpro(
program MinMax {
  state {
    a: counter -99..99 = 0
    b: counter -99..99 = 0
    out: packed = 0
  }
  loop {
    out = )mkpro" + function_name +
         R"mkpro((a, b)
    halt(out)
  }
}
)mkpro";
}

bool has_opcode(const CompileResult& result, int opcode) {
  return std::any_of(result.steps.begin(), result.steps.end(),
                     [&](const ResolvedStep& step) { return step.opcode == opcode; });
}

bool has_optimization(const CompileResult& result, const std::string& name) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                     [&](const OptimizationReport& item) { return item.name == name; });
}

void require_no_errors(const CompileResult& result, const std::string& label) {
  for (const Diagnostic& diagnostic : result.diagnostics) {
    require(diagnostic.severity != DiagnosticSeverity::Error,
            label + " should compile without errors: " + diagnostic.message);
  }
  require(result.implemented, label + " should be implemented");
}

std::optional<double> folded_value(const std::string& text) {
  const Expression expression = parse_expression(text, 1);
  return core::numeric_value_of_expression(expression, std::map<std::string, Expression>{});
}

void require_folded(const std::string& text, double expected) {
  const std::optional<double> value = folded_value(text);
  require(value.has_value(), text + " should fold as a constant expression");
  require(std::fabs(*value - expected) < 1e-12, text + " folded to the wrong value");
}

void require_rom_integer(const CompileResult& compiled,
                         const std::map<std::string, int>& inputs, int expected,
                         const std::string& label, const std::string& mode = "grad") {
  require_no_errors(compiled, label);
  require(compiled.steps.size() <= 105U, label + " must fit real program memory");
  std::vector<int> code;
  for (const ResolvedStep& step : compiled.steps)
    code.push_back(step.opcode);
  emulator::MK61 calc({.angle_mode = mode});
  require(calc.load_program(code).diagnostics.empty(), label + " must load without truncation");
  for (const PreloadReport& preload : compiled.preloads)
    calc.set_register(preload.register_name, preload.value);
  for (const auto& [name, value] : inputs)
    calc.set_register(compiled.registers.at(name), std::to_string(value));
  calc.press_sequence({"В/О", "БП", "0", "0", "С/П"});
  require(calc.run_until_stable(300, 6).stopped, label + " must stop");
  require(std::stod(calc.display_text()) == expected,
          label + ": expected " + std::to_string(expected) + ", got " + calc.display_text());
}

} // namespace

void mathematical_and_hardware_minmax() {
  const CompileResult math_maximum = compile_source(program("max"));
  const CompileResult math_minimum = compile_source(program("min"));
  const CompileResult maximum0 = compile_source(program("max0"));
  const CompileResult minimum0 = compile_source(program("min0"));
  require(!has_opcode(math_maximum, 0x36) && !has_opcode(math_minimum, 0x36),
          "mixed-sign ranges need mathematical min/max");
  require(has_optimization(math_maximum, "quirk-free-minmax-lowering") &&
              has_optimization(math_minimum, "quirk-free-minmax-lowering"),
          "min/max should report the general selection strategy");
  require(has_opcode(maximum0, 0x36) && has_opcode(minimum0, 0x36),
          "max0 and min0 must retain К max");
  for (const int a : {-7, 0, 5}) {
    for (const int b : {-9, 0, 3}) {
      const std::map<std::string, int> inputs{{"a", a}, {"b", b}};
      require_rom_integer(math_maximum, inputs, std::max(a, b), "max");
      require_rom_integer(math_minimum, inputs, std::min(a, b), "min");
      require_rom_integer(maximum0, inputs, a && b ? std::max(a, b) : 0, "max0");
      require_rom_integer(minimum0, inputs, a && b ? std::min(a, b) : 0, "min0");
    }
  }

  require_folded("max(5, 0)", 5);
  require_folded("max(0, 5)", 5);
  require_folded("max(-5, 0)", 0);
  require_folded("min(5, 0)", 0);
  require_folded("min(-5, 0)", -5);
  require_folded("min(3, 7)", 3);
  require_folded("max0(5, 0)", 0);
  require_folded("min0(0, -5)", 0);
  for (const std::string name : {"safe_max", "safe_min"}) {
    require(!folded_value(name + "(0, 5)"), name + " is not a constant builtin");
    require(!compile_source(program(name)).implemented, name + " must not remain an alias");
  }

  CompileOptions options;
  options.disable_candidate_search = true;
  const auto expression = [&](const std::string& text) {
    return compile_source("program Compare {\n  state {\n    a: packed\n    b: packed\n  }\n"
                          "  halt(" + text + ")\n}\n", options);
  };
  for (const bool search : {false, true}) {
    options.disable_candidate_search = !search;
    for (const auto& [expr, expected] :
         std::map<std::string, int>{{"max(a, a - 1)", 6},
                                    {"max(a - 1, a)", 6},
                                    {"min(a, a / 2)", 3},
                                    {"min(a / 2, a)", 3},
                                    {"max(a, a / 2)", 6},
                                    {"max0(a, a - 1)", 6},
                                    {"min(a, a % 4)", 2},
                                    {"max(a, abs(a - 1))", 6},
                                    {"max(a, a / 2) == max(a, a / 2)", 1}}) {
      require_rom_integer(expression(expr), {{"a", 6}}, expected, expr);
    }
    // max(a, a - 1) is a. Both operands of the equality disappear
    // and no physical register is needed to evaluate this expression.
    const auto identity = expression("max(a, a - 1) == max(a, a - 1)");
    require(!identity.registers.contains("a") && identity.steps.size() == 2,
            "a self-comparison of dominated maxima should fold to a literal");
    require_rom_integer(identity, {}, 1, "identical dominated maxima");
    require_rom_integer(expression("min(a, a + 1)"), {{"a", -2}}, -2,
                        "negative dependent argument");
  }
  options.disable_candidate_search = true;
  require_rom_integer(expression("max(a, b)"), {{"a", 1}, {"b", -1000000000}}, 1,
                      "max preserves a small positive operand");
  require_rom_integer(expression("min(a, b)"), {{"a", -1}, {"b", 1000000000}}, -1,
                      "min preserves a small negative operand");
  require_rom_integer(expression("max(a + 1, b)"), {{"a", 1}, {"b", -1000000000}}, 2,
                      "max preserves a computed operand");
  const auto sum = expression("2 + max0(a, b)");
  require(sum.steps.size() <= 6U && sum.registers.size() == 2U,
          "a delayed literal should need neither a temporary nor a swap");
  require_rom_integer(sum, {{"a", 5}, {"b", 2}}, 7,
                      "К max must not replace the pending addend with its Y operand");
  require_rom_integer(expression("100 - min(a, b)"), {{"a", -5}, {"b", 0}}, 105,
                      "min must preserve the pending minuend");
  require_rom_integer(expression("8 / max(a, b)"), {{"a", 0}, {"b", 4}}, 2,
                      "max must preserve the pending dividend");
  require_rom_integer(expression("min(-5, int(random()))"), {}, -5,
                      "a random draw on the right must preserve the left operand");
  require_rom_integer(expression("max0(5, int(random()) + 1)"), {}, 5,
                      "a random draw on the right of max0 must preserve the left operand");
  const auto general_clamp = expression("min(max(a, 1), 7)");
  for (const int a : {-9, 0, 1, 5, 7, 8, 24})
    require_rom_integer(general_clamp, {{"a", a}}, std::clamp(a, 1, 7), "general clamp");
  const auto compact_clamp = compile_source(R"mkpro(
program Clamp {
  state { position: counter 0..13 }
  halt(min(max(position, 1), 12))
}
)mkpro", options);
  require(has_optimization(compact_clamp, "one-step-integer-clamp"),
          "the one-step clamp supports other upper bounds");
  for (int position = 0; position <= 13; ++position)
    require_rom_integer(compact_clamp, {{"position", position}}, std::clamp(position, 1, 12),
                        "one-step clamp with a two-digit upper bound");

  const auto initial = compile_source(R"mkpro(
program Initial {
  state {
    a: packed = max(int(random()), 5)
    b: packed = min(-5, int(random()))
    c: packed = max0(int(random()), 5)
    d: packed = min0(-5, int(random()))
  }
  halt(a + b + c + d)
}
)mkpro", options);
  require_no_errors(initial, "min/max setup");
  require(initial.setup_program.has_value(), "random initializers must run in setup");
  std::vector<int> setup;
  for (const auto& step : initial.setup_program->steps)
    setup.push_back(step.opcode);
  require(std::count(setup.begin(), setup.end(), 0x3b) == 4, "one draw per initializer");
  emulator::MK61 calculator;
  require(calculator.load_program(setup).diagnostics.empty(), "min/max setup should fit");
  calculator.press_sequence({"В/О", "С/П"});
  require(calculator.run_until_stable(1000, 6).stopped, "min/max setup should stop");
  for (const auto& [name, expected] :
       std::map<std::string, int>{{"a", 5}, {"b", -5}, {"c", 0}, {"d", 0}}) {
    require(std::stod(calculator.read_register(initial.registers.at(name))) == expected,
            "min/max setup value for " + name);
  }

  // The ROM tests below supply values through registers. Leave input fields
  // uninitialized so a constant initializer cannot fold away the branch.
  // Compiler-generated comparison selectors have mathematical semantics too.
  for (const bool bounded : {false, true}) {
    for (const bool minimum : {false, true}) {
      const std::string type = bounded ? "counter 1..9" : "packed";
      const std::string label = std::string(bounded ? "nonzero " : "unknown ") +
                                (minimum ? "minimum" : "maximum");
      const CompileResult conditional = compile_source(
          "program Conditional {\n  state {\n    left: " + type +
          "\n    right: " + type + "\n    out: packed = 0\n  }\n" +
          "  if left " + (minimum ? "<" : ">") + " right { out = left }\n" +
          "  else { out = right }\n  halt(out)\n}\n", options);
      require_no_errors(conditional, label);
      if (bounded)
        require(has_optimization(conditional, minimum ? "arithmetic-if-min" : "arithmetic-if-max"),
                label + " should retain the proved compact lowering");
      const std::vector<int> values = bounded ? std::vector<int>{1, 3, 9}
                                              : std::vector<int>{-5, -1, 0, 1, 5};
      for (const int a : values) {
        for (const int b : values)
          require_rom_integer(conditional, {{"left", a}, {"right", b}},
                              minimum ? std::min(a, b) : std::max(a, b), label);
      }
    }
  }

  for (const bool lower : {false, true}) {
    const CompileResult clamp = compile_source(
        "program Clamp {\n  state { value: packed }\n  if value " +
        std::string(lower ? "<" : ">") +
        " 0 { value = 0 }\n  halt(value)\n}\n", options);
    for (const int value : {-5, -1, 0, 1, 5})
      require_rom_integer(clamp, {{"value", value}},
                          lower ? std::max(value, 0) : std::min(value, 0), "zero clamp");
  }

  const CompileResult double_clamp = compile_source(R"mkpro(
program ClampAndDelta {
  state {
    expected_mode("grd")
    depth: counter 0..3
    next: counter -1..4 = 0
    movement: counter -1..1 = 0
  }
  next = depth + sign(cos(100))
  if next < 0 { next = 0 }
  if next > 3 { next = 3 }
  movement = next - depth
  depth = next
  halt(10 * depth + movement)
}
)mkpro", options);
  for (const std::string mode : {"rad", "grad", "deg"}) {
    const int change = mode == "rad" ? 1 : mode == "deg" ? -1 : 0;
    for (int depth = 0; depth <= 3; ++depth) {
      const int next = std::clamp(depth + change, 0, 3);
      require_rom_integer(double_clamp, {{"depth", depth}}, 10 * next + next - depth,
                          "clamp and retained delta in " + mode, mode);
    }
  }

  const CompileResult guarded_decrement = compile_source(R"mkpro(
program GuardedDecrement {
  state { value: counter 1..99 }
  if value > 1 { value-- }
  halt(value)
}
)mkpro", options);
  require(has_optimization(guarded_decrement, "residual-guarded-update"),
          "a bounded decrement should reuse the reversed comparison residual");
  for (int value = 1; value <= 4; ++value)
    require_rom_integer(guarded_decrement, {{"value", value}}, std::max(value - 1, 1),
                        "guarded decrement must not turn the lower bound into zero");

  const CompileResult indirect_decrement = compile_source(R"mkpro(
program IndirectDecrement {
  state { value: counter 1..4 }
  if value > 1 { value-- }
  halt(value)
}
)mkpro", options);
  require(!has_optimization(indirect_decrement, "residual-guarded-update"),
          "residual reuse must not displace a one-cell indirect update");
  require(has_optimization(indirect_decrement, "indirect-incdec-counter"),
          "a suitable counter should retain its cheaper indirect update");
  for (int value = 1; value <= 4; ++value)
    require_rom_integer(indirect_decrement, {{"value", value}}, std::max(value - 1, 1),
                        "guarded indirect decrement");

  for (const std::string comparison : {">", "<="}) {
    for (const int bound : {-2, 1, 3}) {
      const CompileResult residual = compile_source(
          "program ReversedResidual {\n  state { value: counter -99..99 }\n" +
          std::string("  if value ") + comparison + " " + std::to_string(bound) +
          " { value -= " + std::to_string(bound) + " }\n  halt(value)\n}\n", options);
      for (const int value : {-9, -3, -2, -1, 0, 1, 2, 3, 4, 9}) {
        const bool taken = comparison == ">" ? value > bound : value <= bound;
        require_rom_integer(residual, {{"value", value}}, taken ? value - bound : value,
                            "reversed residual " + comparison);
      }
    }
    const CompileResult unknown = compile_source(
        "program UnknownResidual {\n  state { value: packed }\n  if value " +
        comparison + " 1 { value-- }\n  halt(value)\n}\n", options);
    require(!has_optimization(unknown, "residual-guarded-update"),
            "unknown domains must retain the original arithmetic");
    for (const int value : {-1, 0, 1, 2, 9}) {
      const bool taken = comparison == ">" ? value > 1 : value <= 1;
      require_rom_integer(unknown, {{"value", value}}, taken ? value - 1 : value,
                          "unproved reversed residual");
    }
  }

  const CompileResult boolean_or = compile_source(R"mkpro(
program BooleanOr {
  state {
    flag: flag
    other: flag
    out: flag = 0
  }
  if flag == 1 { out = 1 }
  else { out = other }
  halt(out)
}
)mkpro", options);
  for (const int a : {0, 1}) {
    for (const int b : {0, 1})
      require_rom_integer(boolean_or, {{"flag", a}, {"other", b}},
                          a || b ? 1 : 0, "boolean OR truth table");
  }
}

} // namespace mkpro::tests
