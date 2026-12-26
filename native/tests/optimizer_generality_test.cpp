#include "test_support.hpp"

#include "mkpro/core/compiler.hpp"
#include "mkpro/core/emit/lowering/display.hpp"
#include "mkpro/core/packed_bcd_popcount.hpp"
#include "mkpro/emulator/mk61.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::tests {
namespace {

V2Statement assignment(std::string name, std::string rhs, std::string op = {}) {
  V2Statement statement;
  statement.kind = op.empty() ? "v2_assign" : "v2_update";
  statement.target = std::move(name);
  statement.expr = std::move(rhs);
  if (!op.empty()) statement.op = std::move(op);
  statement.line = 1;
  return statement;
}

V2Program digit_sum(std::string delta) {
  V2Program program;
  V2Statement loop;
  loop.kind = "v2_while";
  loop.line = 1;
  loop.predicate.emplace();
  loop.predicate->kind = "v2_compare";
  loop.predicate->left = "leftover";
  loop.predicate->op = ">";
  loop.predicate->right = "0";
  loop.body = {
      assignment("leftover", "1", "-="),
      assignment("stream", "10 * stream"),
      assignment("lane", "int(stream)"),
      assignment("stream", "frac(stream)"),
      assignment("sum", std::move(delta)),
  };
  program.body = {
      assignment("leftover", "3"),
      assignment("sum", "0"),
      assignment("stream", "frac(bit_and(7.777, input_word))"),
      std::move(loop),
  };
  return program;
}

DisplayItem literal(std::string text) {
  DisplayItem item;
  item.kind = "literal";
  item.text = std::move(text);
  return item;
}

DisplayItem field(std::string name, int width) {
  DisplayItem item;
  item.kind = "source";
  item.name = std::move(name);
  item.width = width;
  return item;
}

V2Statement show(std::vector<DisplayItem> items, int line) {
  V2Statement statement;
  statement.kind = "v2_show";
  statement.items = std::move(items);
  statement.line = line;
  return statement;
}

std::vector<int> bytes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> result;
  for (const auto& step : steps) {
    require(step.opcode >= 0 && step.opcode <= 255, "unresolved recurrence address");
    result.push_back(step.opcode);
  }
  return result;
}

// An independent integer model, grouped by the final physical registers
// rather than by individual decimal digits. The final limb has two more
// places than the working limbs. Never substitute digits of the limit.
std::array<std::string, 15> reference_words(unsigned terms, unsigned precision) {
  std::array<std::uint64_t, 15> words{};
  words.front() = 10000000;
  for (unsigned n = terms; n > 0; --n) {
    std::uint64_t carry = 0;
    for (std::size_t i = 0; i < words.size(); ++i) {
      const auto base = i + 1U == words.size() ? 100000000U : 1000000U;
      const auto dividend = carry * base + words[i];
      words[i] = dividend / n;
      carry = dividend % n;
    }
    words.front() += 10000000;
  }
  std::uint64_t unit = 1;
  for (unsigned i = precision; i < 94U; ++i) unit *= 10;
  words.back() -= words.back() % unit;
  std::array<std::string, 15> result;
  result.front() = std::to_string(words.front());
  result.front().insert(1, ",");
  for (std::size_t i = 1; i < words.size(); ++i)
    result[i] = std::to_string(words[i]) + ",";
  return result;
}

void install(emulator::MK61& machine, const CompileResult& program) {
  require(program.implemented && !program.steps.empty(), "missing executable ROM fixture");
  if (program.setup_program) {
    require(machine.load_program(bytes(program.setup_program->steps)).diagnostics.empty(),
            "installation code was truncated");
    machine.press_sequence({"В/О", "С/П"});
    require(machine.run_until_stable(1000, 10).stopped, "installation did not stop");
  } else {
    for (const auto& preload : program.preloads) {
      require(!preload.setup_expression, "unexpected expression in manual preloads");
      machine.set_register(preload.register_name, preload.value);
    }
  }
  require(machine.load_program(bytes(program.steps)).diagnostics.empty(), "main code was truncated");
}

std::string run_rom(emulator::MK61& machine, int frames = 1000) {
  machine.press_sequence({"В/О", "С/П"});
  require(machine.run_until_stable(frames, 10).stopped, "program did not stop");
  return machine.display_text();
}

void check_decimal_rom(const std::string& source, bool setup, unsigned terms, unsigned precision) {
  const auto compiled = compile_source(source);
  require(compiled.steps.size() == 64U, "decimal recurrence did not compile to the register loop");
  require(compiled.setup_program.has_value() == setup,
          setup ? "missing angle-mode setup" : "unexpected setup for a bare recurrence");
  emulator::MK61 machine({.angle_mode = "grad"});
  install(machine, compiled);
  const auto expected = reference_words(terms, precision);
  require(run_rom(machine, 18000) == expected.front(), "incorrect decimal result in X");
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const std::string reg(1, "0123456789abcde"[i]);
    auto actual = machine.read_register(reg);
    while (!actual.empty() && actual.back() == ' ') actual.pop_back();
    require(actual == expected[i], "decimal limb R" + reg + " after " + std::to_string(terms) +
                                       " terms: expected " + expected[i] + ", got " + actual);
  }
}

void check_mask_rom(const std::string& expr, bool logical) {
  const std::string source = "program MaskUse {\n  state {\n    word: packed = 8.1234567\n"
                             "  }\n  halt(" + expr + ")\n}";
  const auto initial = compile_source(source);
  CompileOptions options;
  options.suppress_constant_preloads.insert(core::packed_bcd_plane_mask());
  const auto alternate = compile_source(source, options);
  const auto reciprocal = std::any_of(alternate.steps.begin(), alternate.steps.end(),
                                      [](const auto& op) { return op.opcode == 0x23; });
  require(reciprocal == logical, "unexpected reciprocal selection: " + expr);
  if (logical)
    require(alternate.steps.size() == 5U, "logical operand was re-entered as a long literal");

  emulator::MK61 baseline, candidate;
  install(baseline, initial);
  install(candidate, alternate);
  for (const auto* input : {"8.1234567", "8.0707077", "8.7777777", "8"}) {
    baseline.set_register(initial.registers.at("word"), input);
    candidate.set_register(alternate.registers.at("word"), input);
    const auto expected = run_rom(baseline);
    require(run_rom(candidate) == expected, "operand projection changed " + expr + " for " + input);
  }
}

void check_padding_rom(const std::string& width, char pad) {
  const auto source = std::string(R"mk(program Columns {
    state {
      lead: counter 0..9 = 3
      value: counter 0..999 = 4
      other: counter 0..99 = 12
      order: counter 0..99 = 11
    }
    pause(lead, ".-", value:)mk") + width + R"mk(, "-", other:02, "-", order:02)
  })mk";
  const auto compiled = compile_source(source);
  emulator::MK61 machine;
  install(machine, compiled);
  for (const auto* input : {"0", "4", "10", "43", "100", "123", "999"}) {
    machine.set_register(compiled.registers.at("value"), input);
    const std::string digits = input;
    const auto expected = "3,-" + std::string(3U - digits.size(), pad) + digits + "-12-11";
    const auto actual = run_rom(machine);
    require(actual == expected, "padding :" + width + " expected [" + expected + "] got [" +
                                    actual + "]");
  }
}

} // namespace

void optimizer_decimal_recurrence_precision_rom() {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  std::ifstream input(root / "examples" / "e-94-digits.mkpro");
  require(input.good(), "decimal recurrence example missing");
  const std::string original{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  check_decimal_rom(original, true, 66, 94);
  // One fewer term changes only the two digits recovered in the final limb.
  require(reference_words(65, 94).back() == "82178523," &&
              reference_words(66, 94).back() == "82178525,",
          "reference must discriminate between adjacent iteration counts");
  check_decimal_rom(R"(program Finite {
    precision 94
    steps = 65
    value = 1
    while steps >= 1 {
      value = 1 + value / steps
      steps--
    }
    halt(value)
  })", false, 65, 94);
  check_decimal_rom(R"(program Recurrence {
    precision 93
    term = 1
    divisor = 66
    while divisor > 0 {
      term = term / divisor + 1
      divisor--
    }
    halt(term)
  })", false, 66, 93);

  const auto ordinary = compile_source(R"(program Ordinary {
    digits = 94
    term = 1
    divisor = 66
    while divisor > 0 {
      term = term / divisor + 1
      divisor--
    }
    halt(term)
  })");
  require(ordinary.implemented &&
              std::none_of(ordinary.optimizations.begin(), ordinary.optimizations.end(),
                           [](const auto& opt) { return opt.name == "decimal-series-lowering"; }),
          "assigning to digits must not request multi-register arithmetic");
  const auto unsupported = compile_source(R"(program Unsupported {
    precision 94
    halt(1)
  })");
  require(!unsupported.implemented && !unsupported.diagnostics.empty(),
          "unsupported precision must not silently become single-register arithmetic");
}

void optimizer_masked_digit_dependency_proof() {
  check_mask_rom("bit_and(word, 1111111.1)", true);
  check_mask_rom("bit_or(1111111.1, word)", true);
  check_mask_rom("bit_xor(word, 1111111.1)", true);
  check_mask_rom("word + 1111111.1", false);

  const auto fold = [](V2Program& program) {
    std::vector<OptimizationReport> reports;
    return core::fold_proved_packed_bcd_popcount_loops(program, reports);
  };
  const std::string delta = "lane - (int(lane / 2) + int(lane / 4)) + sum";
  auto valid = digit_sum(delta);
  require(fold(valid) == 1 && valid.body.size() == 1 &&
              valid.body.front().kind == core::kPackedBcdPopcountStatement &&
              valid.body.front().target == "sum" && valid.body.front().expr &&
              valid.body.front().expr->find("input_word") != std::string::npos,
          "a reordered loop with an inline quotient should use a bit-plane fold");
  auto wrong = digit_sum("sum + lane - int(lane / 2)");
  require(fold(wrong) == 0, "digits 4..7 refute the proposed reduction");
  auto stale = digit_sum(delta);
  std::swap(stale.body.back().body[2], stale.body.back().body[3]);
  require(fold(stale) == 0, "a read after advancing is not a read of the current digit");
  auto observed = digit_sum(delta);
  observed.body.push_back(assignment("result", "lane"));
  require(fold(observed) == 0, "externally visible temporaries must be preserved");
  auto dependent = digit_sum(delta);
  dependent.body[2].expr = "frac(bit_and(7.777, leftover))";
  require(fold(dependent) == 0, "input depends on a discarded initialization");
  auto unmasked = digit_sum(delta);
  unmasked.body[2].expr = "frac(bit_and(7.779, input_word))";
  require(fold(unmasked) == 0, "a non-octal lane invalidates the truth table");
}

void optimizer_display_layout_derives_columns() {
  check_padding_rom("03", '0');
  check_padding_rom("3", ' ');

  const auto coordinates = compile_source(R"mk(program Columns {
    state {
      cell: counter 0..99 = 4
      count: counter 0..9 = 3
    }
    pause("---", cell:2, "-", count:1)
  })mk");
  emulator::MK61 screen;
  install(screen, coordinates);
  require(run_rom(screen) == "--- 4-3,", "fixed coordinate mask swallowed a space");


  using namespace core::emit;
  V2Program program;
  program.body.push_back(show({field("head", 1), literal(".-"), field("wide", 3),
                               literal("-"), field("narrow", 2), literal("-"),
                               field("order", 2)}, 1));
  auto masks = display_template_masks_for_program(program);
  require(masks.size() == 1 && masks.begin()->second == "8,-000-00",
          "the mask should follow swapped field widths");
  program.body.front() = show({field("head", 1), literal("."), field("a", 1), literal("-"),
                               field("b", 2), literal("-"), field("c", 2), literal("-"),
                               field("order", 2)}, 2);
  masks = display_template_masks_for_program(program);
  require(masks.size() == 1 && masks.begin()->second == "8,0-00-00",
          "three fractional fields should be packed from their columns");
  program.body.front().items->at(2).width = 2;
  require(display_template_masks_for_program(program).empty(), "mantissa overflow was accepted");

  const auto shifted = show({literal("---"), field("cell", 2), literal("-"), field("n", 1)}, 3);
  const auto layout = formatted_coord_report_layout(*shifted.items);
  require(layout && layout->mask == "8,--00-_" && layout->cell_scale_exp == 3,
          "the scale must follow the low columns, not a particular separator");
  program.body = {shifted};
  require(formatted_coord_report_mask(program) == "8,--00-_", "setup lost the report mask");
  program.body.push_back(show({literal("--"), field("cell", 2), literal("--"), field("n", 1)}, 4));
  require(!formatted_coord_report_mask(program), "incompatible masks must not share a preload");
  program.body.back().items->back().width = 2;
  require(!formatted_coord_report_layout(*program.body.back().items),
          "the low field must fit one digit");
}

} // namespace mkpro::tests
