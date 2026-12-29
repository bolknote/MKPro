#include "mkpro/compiler.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "control_flow_test_support.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <string>

namespace mkpro::tests {

namespace {

int clock_register_integer(emulator::MK61& calculator, const std::string& reg) {
  std::string value = calculator.read_register(reg);
  value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char ch) {
                return std::isspace(ch) != 0;
              }),
              value.end());
  std::replace(value.begin(), value.end(), ',', '.');
  return static_cast<int>(std::stod(value));
}

void require_clock_tick(const CompileResult& compiled, int initial_hour, int initial_minute,
                        int expected_hour, int expected_minute) {
  emulator::MK61 calculator({.angle_mode = "grad"});
  calculator.set_register("X", std::to_string(initial_hour));
  calculator.set_register("Y", std::to_string(initial_minute));
  require(compiled.setup_program.has_value(), "clock should have a startup program");
  control_flow::run_listing(calculator, compiled.setup_program->steps, "clock installer");
  control_flow::run_listing(calculator, compiled.steps, "clock initial display");
  require(calculator.display_text() == std::to_string(initial_hour * 100 + initial_minute) + ",",
          "clock shows the time as a compact integer");

  calculator.press("С/П");
  const emulator::RunResult tick = calculator.run_until_stable(20000, 5);
  require(tick.stopped, "clock should stop after one complete nested delay tick");
  require(clock_register_integer(calculator, compiled.registers.at("hour")) == expected_hour,
          "clock hour should advance according to the source-level rollover");
  require(clock_register_integer(calculator, compiled.registers.at("minute")) == expected_minute,
          "clock minute should advance according to the source-level rollover");
}

} // namespace

void emulator_clock_optimized_source_preserves_tick() {
  std::ifstream input("examples/clock.mkpro");
  require(static_cast<bool>(input), "clock source should be available from the repository root");
  const std::string source((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
  const CompileResult compiled = compile_source(source);
  require(compiled.implemented && compiled.diagnostics.empty(),
          "optimized clock source should compile without diagnostics");
  require(compiled.steps.size() <= 29U && compiled.setup_program &&
              compiled.setup_program->steps.size() <= 28U,
          "the two independent countdowns must compact the delivered tick and installer");

  CompileOptions options;
  options.disabled_optimization = "private-countdown-scheduling";
  const auto original = compile_source(source, options);
  require(original.implemented && original.diagnostics.empty() && original.setup_program &&
              original.steps.size() > compiled.steps.size() &&
              original.setup_program->steps.size() >= compiled.setup_program->steps.size(),
          "scheduling must save main cells against the same source with only that pass off");
  for (const auto* variant : {&original, &compiled}) {
    require_clock_tick(*variant, 9, 5, 9, 6);
    require_clock_tick(*variant, 12, 34, 12, 35);
    require_clock_tick(*variant, 23, 59, 0, 0);
  }
}

} // namespace mkpro::tests
