#include "mkpro/compiler.hpp"
#include "mkpro/core/emit/lowering_helpers.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace mkpro::tests {

namespace {

std::vector<int> step_opcodes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> codes;
  codes.reserve(steps.size());
  for (const ResolvedStep& step : steps)
    codes.push_back(step.opcode);
  return codes;
}

bool has_optimization(const CompileResult& result, const std::string& name) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                     [&](const OptimizationReport& report) { return report.name == name; });
}

bool has_error(const CompileResult& result) {
  return std::any_of(result.diagnostics.begin(), result.diagnostics.end(),
                     [](const Diagnostic& diagnostic) {
                       return diagnostic.severity == DiagnosticSeverity::Error;
                     });
}

double calculator_number(std::string value) {
  int exponent = 0;
  // display_text() trims the leading sign cell. A negative exponent can
  // therefore start before column 12 even when the value in X is padded.
  if (const auto sign = value.find('-', 1); sign != std::string::npos) {
    exponent = std::stoi(value.substr(sign));
    value.resize(sign);
  } else if (value.size() > 12U) {
    exponent = std::stoi(value.substr(12));
    value.resize(12);
  }
  value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char ch) {
                return std::isspace(ch) != 0;
              }),
              value.end());
  std::replace(value.begin(), value.end(), ',', '.');
  const double mantissa = std::stod(value);
  return mantissa * std::pow(10.0, exponent);
}

void input_signed_number(emulator::MK61& calc, std::string value) {
  const bool negative = !value.empty() && value.front() == '-';
  if (negative)
    value.erase(value.begin());
  calc.input_number(value, true);
  if (negative)
    calc.press("/-/");
}

enum class GridProbe { Single, Repeated, Next };

CompileResult compile_grid_norm_probe(int width, GridProbe probe = GridProbe::Single) {
  // A second normalization of the same coordinate folds away. Increment
  // the coordinate when testing shared code so both calls are necessary.
  const std::string argument = probe == GridProbe::Next ? "first + 1" : "first";
  const std::string calculation =
      probe == GridProbe::Single
          ? "result = grid_norm(raw, " + std::to_string(width) + ")"
          : "first = grid_norm(raw, " + std::to_string(width) + ")\n"
            "    result = grid_wrap(" + argument + ", " + std::to_string(width) + ")";
  const std::string source =
      "program GridNormProbe {\n"
      "  state {\n"
      "    raw: packed = 0\n"
      "    first: packed = 0\n"
      "    result: packed = 0\n"
      "  }\n"
      "  loop {\n"
      "    pause(0)\n"
      "    raw = entered()\n"
      "    " + calculation + "\n"
      "    halt(result)\n"
      "  }\n"
      "}\n";
  CompileOptions options;
  options.budget = 999;
  options.disable_candidate_search = true;
  return compile_source(source, options);
}

struct Observation {
  double x = 0;
  double visible = 0;
  double y = 0;
  double z = 0;
  double t = 0;
};

Observation run_grid_norm_probe(const CompileResult& result, const std::string& input) {
  emulator::MK61 calc;
  for (const PreloadReport& preload : result.preloads)
    calc.set_register(preload.register_name, preload.value);
  const emulator::ProgramLoadResult loaded = calc.load_program(step_opcodes(result.steps));
  require(loaded.diagnostics.empty(), "grid_norm probe should load without truncation");

  calc.press_sequence({"В/О", "С/П"});
  const emulator::RunResult prompt = calc.run_until_stable(400, 5);
  require(prompt.stopped, "grid_norm probe should stop for input");

  input_signed_number(calc, input);
  // The primitive consumes only X. Seed the rest of the data stack after
  // keyboard entry so the full inline/shared sequence has an explicit RPN
  // boundary contract: Y/Z survive, while a temporary stack lift gives the
  // MK-61's normal sticky-T result T <- old Z.
  calc.set_register("Y", "73");
  calc.set_register("Z", "82");
  calc.set_register("T", "91");
  calc.press("С/П");
  const emulator::RunResult output = calc.run_until_stable(1200, 6);
  require(output.stopped, "grid_norm probe should stop with its result");

  return Observation{
      .x = calculator_number(calc.read_register("X")),
      .visible = calculator_number(calc.display_text()),
      .y = calculator_number(calc.read_register("Y")),
      .z = calculator_number(calc.read_register("Z")),
      .t = calculator_number(calc.read_register("T")),
  };
}

void require_probe(const CompileResult& result, const std::string& input, int expected,
                   const std::string& context) {
  const Observation actual = run_grid_norm_probe(result, input);
  require(std::fabs(actual.x - expected) < 1e-9,
          context + " expected X=" + std::to_string(expected) +
              ", got " + std::to_string(actual.x));
  require(std::fabs(actual.visible - expected) < 1e-9,
          context + " should expose the result through the X2/display boundary, got " +
              std::to_string(actual.visible));
  require(actual.y == 73 && actual.z == 82 && actual.t == 82,
          context + " should preserve Y/Z and apply the documented sticky-T boundary, got " +
              std::to_string(actual.y) + "/" + std::to_string(actual.z) + "/" +
              std::to_string(actual.t));
}

} // namespace

void emulator_grid_norm_signed_modulo_matches_language_contract() {
  const CompileResult inline_width4 = compile_grid_norm_probe(4);
  require(inline_width4.implemented && !has_error(inline_width4),
          "single-use grid_norm probe should compile");
  require(has_optimization(inline_width4, "signed-grid-normalization-inline"),
          "single-use grid_norm should choose the inline form");
  require(!has_optimization(inline_width4, "signed-grid-normalization-helper"),
          "single-use grid_norm should not pay for a helper");

  CompileOptions one_eval_options;
  one_eval_options.budget = 999;
  one_eval_options.disable_candidate_search = true;
  const CompileResult one_eval = compile_source(R"mkpro(
program GridNormOneEvaluation {
  loop {
    halt(grid_norm(random(), 4))
  }
}
)mkpro", one_eval_options);
  require(one_eval.implemented && !has_error(one_eval),
          "grid_norm should accept a computed calculator value");
  require(std::count_if(one_eval.steps.begin(), one_eval.steps.end(),
                        [](const ResolvedStep& step) { return step.opcode == 0x3b; }) == 1,
          "grid_norm must evaluate a side-effecting argument exactly once");

  const CompileResult phased_input = compile_source(R"mkpro(
program GridNormPhasedInput {
  state {
    x: packed = 0
    y: packed = 0
  }
  loop {
    pause(0)
    x = entered()
    x = grid_norm(x)
    y = entered()
    y = grid_norm(y)
    halt(x * 10 + y)
  }
}
)mkpro", one_eval_options);
  require(phased_input.implemented && !has_error(phased_input),
          "interleaved entered/grid_norm syntax should still lower as ordinary code");
  require(phased_input.interaction_protocols.size() == 1U &&
              phased_input.interaction_protocols.front().phases.size() == 1U,
          "an X-mutating grid_norm between entered() stores must not be certified as a two-phase "
          "X PP Y C/P protocol; the second keyboard X would already be pending");

  const CompileResult repeated = compile_grid_norm_probe(4, GridProbe::Repeated);
  require(repeated.implemented && !has_error(repeated) &&
              step_opcodes(repeated.steps) == step_opcodes(inline_width4.steps),
          "normalizing the same coordinate twice should use the single-call listing");

  const CompileResult shared_width4 = compile_grid_norm_probe(4, GridProbe::Next);
  require(shared_width4.implemented && !has_error(shared_width4),
          "repeated width-4 grid_norm probe should compile");
  require(!inline_width4.registers.contains("__grid_norm_dividend") &&
              !shared_width4.registers.contains("__grid_norm_dividend"),
          "decimal normalization must not consume a scratch register");
  require(has_optimization(shared_width4, "signed-grid-normalization-helper"),
          "two width-4 calls should share one helper");
  const int shared_calls = static_cast<int>(std::count_if(
      shared_width4.steps.begin(), shared_width4.steps.end(), [](const ResolvedStep& step) {
        return step.opcode == 0x53 && step.comment == "grid_norm shared helper";
      }));
  require(shared_calls == 2, "the shared probe should contain exactly two helper calls, got " +
                                 std::to_string(shared_calls));
  require(std::count_if(shared_width4.steps.begin(), shared_width4.steps.end(),
                        [](const ResolvedStep& step) {
                          return step.comment == "grid_norm integer part";
                        }) == 1,
          "the shared probe should emit one normalization body");

  const std::vector<std::pair<std::string, int>> width4_cases = {
      {"-9", 3}, {"-5", 3}, {"-4", 4}, {"-3", 1}, {"-1", 3}, {"0", 4},
      {"1", 1},  {"3", 3},  {"4", 4},  {"5", 1},  {"9", 1},  {"1.9", 1},
      {"-5.9", 3},
  };
  for (const auto& [input, expected] : width4_cases) {
    require_probe(repeated, input, expected, "repeated normalization for " + input);
    require_probe(shared_width4, input, expected % 4 + 1, "next cell of width 4 for " + input);
  }

  const CompileResult finite_domain = compile_source(R"mkpro(
program FiniteGridNorm {
  state {
    raw: counter -3..8 = 0
    result: packed = 0
  }
  loop {
    pause(0)
    raw = entered(-3, 8)
    if raw == 8 {
      result = grid_norm(raw, 4)
    } else {
      result = grid_wrap(raw, 4)
    }
    halt(result)
  }
}
)mkpro",
                                                     one_eval_options);
  require(finite_domain.implemented && !has_error(finite_domain),
          "finite-domain grid_norm probe should compile");
  require(has_optimization(finite_domain, "finite-domain-grid-normalization"),
          "all bounded width-four calls should select the branchless exact-decimal body");
  require(std::count_if(finite_domain.steps.begin(), finite_domain.steps.end(),
                        [](const ResolvedStep& step) {
                          return step.comment == "grid_norm finite-domain shift";
                        }) == 1,
          "shared finite-domain calls should emit one branchless helper body");
  require(std::none_of(finite_domain.steps.begin(), finite_domain.steps.end(),
                       [](const ResolvedStep& step) {
                         return step.comment == "grid_norm integer part";
                       }),
          "the branchless finite-domain helper should omit truncation and sign branches");
  const CompileResult outside_finite_domain = compile_source(R"mkpro(
program OutsideFiniteGridNorm {
  state {
    raw: counter -4..8 = 0
    result: packed = 0
  }
  loop {
    pause(0)
    raw = entered(-4, 8)
    if raw == 8 {
      result = grid_norm(raw, 4)
    } else {
      result = grid_wrap(raw, 4)
    }
    halt(result)
  }
}
)mkpro",
                                                             one_eval_options);
  require(outside_finite_domain.implemented && !has_error(outside_finite_domain),
          "out-of-range grid_norm probe should compile through the universal body");
  require(!has_optimization(outside_finite_domain, "finite-domain-grid-normalization"),
          "one width-four call reaching -4 must reject the branchless body for every shared call");
  require(std::any_of(outside_finite_domain.steps.begin(), outside_finite_domain.steps.end(),
                      [](const ResolvedStep& step) {
                        return step.comment == "grid_norm integer part";
                      }),
          "the rejected finite-domain proof should retain the universal signed helper");
  for (const auto& [input, expected] :
       std::vector<std::pair<std::string, int>>{{"-3", 1}, {"-1", 3}, {"0", 4},
                                                {"1", 1},  {"4", 4},  {"8", 4}}) {
    const Observation finite = run_grid_norm_probe(finite_domain, input);
    const Observation universal = run_grid_norm_probe(outside_finite_domain, input);
    require(std::fabs(finite.x - expected) < 1e-9 &&
                std::fabs(finite.visible - expected) < 1e-9,
            "finite-domain grid_norm width 4 input " + input +
                " should produce " + std::to_string(expected));
    require(finite.x == universal.x && finite.visible == universal.visible &&
                finite.y == universal.y && finite.z == universal.z && finite.t == universal.t,
            "finite-domain grid_norm width 4 input " + input +
                " must preserve the universal body's X/X2/Y/Z/T observation");
  }
  const Observation outside_boundary = run_grid_norm_probe(outside_finite_domain, "-4");
  require(outside_boundary.x == 4 && outside_boundary.visible == 4,
          "universal grid_norm width 4 boundary input -4 should produce 4");

  for (const int n : {9999997, 9999999, 10000001, 99999999, -9999997, -9999999, -99999999}) {
    const int expected = n % 4 > 0 ? n % 4 : n % 4 + 4;
    require_probe(inline_width4, std::to_string(n), expected, "large inline grid_norm");
    require_probe(shared_width4, std::to_string(n), expected % 4 + 1, "large shared grid_wrap");
  }
  for (const int width : {1, 2, 5, 10, 20, 25, 50, 100}) {
    const auto probe = compile_grid_norm_probe(width);
    require(probe.implemented && !has_error(probe), "decimal normalization should compile");
    for (const int n : {99999999, -99999999, -100, 0, 100}) {
      const int expected = n % width > 0 ? n % width : n % width + width;
      require_probe(probe, std::to_string(n), expected, "decimal normalization width " +
                    std::to_string(width) + " input " + std::to_string(n));
    }
  }
  // An explicit calculator formula must retain its own rounding. Inlining
  // it must neither allocate the parameter nor turn it into integer modulo.
  const auto rounded = compile_source(R"mkpro(
program Rounded {
  state { raw: packed = 0 }
  fn wrap(v) { return (frac(frac(int(v) / 4) - 1) + 1) * 4 }
  pause(0)
  raw = entered()
  halt(wrap(raw))
}
)mkpro", one_eval_options);
  require(rounded.implemented && !has_error(rounded) && !rounded.registers.contains("v"),
          "rounded formula should be inlined before register allocation");
  const Observation rounded_positive = run_grid_norm_probe(rounded, "9999999");
  const Observation rounded_next = run_grid_norm_probe(rounded, "9999997");
  const Observation rounded_negative = run_grid_norm_probe(rounded, "-9999999");
  const Observation rounded_negative_next = run_grid_norm_probe(rounded, "-9999997");
  require(std::fabs(rounded_positive.x - 2.8) < 1e-9 &&
              std::fabs(rounded_next.x - 0.8) < 1e-9 &&
              std::fabs(rounded_negative.x - 1.2) < 1e-9 &&
              std::fabs(rounded_negative_next.x - 3.2) < 1e-9,
          "large width-4 inputs should expose the hardware's fractional rounded remainders, got " +
              std::to_string(rounded_positive.x) + "/" + std::to_string(rounded_next.x) + "/" +
              std::to_string(rounded_negative.x) + "/" +
              std::to_string(rounded_negative_next.x));

  const auto mixed = compile_source(R"mkpro(
program Mixed {
  state { raw: packed = 9999997 }
  fn wrap(v) { return (frac(frac(int(v) / 4) - 1) + 1) * 4 }
  fn id(x) { return x }
  pause(id(wrap(raw)))
  pause(grid_norm(raw))
  pause(wrap(raw))
  halt(grid_wrap(raw))
}
)mkpro", one_eval_options);
  require(mixed.implemented && !has_error(mixed) && !mixed.registers.contains("v"),
          "two different normalization bodies should share neither storage nor rounding");
  emulator::MK61 mixed_calc;
  for (const auto& preload : mixed.preloads)
    mixed_calc.set_register(preload.register_name, preload.value);
  require(mixed_calc.load_program(step_opcodes(mixed.steps)).diagnostics.empty(),
          "both shared bodies should fit");
  mixed_calc.press("В/О");
  for (double expected : {0.8, 1., 0.8, 1.}) {
    mixed_calc.press("С/П");
    require(mixed_calc.run_until_stable(400, 5).stopped, "mixed probe should stop");
    const auto display = mixed_calc.display_text();
    require(std::abs(calculator_number(display) - expected) < 1e-9 &&
                std::abs(calculator_number(mixed_calc.read_register("X")) - expected) < 1e-9,
            "expected " + std::to_string(expected) + " from mixed probe, got " + display);
  }

  const CompileResult shared_width3 = compile_grid_norm_probe(3, GridProbe::Next);
  require(shared_width3.implemented && !has_error(shared_width3),
          "repeated width-3 grid_norm probe should compile");
  const CompileResult inline_width3 = compile_grid_norm_probe(3);
  require(inline_width3.implemented && !has_error(inline_width3),
          "single width-3 grid_norm probe should compile");
  require_probe(inline_width3, "-4", 2, "inline grid_norm width 3 input -4");
  for (const auto& [input, expected] :
       std::vector<std::pair<std::string, int>>{{"-4", 2}, {"-3", 3}, {"-1", 2},
                                                {"0", 3},  {"4", 1},  {"7.9", 1}}) {
    require_probe(shared_width3, input, expected % 3 + 1, "next cell of width 3 for " + input);
  }

  const CompileResult shared_width5 = compile_grid_norm_probe(5, GridProbe::Next);
  require(shared_width5.implemented && !has_error(shared_width5),
          "repeated width-5 grid_norm probe should compile");
  for (const auto& [input, expected] :
       std::vector<std::pair<std::string, int>>{{"-11", 4}, {"-5", 5}, {"-1", 4},
                                                {"0", 5},   {"6", 1},  {"11.9", 1}}) {
    require_probe(shared_width5, input, expected % 5 + 1, "next cell of width 5 for " + input);
  }

  const std::string fallback = expression_to_json(core::emit::grid_norm_expression(
      Expression{.kind = "identifier", .name = "value"}, 4));
  require(fallback.find("\"callee\":\"max\"") == std::string::npos,
          "grid_norm AST fallback must not use the MK-61 zero-is-greatest K max opcode");

  CompileOptions options;
  options.budget = 999;
  options.disable_candidate_search = true;
  const CompileResult dynamic_width = compile_source(R"mkpro(
program DynamicWidth {
  state {
    value: packed = 1
    width: packed = 4
  }
  loop {
    halt(grid_norm(value, width))
  }
}
)mkpro", options);
  require(has_error(dynamic_width), "grid_norm should reject a runtime-varying width");
}

void grid_norm_unary_wrapper_uses_generic_x_entry_and_forwarding() {
  CompileOptions options;
  options.analysis = true;
  options.budget = 999;
  options.disable_candidate_search = true;

  const CompileResult forwarded = compile_source(R"mkpro(
program OpaqueGridWrapper {
  state {
    seed: packed = 1
    line: packed = 0
    total: packed = 0
  }

  loop {
    normalize(seed)
    total += line
    normalize(seed)
    total += line
    total += grid_norm(seed)
    total += grid_norm(seed)
    halt(total)
  }

  fn normalize(value) {
    line = grid_norm(value)
  }
}
)mkpro",
                                                 options);
  require(forwarded.implemented && !has_error(forwarded),
          "generic unary grid wrapper fixture should compile");
  require(forwarded.registers.find("value") == forwarded.registers.end() &&
              forwarded.registers.find("line") == forwarded.registers.end(),
          "grid wrapper parameter and stack-only result should not allocate registers");
  require(has_optimization(forwarded, "x-param-proc-entry"),
          "grid wrapper should consume its one argument from current X");
  require(has_optimization(forwarded, "jump-thread"),
          "direct calls should bypass a procedure that only tail-forwards to grid_norm");
  require(has_optimization(forwarded, "dead-proc-elimination"),
          "the unreferenced forwarding wrapper should be removed after call threading");
  require(std::none_of(forwarded.items.begin(), forwarded.items.end(),
                       [](const MachineItem& item) {
                         if (item.kind == MachineItemKind::Label && item.name == "__fn_normalize")
                           return true;
                         const auto* target = std::get_if<std::string>(&item.target);
                         return target != nullptr && *target == "__fn_normalize";
                       }),
          "the final artifact should contain neither the wrapper nor an incoming edge to it");

  const CompileResult parked_y = compile_source(R"mkpro(
program OpaqueLedgerNormalizerAccumulator {
  state {
    ledger_a: packed = 12345.6
    ledger_b: packed = 23456.7
    ledger_c: packed = 34567.8
    ledger_d: packed = 45678.9
    column: packed = 2
    normalized_column: packed = 0
    checksum: packed = 0
  }

  loop {
    checksum = packed_score(ledger_a, column, 0.41200076) + packed_score(ledger_b, column, 0.41200076)
    canonicalize(column)
    checksum += packed_score(ledger_c, normalized_column, 0.41200076)
    canonicalize(column)
    checksum += packed_score(ledger_d, normalized_column, 0.41200076)
    halt(checksum)
  }

  fn canonicalize(value) {
    normalized_column = grid_norm(value)
  }
}
)mkpro",
                                                options);
  require(parked_y.implemented && !has_error(parked_y),
          "grid wrapper should compile while an accumulator is parked in caller Y");
  require(parked_y.registers.find("normalized_column") == parked_y.registers.end(),
          "the proved Y-preserving wrapper should keep its result stack-only");
  require(std::count_if(parked_y.optimizations.begin(), parked_y.optimizations.end(),
                        [](const OptimizationReport& report) {
                          return report.name == "x-param-packed-score-line-stack-accumulate";
                        }) == 2,
          "both ledger wrapper calls should preserve the packed-score accumulator parked in Y");

  const std::string identity_wrapper = R"mkpro(
program OpaqueUnaryCall {
  state {
    seed: packed = 2
    out: packed = 0
  }

  loop {
    wrapper(seed)
    wrapper(seed)
    wrapper(seed)
    wrapper(seed)
    halt(out)
  }

  fn identity(inner) {
    return inner
  }

  fn wrapper(argument) {
    out = identity(argument)
  }
}
)mkpro";
  const auto inlined = compile_source(identity_wrapper, options);
  require(inlined.implemented && !has_error(inlined) &&
              has_optimization(inlined, "scalar-return-inline") &&
              !inlined.registers.contains("inner") && !inlined.registers.contains("argument"),
          "inlining identity should expose a plain copy before parameter allocation");
  emulator::MK61 calc;
  for (const auto& preload : inlined.preloads)
    calc.set_register(preload.register_name, preload.value);
  require(calc.load_program(step_opcodes(inlined.steps)).diagnostics.empty(),
          "the identity wrapper should load");
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(400, 5).stopped && calculator_number(calc.display_text()) == 2,
          "the inlined wrapper must still pass its argument unchanged");

  // Keep the original negative control with the user call still present.
  options.disable_interprocedural_opts = true;
  const auto unrelated_call = compile_source(identity_wrapper, options);
  require(unrelated_call.implemented && !has_error(unrelated_call),
          "unrelated one-argument user-call wrapper should compile normally");
  require(unrelated_call.registers.find("argument") != unrelated_call.registers.end(),
          "only typed grid_norm/grid_wrap calls may use the grid wrapper X-entry lowering");
}

} // namespace mkpro::tests
