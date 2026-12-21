#include "mkpro/compiler.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace mkpro::tests {

namespace {

bool has_optimization(const CompileResult& result, const std::string& name) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                     [&](const OptimizationReport& item) { return item.name == name; });
}

std::vector<std::string> comments(const CompileResult& result) {
  std::vector<std::string> values;
  values.reserve(result.steps.size());
  for (const ResolvedStep& step : result.steps)
    values.push_back(step.comment.value_or(""));
  return values;
}

int count_comment(const std::vector<std::string>& values, const std::string& comment) {
  return static_cast<int>(std::count(values.begin(), values.end(), comment));
}

int count_cell_mask_expression_helper_calls(const CompileResult& result) {
  return static_cast<int>(
      std::count_if(result.steps.begin(), result.steps.end(), [](const ResolvedStep& step) {
        return step.opcode == 0x53 && step.comment.has_value() &&
               step.comment->starts_with("expr cell_mask(");
      }));
}

// Pin the mid-level mask-CSE / direct-call structure this suite verifies by
// suppressing the default-on aggressive post-layout indirect-flow repacking.
CompileOptions pinned_options() {
  CompileOptions options;
  options.disable_aggressive_post_layout = true;
  return options;
}

void check_rectangular_membership(const CompileResult& rectangular) {
  std::vector<int> program;
  for (const auto& step : rectangular.steps)
    program.push_back(step.opcode);
  for (int row = 1; row <= 4; ++row) {
    for (int column = 1; column <= 7; ++column) {
      const auto bit = [](int x, int y) {
        return "8." + std::string(static_cast<std::size_t>(x - 1), '0') +
               std::to_string(1 << (y - 1));
      };
      const auto coordinate = std::to_string(10 * row + column);
      for (int present = 0; present < 4; ++present) {
        emulator::MK61 calc({.extended = true, .angle_mode = "grad"});
        require(calc.load_program(program).diagnostics.empty(), "cannot load membership program");
        for (const auto& preload : rectangular.preloads)
          calc.set_register(preload.register_name, preload.value);
        calc.set_register(rectangular.registers.at("first"),
                          bit((present & 1) ? column : column % 7 + 1, row));
        calc.set_register(rectangular.registers.at("second"),
                          bit(column, (present & 2) ? row : row % 4 + 1));
        calc.press_sequence({"В/О", "С/П"});
        require(calc.run_until_stable(3000, 6).stopped, "missing coordinate prompt");
        calc.input_number(coordinate).press("С/П");
        require(calc.run_until_stable(3000, 6).stopped, "missing membership result");
        const auto expected = std::to_string((present & 1) + (present >> 1));
        require(calc.display_text() == expected + ",",
                "wrong membership at " + coordinate + " for sets " + std::to_string(present));
      }
    }
  }
}

} // namespace

void bit_mask_quotient_reuse_matches_typescript_contract() {
  const CompileResult result = compile_source(R"mkpro(
program AdjacentSetUpdates {
  grid: board(1..4, 1..4)
  state {
    cell: coord(grid) = 11
    mine: cells(grid)
    seen: cells(grid)
  }
  loop {
    mine += cell
    seen += cell
    halt(mine + seen)
  }
}
)mkpro",
                                              pinned_options());

  require(result.implemented, "adjacent cells set update program should compile");
  for (const Diagnostic& diagnostic : result.diagnostics) {
    require(diagnostic.severity != DiagnosticSeverity::Error,
            "adjacent cells set update should not report errors: " + diagnostic.message);
  }

  require(has_optimization(result, "bit-set-mask-cse"),
          "adjacent cells set updates should report bit-set-mask-cse");
  require(has_optimization(result, "mask-stack-op-reuse"),
          "adjacent cells set updates should report mask-stack-op-reuse");

  const std::vector<std::string> step_comments = comments(result);
  const auto scratch_index =
      std::find(step_comments.begin(), step_comments.end(), "cell bit mask scratch");
  const auto first_set_index =
      std::find(step_comments.begin(), step_comments.end(), "bit_set with reused mask");
  require(scratch_index != step_comments.end(), "shared mask scratch store should be emitted");
  require(first_set_index != step_comments.end(), "first bit_set should use the shared mask");
  require(first_set_index > scratch_index, "first reused bit_set should follow scratch store");
  require(std::find(scratch_index + 1, first_set_index, "reuse cell bit mask") == first_set_index,
          "first reused bit_set should consume the still-live stack mask without recalling it");
  require(count_cell_mask_expression_helper_calls(result) == 1,
          "adjacent cells set updates should compute cell_mask once");
  require(count_comment(step_comments, "bit_set with reused mask") == 2,
          "both cells set updates should use the reused mask");
  require(count_comment(step_comments, "reuse cell bit mask") == 1,
          "only the second cells set update should recall the reused mask");

  std::string membership = R"mkpro(
program SharedBitMaskHelper {
  grid: board(1..7, 1..4)
  state {
    cell: coord(grid)
    first: cells(grid)
    second: cells(grid)
    score: counter 0..9 = 0
  }
  loop {
    cell = read()
    if cell in first {
      score++
    }
    if cell in second {
      score++
    }
    halt(score)
  }
}
)mkpro";
  const auto rectangular = compile_source(membership, pinned_options());
  require(rectangular.implemented && rectangular.steps.size() <= 43U,
          "packed coordinate membership should share its mask, got " +
              std::to_string(rectangular.steps.size()) + " cells");
  require(has_optimization(rectangular, "expression-helper") &&
              std::count_if(rectangular.optimizations.begin(), rectangular.optimizations.end(),
                            [](const auto& opt) { return opt.name == "expression-helper-call"; }) == 2,
          "both sets should share the complete coordinate mask");
  check_rectangular_membership(rectangular);

  // The quotient/remainder helper accepts linear indices, not packed YX.
  // Exercise that ABI over the same number of cells without converting YX.
  const std::string bounds = "1..7, 1..4";
  membership.replace(membership.find(bounds), bounds.size(), "0..27, 0..0");
  const CompileResult shared = compile_source(membership, pinned_options());

  require(shared.implemented, "shared bit_mask helper program should compile");
  for (const Diagnostic& diagnostic : shared.diagnostics) {
    require(diagnostic.severity != DiagnosticSeverity::Error,
            "shared bit_mask helper should not report errors: " + diagnostic.message);
  }
  require(shared.steps.size() == 43, "shared bit_mask helper should compile to 43 steps, got " +
                                         std::to_string(shared.steps.size()));
  require(has_optimization(shared, "shared-bit-mask-helper-layout"),
          "shared bit_mask helper should report shared-bit-mask-helper-layout");
  require(has_optimization(shared, "bit-mask-condition-helper"),
          "shared bit_mask helper should report bit-mask-condition-helper");
  require(has_optimization(shared, "bit-mask-helper-call"),
          "shared bit_mask helper should report bit-mask-helper-call");
  require(has_optimization(shared, "bit-mask-helper"),
          "shared bit_mask helper should report bit-mask-helper");

  CompileOptions variant_options;
  variant_options.analysis = true;
  variant_options.budget = 999999;
  variant_options.disable_candidate_search = true;
  const CompileResult repeated_clear = compile_source(R"mkpro(
program RepeatedBitClearScratch {
  grid: board(1..7, 1..4)
  state {
    pos: coord(grid) = 11
    plans: cells(grid)
    answer: counter 0..9 = 0
    memory: counter 0..9 = 1
    a: counter 0..9 = 1
    b: counter 0..9 = 2
    c: counter 0..9 = 3
    d: counter 0..9 = 4
    e: counter 0..9 = 5
    f: counter 0..9 = 6
    g: counter 0..9 = 7
    h: counter 0..9 = 8
    i: counter 0..9 = 9
  }
  loop {
    if answer == memory {
      plans -= pos
    }
    if a != b {
      plans -= pos
    }
    if c != d {
      plans -= pos
    }
    if e != f {
      plans -= pos
    }
    halt(plans + answer + memory + a + b + c + d + e + f + g + h + i)
  }
}
)mkpro",
                                                      variant_options);

  require(repeated_clear.implemented, "repeated bit clear scratch program should compile");
  for (const Diagnostic& diagnostic : repeated_clear.diagnostics) {
    require(diagnostic.severity != DiagnosticSeverity::Error,
            "repeated bit clear scratch should not report errors: " + diagnostic.message);
  }
  const int single_bit_ops = static_cast<int>(std::count_if(
      repeated_clear.optimizations.begin(), repeated_clear.optimizations.end(),
      [](const OptimizationReport& item) { return item.name == "single-bit-mask-op"; }));
  require(single_bit_ops == 4,
          "repeated bit clear scratch should report four single-bit-mask-op optimizations, got " +
              std::to_string(single_bit_ops));
  require(repeated_clear.registers.contains("plans"),
          "repeated bit clear scratch should allocate plans");
  require(repeated_clear.registers.contains("pos"),
          "repeated bit clear scratch should allocate pos");

  CompileOptions copy_reuse_options;
  copy_reuse_options.budget = 999;
  copy_reuse_options.analysis = true;
  copy_reuse_options.single_bit_mask_op_copy_reuse = true;
  const CompileResult copy_reuse = compile_source(R"mkpro(
program SingleBitMaskCopyReuse {
  state {
    marks: packed = 0
    pos: packed = 1.0000008
    saved: packed = 0
  }

  loop {
    marks = bit_or(marks, frac(pos))
    saved = pos
    halt(marks + saved)
  }
}
)mkpro",
                                                  copy_reuse_options);

  require(copy_reuse.implemented, "single bit mask copy reuse program should compile");
  for (const Diagnostic& diagnostic : copy_reuse.diagnostics) {
    require(diagnostic.severity != DiagnosticSeverity::Error,
            "single bit mask copy reuse should not report errors: " + diagnostic.message);
  }
  require(has_optimization(copy_reuse, "single-bit-mask-op-copy-reuse"),
          "single bit mask copy reuse should report the TS strategy name");
  require(!has_optimization(copy_reuse, "single-bit-mask-op"),
          "copy reuse path should not spill through the ordinary single-bit scratch strategy");
  const std::vector<std::string> copy_comments = comments(copy_reuse);
  const auto copy_store = std::find(copy_comments.begin(), copy_comments.end(), "set saved");
  const auto copy_fraction =
      std::find(copy_comments.begin(), copy_comments.end(), "single bit op copy mask fraction");
  const auto copied_mask_op =
      std::find(copy_comments.begin(), copy_comments.end(), "marks bit op with copied mask");
  require(copy_store != copy_comments.end(), "copy reuse should store the copied mask source");
  require(copy_fraction != copy_comments.end(), "copy reuse should derive the fractional mask");
  require(copied_mask_op != copy_comments.end(),
          "copy reuse should apply the bit op with the copied mask");
  require(copy_store < copy_fraction && copy_fraction < copied_mask_op,
          "copy reuse should copy the source before deriving and applying the mask");

  const CompileResult complement_copy_reuse = compile_source(R"mkpro(
program SingleBitMaskComplementCopyReuse {
  state {
    marks: packed = 9
    pos: packed = 1.0000008
    saved: packed = 0
  }

  loop {
    marks = bit_and(marks, bit_not(frac(pos)))
    saved = pos
    halt(marks + saved)
  }
}
)mkpro",
                                                             copy_reuse_options);

  require(complement_copy_reuse.implemented,
          "single bit complement copy reuse program should compile");
  for (const Diagnostic& diagnostic : complement_copy_reuse.diagnostics) {
    require(diagnostic.severity != DiagnosticSeverity::Error,
            "single bit complement copy reuse should not report errors: " + diagnostic.message);
  }
  require(has_optimization(complement_copy_reuse, "single-bit-mask-op-copy-reuse"),
          "single bit complement copy reuse should report the TS strategy name");
  require(count_comment(comments(complement_copy_reuse), "single bit op copy mask complement") == 1,
          "single bit complement copy reuse should emit the mask complement");
}

} // namespace mkpro::tests
