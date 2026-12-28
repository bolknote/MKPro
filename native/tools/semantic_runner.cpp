// Persistent test driver. Only the implementation under test lives here.
// The reference interpreter neither links to this executable nor sees the
// listing when deriving expected values and deciding when input is due.
#include "mkpro/compiler.hpp"
#include "mkpro/core/formal_address.hpp"
#include "mkpro/emulator/mk61.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::string run(const std::string& source, bool no_search,
                const std::vector<std::string>& keyboard, mkpro::CompileOptions opts) {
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
  // The stopped PC points past С/П. Retain the disposition of that
  // physical instruction, including branches into earlier terminal stops.
  std::vector<mkpro::StopDisposition> stops;
  for (const auto& item : compiled.items)
    if (item.kind != mkpro::MachineItemKind::Label)
      stops.push_back(item.stop_disposition);
  std::ostringstream result;
  result << "ok\t" << compiled.steps.size() << '\t'
         << (compiled.setup_program ? compiled.setup_program->steps.size() : 0U);
  for (const auto& token : keyboard) {
    resume();
    const int pc = calc.program_counter_value();
    // Indirect flow can leave the counter on a side branch (e.g. C4
    // executes physical cell 12). Project the *previous* formal address.
    const auto previous_site = [pc](int distance) {
      const int prior = (pc + 160 - distance) % 160;
      const int code = (prior / 10) * 16 + prior % 10;
      return static_cast<std::size_t>(mkpro::formal_address_info(code).actual);
    };
    // A typed error instruction stops *two* cells ahead, even when
    // the terminal opcode has no padding cell in the listing.
    const auto error_site = previous_site(2);
    const auto site = error_site < compiled.steps.size() && error_site < stops.size() &&
                              compiled.steps[error_site].opcode == 0x29 &&
                              stops[error_site] != mkpro::StopDisposition::Unknown &&
                              calc.display_text() == "ЕГГ0Г"
                          ? error_site
                          : previous_site(1);
    const auto stop = site < stops.size() ? stops[site] : mkpro::StopDisposition::Unknown;
    const char kind = stop == mkpro::StopDisposition::Terminal ? 'H'
                      : stop == mkpro::StopDisposition::Resumable ? 'P' : '?';
    result << '\t' << kind << ':' << calc.random_draws() << ':' << calc.display_text();
    if (token != "_")
      calc.input_number(token, true);
  }
  // Coverage is reported separately from the execution trace. No
  // optimizer decision participates in computing reference answers.
  std::set<std::string> coverage;
  for (const auto& opt : compiled.optimizations)
    coverage.insert(opt.name);
  for (const auto& step : compiled.steps) {
    switch (step.opcode) {
    case 0x0b: coverage.insert("@sign-key"); break;
    case 0x0e: coverage.insert("@lift"); break;
    case 0x22: coverage.insert("@square"); break;
    case 0x34: coverage.insert("@truncate"); break;
    case 0x35: coverage.insert("@fraction"); break;
    case 0x39: coverage.insert("@xor"); break;
    case 0x3b: coverage.insert("@draw"); break;
    case 0x52: coverage.insert("@return"); break;
    case 0x53: coverage.insert("@call"); break;
    }
  }
  result << "\tcoverage";
  for (const auto& feature : coverage)
    result << ',' << feature;
  return result.str();
}

} // namespace

int main(int argc, char** argv) {
  // One independent control per process. None of these settings changes
  // a regular trial or the pass/fail decision for the original source.
  mkpro::CompileOptions options;
  if (argc > 2)
    return 2;
  if (argc == 2) {
    const std::string flag = argv[1];
    if (flag == "--without-interprocedural")
      options.disable_interprocedural_opts = true;
    else if (flag == "--without-return-suffix")
      options.disable_return_suffix_gadget = true;
    else if (flag == "--without-return-stack")
      options.disable_return_stack_script = true;
    else if (flag == "--without-aggressive-layout")
      options.disable_aggressive_post_layout = true;
    else
      return 2;
  }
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
      reply = run(source, no_search, keyboard, options);
    } catch (const std::exception& e) {
      reply = "error\t" + std::string(e.what());
    }
    std::replace(reply.begin(), reply.end(), '\n', ' ');
    std::cout << reply << std::endl;
  }
}
