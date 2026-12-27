// Persistent test driver. Only the implementation under test lives here.
// The reference interpreter neither links to this executable nor sees the
// listing when deriving expected values and deciding when input is due.
#include "mkpro/compiler.hpp"
#include "mkpro/emulator/mk61.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::string run(const std::string& source, bool no_search,
                const std::vector<std::string>& keyboard) {
  mkpro::CompileOptions opts;
  opts.strict = true;
  opts.disable_candidate_search = no_search;
  const auto compiled = mkpro::compile_source(source, opts);
  if (!compiled.implemented) {
    for (const auto& diagnostic : compiled.diagnostics)
      if (diagnostic.severity == mkpro::DiagnosticSeverity::Error)
        return "error\t" + diagnostic.code + " " + diagnostic.message;
    return "error\tunimplemented";
  }

  mkpro::emulator::MK61 calc({.angle_mode = "grad"});
  const auto load = [&](const auto& steps) {
    std::vector<int> code;
    for (const auto& step : steps)
      code.push_back(step.opcode);
    if (!calc.load_program(code).diagnostics.empty())
      throw std::runtime_error("program load");
    calc.press("В/О");
  };
  const auto resume = [&]() {
    calc.press("С/П");
    if (!calc.run_until_stable(2000, 6).stopped)
      throw std::runtime_error("no stop within frame limit");
  };
  if (compiled.setup_program) {
    load(compiled.setup_program->steps);
    resume();
  } else {
    for (const auto& preload : compiled.preloads)
      calc.set_register(preload.register_name, preload.value);
  }
  load(compiled.steps);
  std::ostringstream result;
  result << "ok\t" << compiled.steps.size() << '\t'
         << (compiled.setup_program ? compiled.setup_program->steps.size() : 0U);
  for (const auto& token : keyboard) {
    resume();
    result << '\t' << calc.display_text();
    if (token != "_")
      calc.input_number(token, true);
  }
  return result.str();
}

} // namespace

int main() {
  std::ios::sync_with_stdio(false);
  std::string header;
  // Each header gives a source line count, the search mode and one input
  // (or "_" to resume unchanged) per observable stop.
  while (std::getline(std::cin, header)) {
    std::istringstream meta(header);
    int lines = 0;
    bool no_search = false;
    if (!(meta >> lines >> no_search) || lines <= 0 || lines > 10000)
      return 2;
    std::vector<std::string> keyboard;
    std::string part;
    while (meta >> part)
      keyboard.push_back(part);
    std::string source;
    for (int i = 0; i < lines; ++i) {
      if (!std::getline(std::cin, part))
        return 2;
      source += part + "\n";
    }
    std::string reply;
    try {
      reply = run(source, no_search, keyboard);
    } catch (const std::exception& e) {
      reply = "error\t" + std::string(e.what());
    }
    std::replace(reply.begin(), reply.end(), '\n', ' ');
    std::cout << reply << std::endl;
  }
}
