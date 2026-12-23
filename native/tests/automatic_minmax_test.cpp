#include "mkpro/compiler.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace mkpro::tests {
namespace {

CompileResult lower(const std::string& expr, const std::string& left, const std::string& right) {
  CompileOptions options;
  options.disable_candidate_search = true;
  const auto result = compile_source(
      "program Select {\n  state {\n    a: " + left + "\n    b: " + right +
      "\n  }\n  halt(" + expr + ")\n}\n", options);
  require(result.implemented && result.diagnostics.empty(), expr + " must compile cleanly");
  return result;
}

std::vector<int> codes(const CompileResult& result) {
  std::vector<int> opcodes;
  for (const auto& step : result.steps)
    opcodes.push_back(step.opcode);
  return opcodes;
}

bool uses(const CompileResult& result, const std::string& name) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                     [&](const OptimizationReport& opt) { return opt.name == name; });
}

} // namespace

void automatic_minmax_lowering() {
  const auto check = [](const std::string& name, const std::string& a, const std::string& b,
                        bool equivalent) {
    const auto math = lower(name + "(a, b)", a, b);
    const auto hardware = lower(name + "0(a, b)", a, b);
    const std::string message = name + " with " + a + " and " + b;
    require(uses(math, "range-proven-minmax") == equivalent, message + " range proof");
    require((codes(math) == codes(hardware)) == equivalent, message + " choice of codes");
  };
  for (const std::string name : {"min", "max"}) {
    // For ordered ranges the selected value is known even if the endpoints
    // touch. A single recall is cheaper than loading both for К max.
    const auto ordered = [&](const std::string& a, const std::string& b, bool a_first) {
      const auto math = codes(lower(name + "(a, b)", a, b));
      const auto expected = lower((name == "min") == a_first ? "a" : "b", a, b);
      require(math.size() == 2 && math == codes(expected), name + " selects a known operand");
    };
    ordered("counter -9..-1", "counter 1..7", true);
    ordered("counter 0..9", "counter -9..-1", false);
    ordered("counter 1..7", "flag", false);
    check(name, "counter 1..9", "counter 2..8", true);
    check(name, "packed", "packed", false);
    check(name, "counter -9..0", "counter -7..0", name == "max");
    check(name, "counter 0..9", "counter 0..7", name == "min");
    check(name, "counter -2..9", "counter -9..-1", name == "max");
    check(name, "counter 0..7", "flag", name == "min");
    const auto draw = codes(lower(name + "(random(), 5)", "packed", "packed"));
    require(std::count(draw.begin(), draw.end(), 0x3b) == 1, name + " evaluates random once");
  }
  const auto clamp = [](const std::string& expr, const std::string& type) {
    return uses(lower("min(max(" + expr + ", 1), 7)", type, "packed"),
                "one-step-integer-clamp");
  };
  require(clamp("a + sign(b)", "counter 1..7") && clamp("a", "counter 0..8"),
          "integer inputs in 0..8 can use the one-step clamp");
  require(!clamp("a + 2", "counter 1..7") && !clamp("a - 2", "counter 1..7") &&
              !clamp("a", "packed") && !clamp("a + 0.5", "counter 0..7"),
          "unbounded, fractional or larger moves need the general clamp");

  for (const std::string type : {"counter 1..9", "counter 0..9"}) {
    const auto result = compile_source(
        "program Best {\n  state {\n    a: " + type + "\n    b: " + type +
        "\n  }\n  b = max(a, b)\n  if a == b { halt(1) }\n  halt(2)\n}");
    require(result.implemented && result.diagnostics.empty(), "maximum update must compile");
    require(uses(result, "max-assign-equality-branch") == (type == "counter 1..9"),
            "fusing max and an equality test requires the same zero proof");
  }
}

} // namespace mkpro::tests
