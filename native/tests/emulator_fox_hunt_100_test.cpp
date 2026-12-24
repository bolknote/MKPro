#include "control_flow_test_support.hpp"
#include "test_support.hpp"

#include <fstream>
#include <iterator>
#include <string>

namespace mkpro::tests {

void emulator_fox_hunt_100_optimized_loop_returns_to_input() {
  std::ifstream input("examples/fox-hunt-100.mkpro");
  require(static_cast<bool>(input), "fox-hunt-100 source should be available");
  const std::string source((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
  for (const bool without_portfolio : {false, true}) {
    CompileOptions options;
    options.disable_candidate_search = without_portfolio;
    const auto compiled = compile_source(source, options);
    require(compiled.implemented && compiled.diagnostics.empty() && compiled.setup_program &&
                compiled.steps.size() <= 103,
            "both Fox Hunt variants must fit the original budget");

    emulator::MK61 calc({.angle_mode = "grad"});
    calc.press_sequence({"3", "В↑"});
    control_flow::run_listing(calc, compiled.setup_program->steps, "Fox Hunt setup");
    control_flow::run_listing(calc, compiled.steps, "Fox Hunt prompt");
    require(calc.display_text() == "0,", "a fresh hunt starts at the input prompt");
    const auto probe = [&](const std::string& cell, const std::string& expected) {
      calc.input_number(cell, true);
      calc.press("С/П");
      require(calc.run_until_stable(3000, 6).stopped && calc.display_text() == expected,
              "probe " + cell + " should display " + expected + " in a single turn");
    };
    // On the cold ROM the three draws place foxes at 13, 32 and 72.
    probe("12", "3,");
    probe("13", "-2,");
    probe("13", "0,");
    probe("32", "-1,");
    probe("72", "-8,");
  }
}

} // namespace mkpro::tests
