#pragma once

#include "mkpro/compiler.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <map>
#include <string>
#include <vector>

namespace mkpro::tests::control_flow {

inline CompileResult compile_probe(const std::string& source) {
  const auto result = compile_source(source);
  for (const auto& diagnostic : result.diagnostics)
    require(diagnostic.severity != DiagnosticSeverity::Error, diagnostic.message);
  require(result.implemented, "control flow probe must compile");
  return result;
}

inline void run_listing(emulator::MK61& calc, const std::vector<ResolvedStep>& steps,
                        const std::string& description) {
  std::vector<int> codes;
  for (const auto& step : steps)
    codes.push_back(step.opcode);
  require(calc.load_program(codes).diagnostics.empty(), description + " must fit in the MK-61");
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(2000, 6).stopped, description + " did not stop");
}

inline void check_display_text(const CompileResult& program,
                               const std::map<std::string, int>& inputs, const std::string& wanted,
                               const std::string& description) {
  emulator::MK61 calc;
  std::vector<int> codes;
  for (const auto& step : program.steps)
    codes.push_back(step.opcode);
  require(calc.load_program(codes).diagnostics.empty(), "probe must fit in the MK-61");
  for (const auto& preload : program.preloads)
    calc.set_register(preload.register_name, preload.value);
  for (const auto& [name, value] : inputs)
    calc.set_register(program.registers.at(name), std::to_string(value));
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(1000, 6).stopped, description + " did not stop");
  require(calc.display_text() == wanted,
          description + " expected " + wanted + " got " + calc.display_text());
}

inline void check_display(const CompileResult& program, const std::map<std::string, int>& inputs,
                          int expected, const std::string& description) {
  check_display_text(program, inputs, std::to_string(expected) + ",", description);
}

} // namespace mkpro::tests::control_flow
