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

void require_scripted_saving(const CompileResult& optimized, const CompileResult& control) {
  for (const auto* image : {&optimized, &control}) {
    require(image->implemented && !image->manual_startup_sequence &&
                std::none_of(image->diagnostics.begin(), image->diagnostics.end(),
                             [](const auto& d) { return d.severity == DiagnosticSeverity::Error; }),
            "both scripted layouts must compile with the normal entry contract");
    require(std::any_of(image->diagnostics.begin(), image->diagnostics.end(), [](const auto& d) {
              return d.severity == DiagnosticSeverity::Note && d.code.starts_with("return-stack-");
            }), "the return-stack search must run and keep its notes on both layouts");
  }
  const auto& decisions = optimized.optimization_decisions;
  require(std::any_of(decisions.begin(), decisions.end(), [&](const auto& d) {
            return d.name == "private-countdown-scheduling" && d.status == "selected" &&
                   d.before == control.steps.size() && d.after == optimized.steps.size() &&
                   d.after < d.before && d.setup_after <= d.setup_before;
          }), "analysis notes must not disqualify a smaller countdown layout");
}

void require_single_countdown() {
  // A single independent counter, no clock, nested delays or installer.
  const std::string source = R"mkpro(program Batch {
  state {
    left: counter 0..6 = 6
    total: counter 0..42 = 0
  }
  loop {
    left = 6
    while left {
      left--
      total++
    }
    halt(total)
  }
})mkpro";
  CompileOptions options;
  options.analysis = true;
  options.return_stack_script = true;
  const auto optimized = compile_source(source, options);
  options.disabled_optimization = "private-countdown-scheduling";
  const auto control = compile_source(source, options);
  require_scripted_saving(optimized, control);
  for (const auto* image : {&optimized, &control}) {
    emulator::MK61 calculator;
    for (const auto& preload : image->preloads)
      calculator.set_register(preload.register_name, preload.value);
    control_flow::run_listing(calculator, image->steps, "single countdown");
    require(calculator.display_text() == "6,", "the loop body must execute exactly six times");
  }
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
  options.analysis = true;
  options.return_stack_script = true;
  const auto scripted_control = compile_source(source, options);
  options.disabled_optimization.clear();
  const auto scripted = compile_source(source, options);
  require_scripted_saving(scripted, scripted_control);
  require(scripted.setup_program && scripted.steps.size() <= compiled.steps.size() &&
              scripted.setup_program->steps.size() <= compiled.setup_program->steps.size(),
          "requesting return-stack analysis must not inflate the main listing or installer");
  for (const auto* variant : {&original, &compiled, &scripted_control, &scripted}) {
    require_clock_tick(*variant, 9, 5, 9, 6);
    require_clock_tick(*variant, 12, 34, 12, 35);
    require_clock_tick(*variant, 23, 59, 0, 0);
  }
  require_single_countdown();
}

} // namespace mkpro::tests
