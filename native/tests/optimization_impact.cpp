#include "example_input_contract.hpp"
#include "mkpro/core/optimization_controls.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using mkpro::CompileOptions;
using mkpro::CompileResult;
namespace fs = std::filesystem;

void require(bool ok, const std::string& reason) {
  if (!ok) throw std::runtime_error(reason);
}

std::string read_source(const fs::path& path) {
  std::ifstream in(path);
  if (!in) throw std::runtime_error("Cannot open " + path.string());
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The CLI can emit a complete listing with notes about rejected alternatives
// or warnings. A diagnostic is fatal only at error severity, on either side.
std::string measurement_failure(const CompileResult& result) {
  for (const auto& diagnostic : result.diagnostics) {
    if (diagnostic.severity == mkpro::DiagnosticSeverity::Error)
      return "error[" + diagnostic.code + "]: " + diagnostic.message;
  }
  if (!result.implemented || result.steps.empty()) return "no executable listing";
  return {};
}

int setup_size(const CompileResult& r) {
  return r.setup_program ? static_cast<int>(r.setup_program->steps.size()) : 0;
}

const mkpro::OptimizationDecision& arithmetic(const CompileResult& result) {
  for (const auto& step : result.optimization_decisions)
    if (step.name == "finite-domain-arithmetic") return step;
  throw std::runtime_error("Missing arithmetic decision");
}

// Cross-check checkpoint replay against fresh compilations. Exercise both
// early and late switches, and the same arithmetic on a renamed input.
void check_replay() {
  auto source = read_source("examples/minesweeper-9x7.mkpro");
  const auto declaration = source.find("program ");
  require(declaration != std::string::npos, "Missing program declaration");
  source.insert(declaration + 8U, "Renamed");
  CompileOptions options;
  options.analysis = true;
  options.output = mkpro::OutputFormat::Json;
  const auto original = mkpro::compile_source(source, options);
  {
    auto sample = original;
    sample.diagnostics = {{mkpro::DiagnosticSeverity::Note, "skipped", "Alternative not used"},
                          {mkpro::DiagnosticSeverity::Warning, "warning", "Check user input"}};
    require(measurement_failure(sample).empty(), "Notes and warnings must allow comparison");
    sample.diagnostics.push_back({mkpro::DiagnosticSeverity::Error, "setup", "Out of space"});
    require(measurement_failure(sample) == "error[setup]: Out of space",
            "A later error must reject even a populated listing");
    sample.diagnostics.clear();
    sample.implemented = false;
    require(!measurement_failure(sample).empty(), "A partial compilation is not a control");
    sample.implemented = true;
    sample.steps.clear();
    require(!measurement_failure(sample).empty(), "An absent listing is not a zero-cell control");
  }
  const auto& decision = arithmetic(original);
  require(original.implemented && decision.status == "selected" &&
              decision.before > decision.after && decision.after == original.steps.size() &&
              decision.setup_before == decision.setup_after && decision.alternatives > 0 &&
              decision.limit && decision.work <= *decision.limit && !decision.exhausted,
          "The search report must describe an actual linked saving");
  std::size_t visits = 0;
  bool saw_off = false;
  mkpro::compare_optimization_variants(source, options,
      [&](std::string_view name, const CompileResult& enabled, const CompileResult& control) {
        ++visits;
        require(enabled.hex == original.hex && enabled.setup_hex == original.setup_hex,
                "A trial mutated the incumbent");
        if (name != "finite-domain-arithmetic" && name != "sign-projection" &&
            name != "private-countdown-scheduling" && name != "stack-t-broadcast") return;
        auto off = options;
        off.disabled_optimization = name;
        const auto fresh = mkpro::compile_source(source, off);
        require(control.implemented && fresh.implemented && fresh.hex == control.hex &&
                    fresh.setup_hex == control.setup_hex && fresh.preloads == control.preloads,
                "Checkpoint and full compilation differ: " + std::string(name));
        if (name != "finite-domain-arithmetic") return;
        saw_off = true;
        require(arithmetic(control).status == "disabled" &&
                    control.steps.size() == decision.before && control.setup_hex == original.setup_hex,
                "Switch must produce exactly the unmodified linked arithmetic input");
        auto limited = options;
        limited.finite_domain_work_limit = 0;
        const auto stopped = mkpro::compile_source(source, limited);
        const auto& cap = arithmetic(stopped);
        require(cap.status == "exhausted" && cap.exhausted && cap.limit == 0 &&
                    cap.work == 0 && cap.before == cap.after && !cap.reason.empty() &&
                    stopped.implemented && stopped.hex == control.hex &&
                    stopped.setup_hex == control.setup_hex && stopped.preloads == control.preloads,
                "Exhaustion must reproduce the complete control image");
      });
  require(saw_off && visits == mkpro::optimization_switches.size(), "Missing comparison");
}

void measure(const fs::path& path, const CompileOptions& base) {
  const auto source = read_source(path);
  const auto options = mkpro::tests::example_options(path, base);
  const auto sample = path.stem().string();
  mkpro::compare_optimization_variants(source, options,
      [&](std::string_view name, const CompileResult& enabled, const CompileResult& off) {
        if (const auto failure = measurement_failure(enabled); !failure.empty())
          throw std::runtime_error(sample + ": baseline: " + failure);
        const auto cells = static_cast<int>(enabled.steps.size());
        const auto setup = setup_size(enabled);
        const bool terminal_word = std::any_of(enabled.items.begin(), enabled.items.end(),
            [](const auto& item) {
              return item.kind == mkpro::MachineItemKind::Op && !item.raw &&
                     item.opcode == 0x5f && item.stop_disposition == mkpro::StopDisposition::Terminal;
            });
        std::cout << sample << '\t' << name << '\t' << cells << '\t' << setup << '\t'
                  << enabled.manual_startup_sequence.has_value() << '\t' << terminal_word;
        if (!measurement_failure(off).empty()) {
          std::cout << "\tNA\tNA\tNA\tNA\tNA\tno-control\n";
          return;
        }
        const auto other = static_cast<int>(off.steps.size());
        std::cout << '\t' << other << '\t' << setup_size(off) << '\t'
                  << off.manual_startup_sequence.has_value() << '\t' << other - cells << '\t'
                  << setup_size(off) - setup << '\t'
                  << (off.hex == enabled.hex && off.setup_hex == enabled.setup_hex
                          ? "same-code" : "different-code") << '\n';
      });
  std::cout.flush();
}

} // namespace

int main(int argc, char** argv) {
  try {
    if (argc == 2 && std::string_view(argv[1]) == "--check") {
      check_replay();
      return 0;
    }
    CompileOptions options;
    options.analysis = true;
    options.output = mkpro::OutputFormat::Json;
    std::vector<fs::path> paths;
    for (int i = 1; i < argc; ++i) {
      const std::string_view arg(argv[i]);
      if (arg == "--allow-ms") options.allow_ms = true;
      else if (arg == "--return-stack-script") options.return_stack_script = true;
      else if (arg.ends_with(".mkpro")) paths.emplace_back(argv[i]);
      else throw std::runtime_error("Unknown argument: " + std::string(arg));
    }
    if (paths.empty()) {
      for (const auto& entry : fs::directory_iterator("examples"))
        if (entry.is_regular_file() && entry.path().extension() == ".mkpro")
          paths.push_back(entry.path());
    }
    require(!paths.empty(), "No examples found");
    std::sort(paths.begin(), paths.end());
    std::cout << "example\tdisabled\tmain\tsetup\tstartup\tterminal5f\toff_main\toff_setup"
                 "\toff_startup\tsaved\tsetup_saved\tstatus\n";
    for (const auto& path : paths) measure(path, options);
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
