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

inline void check_display(const CompileResult& program, const std::map<std::string, int>& inputs,
                          int expected, const std::string& description) {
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
  const auto wanted = std::to_string(expected) + ",";
  require(calc.display_text() == wanted,
          description + " expected " + wanted + " got " + calc.display_text());
}

} // namespace mkpro::tests::control_flow
