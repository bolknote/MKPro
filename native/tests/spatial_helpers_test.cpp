#include "mkpro/compiler.hpp"

#include "control_flow_test_support.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <string_view>

namespace mkpro::tests {

namespace {

bool has_optimization(const CompileResult& result, std::string_view name) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                     [name](const OptimizationReport& item) { return item.name == name; });
}

void require_clean_compile(const CompileResult& result, const std::string& name) {
  require(result.implemented, name + " should compile");
  for (const Diagnostic& diagnostic : result.diagnostics) {
    require(diagnostic.severity != DiagnosticSeverity::Error,
            name + " should not report errors: " + diagnostic.message);
  }
}

} // namespace

void spatial_helpers_match_typescript_contract() {
  CompileOptions options;
  options.analysis = true;
  options.budget = 999;
  options.disable_candidate_search = true;

  const CompileResult spatial_sum = compile_source(R"mkpro(
program SpatialSumLoopHelperReports {
  board field(0..9, 0..9)

  state {
    cell: coord(field)
    marks: cells(field) = 0
    answer: counter 0..9 = 0
  }

  loop {
    cell = read()
    answer = line_count(marks, cell)
    halt(answer)
  }
}
)mkpro",
                                                   options);
  require_clean_compile(spatial_sum, "ordinary spatial sum-loop helper");
  require(has_optimization(spatial_sum, "segmented-bitplane-line-count-scan"),
          "a decimal 10x10 board needs a scan across all four registers");
  require(has_optimization(spatial_sum, "segmented-bitplane-hit-indirect-helper"),
          "the scan should select the active register indirectly");

  const CompileResult line_progression = compile_source(R"mkpro(
program SpatialLineProgressionHelperReports {
  board field(1..4, 1..4)

  state {
    cell: coord(field)
    marks: cells(field) = 0
    answer: counter 0..9 = 0
  }

  loop {
    cell = read()
    answer = line_count(marks, cell)
    halt(answer)
  }
}
)mkpro",
                                                        options);
  require_clean_compile(line_progression, "ordinary spatial line-progression helper");
  require(has_optimization(line_progression, "spatial-line-progression-helper-call"),
          "small-board line_count should call the TS spatial line-progression helper");
  require(has_optimization(line_progression, "spatial-line-progression-helper"),
          "small-board line_count should emit the TS spatial line-progression helper body");

  const CompileResult shared_line_count = compile_source(R"mkpro(
program SpatialLineCountSharedHelperReports {
  board field(1..4, 1..4)

  state {
    cell: coord(field)
    a: cells(field) = 0
    b: cells(field) = 0
    left: counter 0..9 = 0
    right: counter 0..9 = 0
  }

  loop {
    cell = read()
    left = line_count(a, cell)
    right = line_count(b, cell)
    halt(left + right)
  }
}
)mkpro",
                                                         options);
  require_clean_compile(shared_line_count, "shared spatial line_count helper");
  require(has_optimization(shared_line_count, "spatial-line-count-helper-call"),
          "repeated line_count groups should call the TS shared line_count helper");
  require(has_optimization(shared_line_count, "spatial-line-count-helper"),
          "repeated line_count groups should emit the TS shared line_count helper body");

  CompileOptions segmented_options = options;
  segmented_options.segmented_bitplanes = true;
  const CompileResult segmented_sum = compile_source(R"mkpro(
program SegmentedSpatialSumLoopHelperReports {
  board field(0..9, 0..9)

  state {
    cell: coord(field)
    marks: cells(field) = 0
    answer: counter 0..9 = 0
  }

  loop {
    cell = read()
    answer = line_count(marks, cell)
    halt(answer)
  }
}
)mkpro",
                                                     segmented_options);
  require_clean_compile(segmented_sum, "segmented spatial sum-loop helper");
  require(has_optimization(segmented_sum, "spatial-sum-loop-helper-call"),
          "segmented line_count should report the TS spatial sum-loop helper call");
  require(has_optimization(segmented_sum, "spatial-sum-loop-helper"),
          "segmented line_count should emit the TS spatial sum-loop helper");
  require(has_optimization(segmented_sum, "segmented-bitplane-line-count-helper"),
          "segmented line_count should report the TS segmented bitplane line-count helper");
  require(has_optimization(segmented_sum, "segmented-bitplane-sum-helper-inline-hit"),
          "segmented sum-loop helper should report inline segmented bitplane hits");
  require(!has_optimization(segmented_sum, "spatial-hit-inline"),
          "segmented sum-loop helper should not report ordinary spatial hit inlining");

  const CompileResult expression_mask_count = compile_source(R"mkpro(
program SpatialCountHitHelperFallback {
  board field(0..9, 0..9)

  state {
    cell: coord(field)
    a: cells(field) = 0
    b: cells(field) = 0
    answer: counter 0..9 = 0
  }

  loop {
    cell = read()
    answer = neighbor_count(bit_or(a, b), cell)
    halt(answer)
  }
}
)mkpro",
                                                             options);
  require_clean_compile(expression_mask_count, "spatial count hit-helper fallback");
  require(has_optimization(expression_mask_count, "spatial-count-hit-helper"),
          "expression-mask neighbor_count should report the TS hit-helper fallback");
  require(expression_mask_count.listing.find("spatial hit test") != std::string::npos ||
              expression_mask_count.listing.find("bit membership to count") != std::string::npos,
          "expression-mask neighbor_count should lower through spatial hit membership tests");
  // Cell 1 is in a and cell 2 in b. Neither may wrap into column 9.
  for (const auto& [cell, expected] : std::map<int, int>{{0, 1}, {1, 1}, {9, 0}, {11, 2}, {99, 0}}) {
    emulator::MK61 calc({.extended = true, .angle_mode = "grad"});
    for (const auto& preload : expression_mask_count.preloads)
      calc.set_register(preload.register_name, preload.value);
    calc.set_register(expression_mask_count.registers.at("__seg_bitplane_a_0"), "8.2");
    calc.set_register(expression_mask_count.registers.at("__seg_bitplane_b_0"), "8.4");
    control_flow::run_listing(calc, expression_mask_count.steps, "combined board");
    calc.input_number(std::to_string(cell), true);
    calc.press("С/П");
    require(calc.run_until_stable(2000, 6).stopped &&
                calc.display_text() == std::to_string(expected) + ",",
            "wrong combined neighbor count at " + std::to_string(cell) + " got " + calc.display_text());
  }
}

} // namespace mkpro::tests
