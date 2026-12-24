#include "control_flow_test_support.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace mkpro::tests {
namespace {

bool applied(const CompileResult& program, const std::string& name) {
  return std::any_of(program.optimizations.begin(), program.optimizations.end(),
                     [&](const auto& entry) { return entry.name == name; });
}

std::string change(std::string source, const std::string& from, const std::string& to) {
  source.replace(source.find(from), from.size(), to);
  return source;
}

CompileResult lower(const std::string& source) {
  CompileOptions options;
  options.analysis = true;
  options.budget = 999999;
  options.disable_candidate_search = true;
  auto result = compile_source(source, options);
  require(result.implemented && result.diagnostics.empty(), "finite-domain fixture must compile");
  return result;
}

void execute(const CompileResult& program, const std::string& expected) {
  emulator::MK61 calc;
  if (program.setup_program)
    control_flow::run_listing(calc, program.setup_program->steps, "finite-domain setup");
  else
    for (const auto& preload : program.preloads)
      calc.set_register(preload.register_name, preload.value);
  std::vector<int> bytes;
  for (const auto& step : program.steps)
    bytes.push_back(step.opcode);
  require(bytes.size() <= 105 && calc.load_program(bytes).diagnostics.empty(),
          "finite-domain fixture must fit an ordinary MK-61");
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(30000, 8).stopped && calc.display_text() == expected,
          "expected " + expected + ", got " + calc.display_text());
}

void test_return_tables() {
  const std::string source = R"mkpro(
program Samples {
  state {
    cursor: counter 1..5 = 1
    sample: packed = 0
    total: packed = 0
  }
  loop {
    sample = price(cursor)
    total = total * 10 + sample + 47
    cursor += 1
    if cursor > 4 { halt(total) }
  }
  fn price(k) {
    if k == 3 { return -40 }
    if 4 == k { return -47 }
    if k < 2 { return -43 }
    return -46
  }
}
)mkpro";
  const auto compact = lower(source);
  require(applied(compact, "finite-return-table"), "map nonzero-based domains, even out of order");
  execute(compact, "4170,");
  const auto wide = lower(change(source, "return -40", "return 905"));
  require(!applied(wide, "finite-return-table"), "a twelve-digit table would round");
  const auto fractional = lower(change(source, "counter 1..5 = 1", "packed = 1.5"));
  require(!applied(fractional, "finite-return-table"), "an interval alone does not prove integrality");
  const auto side_effect = lower(change(source, "return -46", "total += 1\n    return -46"));
  require(!applied(side_effect, "finite-return-table"), "never drop a write on the default path");
  execute(side_effect, "5170,");
}

void test_display_domains() {
  const std::string source = R"mkpro(
program Banner {
  state {
    tick: counter -3..45 = 9
    pos: counter 0..12 = 0
    sample: packed = 0.125
  }
  loop {
    preview(frame("--------", tick, at(pos, "E")))
    tick -= 1
    if tick <= 0 { halt(7) }
    sample = random(0, 3, sample)
    pos += 1 + int(sample)
    if pos > 8 { pos = 0 }
  }
}
)mkpro";
  const auto clipped = [](const CompileResult& program) {
    return std::any_of(program.steps.begin(), program.steps.end(),
                       [](const auto& step) { return step.comment == "frame position bound"; });
  };
  const auto display = lower(source);
  require(applied(display, "running-frame-position-forwarding") &&
              applied(display, "running-frame-order-domain") && !clipped(display),
          "use the bounds at the display, not during the overshooting update");
  execute(display, "7,");
  require(clipped(lower(change(source, "pos > 8", "pos > 9"))),
          "keep the guard when a ninth position can reach the display");
  const auto negative = lower(change(source, "tick <= 0", "tick <= -3"));
  require(std::any_of(negative.steps.begin(), negative.steps.end(),
                      [](const auto& step) { return step.comment == "negative frame order"; }),
          "an admitted negative order must still trap");
}

void test_exact_cancellation() {
  for (int n : {1, 7, 30, 99999999}) {
    for (int sign : {1, -1}) {
      emulator::MK61 calc;
      const std::vector<int> probe{0x61, 0x62, 0x10, 0x59, 8, 1, 0x50, 0x54, 2, 0x50};
      require(calc.load_program(probe).diagnostics.empty(), "cancellation probe must load");
      calc.set_register("1", std::to_string(n * sign));
      calc.set_register("2", std::to_string(-n * sign));
      calc.press_sequence({"В/О", "С/П"});
      require(calc.run_until_stable(500, 6).stopped && calc.display_text() == "1,",
              "exact cancellation must take the nonnegative sign edge");
    }
  }
}

} // namespace

void emulator_finite_return_tables() {
  test_exact_cancellation();
  test_return_tables();
  test_display_domains();
}

} // namespace mkpro::tests
