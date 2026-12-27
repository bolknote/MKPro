#include "mkpro/core/compiler.hpp"
#include "mkpro/core/compiler_static_proof_gate.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "../src/core/finite_display.hpp"
#include "../src/core/ms_affine.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace mkpro::tests {
namespace {

using emulator::MK61;

std::vector<int> bytes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> image;
  for (const auto& step : steps) image.push_back(step.opcode);
  return image;
}

void setup(MK61& machine, const CompileResult& program, const std::string& digits) {
  require(program.setup_program.has_value(), "finite inputs need a checked setup");
  require(machine.load_program(bytes(program.setup_program->steps)).diagnostics.empty(),
          "setup must load without truncation");
  if (program.manual_startup_sequence) {
    require(machine.memory_phase() == 1, "wrong startup phase");
    for (const auto& token : program.manual_startup_sequence->steps) {
      if (token.starts_with('@')) machine.run_frames(std::stoi(token.substr(1)));
      else machine.press(token).frame(); // press() includes one release frame
    }
  }
  machine.press("Сx");
  for (std::size_t i = 0; i < digits.size(); ++i) {
    if (i) machine.press("В↑");
    machine.press(std::string(1, digits[i]));
  }
  machine.press_sequence({"В/О", "С/П"});
  require(machine.run_until_stable(500, 10).stopped, "setup must stop");
}

void start(MK61& machine, const CompileResult& program, const std::string& digits) {
  setup(machine, program, digits);
  require(machine.display_text() != "ЕГГ0Г", "valid setup rejected: " + digits);
  const auto main = bytes(program.steps);
  require(machine.load_program(main).diagnostics.empty(), "main image must load");
  require(machine.read_program_codes(static_cast<int>(main.size())) == main,
          "delivered main program differs from the compiler image");
  machine.press_sequence({"В/О", "С/П"});
}

void expect_stop(MK61& machine, const std::string& word, const std::string& path) {
  require(machine.run_until_stable(500, 10).stopped, "ROM did not stop at " + path);
  const auto actual = machine.display_text();
  require(actual == word + ",", path + ": wanted " + word + ", got " + actual);
}

// Independent book rules, not the compiler's trace interpreter or its masks.
void book_move(std::string& position, std::size_t stage) {
  const auto turn_over = [&](std::size_t i) { position[i] = position[i] == '6' ? '9' : '6'; };
  switch (stage) {
    case 0: position[0] = position[2] = '6'; break;
    case 1: position[0] = position[1] = '6'; break;
    case 2:
      if (position[0] == position[2]) position[0] = '9';
      else position[0] = position[2] = '6';
      break;
    case 3: turn_over(0); turn_over(1); break;
    case 4: turn_over(0); turn_over(2); break;
    default: require(false, "book strategy exceeded five moves");
  }
}

struct PlayTree {
  std::array<int, 5> wins{};
  int stops = 0;
  std::string resume;
  std::vector<int> image;

  void play(MK61& machine, std::string position, std::size_t stage, const std::string& path) {
    book_move(position, stage);
    expect_stop(machine, position, path);
    // Inspect a copy: synchronizing memory for register reads must not
    // change the phase from which the children resume.
    auto snapshot = machine.fork();
    require(snapshot.read_register("X") == position + ",", "wrong X at " + path);
    require(snapshot.read_program_codes() == image, "program memory changed at " + path);
    require(machine.program_counter() == resume, "wrong resumption at " + path);
    ++stops;
    if (position == "6666" || position == "9999") {
      ++wins.at(stage);
      return;
    }
    require(stage + 1U < wins.size(), "unsolved at " + path);
    for (int turns = 1; turns <= 4; ++turns) {
      auto child = machine.fork();
      const auto digit = std::to_string(turns);
      child.press_sequence({digit, "С/П"});
      auto rotated = position;
      std::rotate(rotated.rbegin(), rotated.rbegin() + turns, rotated.rend());
      play(child, rotated, stage + 1U, path + "/" + digit);
    }
  }
};


// A ten-cell prologue forces a two-digit address. Its second digit
// also participates in the mask. Verify the three consumers independently.
void check_projected_literal() {
  const std::string source = R"mk(program DecimalAlias {
  state {
    a: counter 1..2 = stack.T in {1,2}
    b: counter 1..2 = stack.X in {1,2}
    c: counter 1..2 = stack.Y in {1,2}
    d: counter 1..2 = stack.Z in {1,2}
    hops: counter 1..4
  }
  d = 1
  pause(d,a,b,c)
  hops = entered(1, 4)
  a = 1
  b = 1
  c = 1
  halt(d,a,b,c)
})mk";
  const auto program = compile_source(source);
  require(program.implemented && program.diagnostics.empty() && program.setup_program &&
              program.steps.size() == 26U, "bind the mask after computing the join");
  const auto& jump = program.steps.back();
  require((jump.opcode & 0xf0) == 0x80 && (jump.opcode & 15) >= 7,
          "use a stable home for the join");
  const int home = jump.opcode & 15;
  const std::string reg(1, "0123456789abcde"[home]);
  const auto charged = std::find_if(program.preloads.begin(), program.preloads.end(),
      [&](const auto& charge) { return charge.register_name == reg; });
  require(charged != program.preloads.end() && charged->value == "10" &&
              charged->lowered_data_value == "10" && program.steps.at(10).opcode == 0x10,
          "retain the full numeric charge at the shared sum");
  require(std::count_if(program.steps.begin(), program.steps.end(),
                        [home](const auto& step) { return step.opcode == 0x60 + home; }) == 2,
          "both decimal weights reuse the table word");
  require(std::any_of(program.items.begin(), program.items.end(), [home](const auto& item) {
            return item.indirect_memory_targets == std::vector<int>{home};
          }), "the same physical word must be the mask read by the cursor");
  CompileOptions proof;
  proof.preloaded_indirect_flow = true;
  require(optimizer_static_proof_gate_accepts_for_testing(proof, program),
          "the projected address resolves in the completed layout");
  auto changed = program;
  for (auto& charge : changed.preloads)
    if (charge.register_name == reg) charge.value = "11";
  require(!optimizer_static_proof_gate_accepts_for_testing(proof, changed),
          "a different integer part must not pass the selector proof");
  for (unsigned bits = 0; bits < 16; ++bits) {
    std::string digits(4, '1');
    for (std::size_t i = 0; i < digits.size(); ++i)
      if (bits & (1U << i)) digits[i] = '2';
    MK61 machine;
    start(machine, program, digits);
    expect_stop(machine, std::string{'1', digits[0], digits[3], digits[2]}, "three-role word");
    for (int shift = 1; shift <= 4; ++shift) {
      auto child = machine.fork();
      child.press_sequence({std::to_string(shift), "С/П"});
      expect_stop(child, "1111", "two-digit return and zero projection");
    }
  }
}

void check_ms_literal() {
  // The source has no division and no literal 22. Its complete observation
  // table admits 22 / x, but not a positive affine opening.
  const std::string source = R"mk(program Reciprocal {
  state {
    p: counter 1..2 = stack.T in {1,2}
    q: counter 1..2 = stack.X in {1,2}
    r: counter 1..2 = stack.Y in {1,2}
    s: counter 1..2 = stack.Z in {1,2}
    hops: counter 0..2
  }
  q = 3 - p
  r = q
  pause(q,r)
  hops = entered(1, 2)
  while hops > 0 {
    s = r
    r = q
    q = s
    hops--
  }
  q = 3 - q
  halt(r,q)
})mk";
  const auto ordinary = compile_source(source);
  CompileOptions timed;
  timed.allow_ms = true;
  const auto packed = compile_source(source, timed);
  require(ordinary.implemented && ordinary.diagnostics.empty() && !ordinary.manual_startup_sequence &&
              packed.implemented && packed.diagnostics.empty() && packed.manual_startup_sequence &&
              ordinary.steps.size() == 24U && packed.steps.size() == 23U,
          "select a strictly smaller literal placement, not a displaced division");
  const auto image = bytes(packed.steps);
  const std::vector<int> prefix{0x14, 0x61, 0x25, 0x14, 0x13};
  require(std::equal(prefix.begin(), prefix.end(), image.begin()),
          "load U above the digit, then perform ordinary division");
  for (unsigned bits = 0; bits < 16; ++bits) {
    std::string digits(4, '1');
    for (std::size_t i = 0; i < digits.size(); ++i)
      if (bits & (1U << i)) digits[i] = '2';
    const auto other = digits.front() == '1' ? '2' : '1';
    for (const auto* program : {&ordinary, &packed}) {
      MK61 machine;
      start(machine, *program, digits);
      expect_stop(machine, std::string(2, other), "constant placement " + digits);
      for (int shift = 1; shift <= 2; ++shift) {
        auto child = machine.fork();
        child.press_sequence({std::to_string(shift), "С/П"});
        expect_stop(child, std::string{other, digits.front()}, "literal continuation " + digits);
      }
    }
  }
  auto relation = core::finite_display::observe(parse_program(source).v2.value());
  require(relation.has_value(), "finite literal test needs a complete domain");
  relation->openings.back().display = 12;
  require(!core::finite_display::synthesize(*relation, timed),
          "one disagreeing row must invalidate the inferred literal");
  MK61 invalid;
  setup(invalid, packed, "0111");
  require(invalid.display_text() == "ЕГГ0Г", "reject a zero denominator during setup");
  auto wrong_word = packed;
  auto& steps = wrong_word.manual_startup_sequence->steps;
  const auto store = std::find(steps.begin(), steps.end(), "X→П");
  require(store != steps.end(), "missing marker store");
  const auto next = std::find(store + 1, steps.end(), "X→П");
  require(next != steps.end() && *(next - 1) == "2", "missing inferred positive scalar");
  *(next - 1) = "4";
  MK61 control;
  start(control, wrong_word, "2111");
  expect_stop(control, "12", "perturbing U alone changes the observed quotient");
}

} // namespace

void finite_display_reduction_contract() {
  check_projected_literal();
  const std::string source = R"mk(program Signal {
  state {
    right: counter 2..5 = stack.X in {2,5}
    middle: counter 2..5 = stack.Y in {2,5}
    left: counter 2..5 = stack.Z in {2,5}
    hops: counter 0..3
    saved: counter 2..5
  }
  left = 2
  pause(left, middle, right)
  hops = entered(1, 3)
  while hops > 0 {
    saved = right
    right = middle
    middle = left
    left = saved
    hops--
  }
  middle = 7 - middle
  halt(left, middle, right)
})mk";
  const auto program = compile_source(source);
  require(program.implemented && program.steps.size() == 23U &&
              program.manual_setup_inputs.size() == 3U,
          "a different alphabet, width and stage count must use the same search");
  CompileOptions tied;
  tied.allow_ms = true;
  const auto same_size = compile_source(source, tied);
  require(same_size.implemented && !same_size.manual_startup_sequence &&
              bytes(same_size.steps) == bytes(program.steps),
          "no timed preparation without a strict saving");
  CompileOptions proof;
  proof.preloaded_indirect_flow = true;
  require(optimizer_static_proof_gate_accepts_for_testing(proof, program),
          "the final preloaded continuation must be proved");
  auto corrupted = program;
  const auto jump = std::find_if(program.steps.begin(), program.steps.end(),
      [](const auto& step) { return (step.opcode & 0xf0) == 0x80; });
  require(jump != program.steps.end(), "missing preloaded jump");
  const std::string reg(1, "0123456789abcde"[jump->opcode & 0x0f]);
  const auto selector = std::find_if(corrupted.preloads.begin(), corrupted.preloads.end(),
      [&](const auto& p) { return p.register_name == reg; });
  require(selector != corrupted.preloads.end(), "missing shared address/mask");
  selector->value = "0";
  require(!optimizer_static_proof_gate_accepts_for_testing(proof, corrupted),
          "a changed delivered address must invalidate the proof");

  for (int bits = 0; bits < 8; ++bits) {
    std::string digits(3, '2');
    for (std::size_t i = 0; i < digits.size(); ++i)
      if ((bits & (1 << i)) != 0) digits[i] = '5';
    MK61 machine;
    start(machine, program, digits);
    digits[0] = '2';
    expect_stop(machine, digits, "opening " + digits);
    for (int shift = 1; shift <= 3; ++shift) {
      auto child = machine.fork();
      child.press_sequence({std::to_string(shift), "С/П"});
      auto rotated = digits;
      std::rotate(rotated.rbegin(), rotated.rbegin() + shift, rotated.rend());
      rotated[1] = rotated[1] == '2' ? '5' : '2';
      expect_stop(child, rotated, digits + "/" + std::to_string(shift));
    }
  }

  auto coupled = source;
  const std::string update = "middle = 7 - middle";
  coupled.replace(coupled.find(update), update.size(), "if right == 2 { " + update + " }");
  const auto relation = core::finite_display::observe(parse_program(coupled).v2.value());
  require(relation && !core::finite_display::synthesize(*relation, {}),
          "a position-dependent flip cannot be an independent column mask");
  auto unbounded = source;
  const std::string input = "entered(1, 3)";
  unbounded.replace(unbounded.find(input), input.size(), "entered()");
  require(!core::finite_display::observe(parse_program(unbounded).v2.value()),
          "never guess the domain of unrestricted keyboard input");
}

void ms_affine_reduction_contract() {
  check_ms_literal();
  const auto common = core::plan_ms_affine(1234, {0, 10, 0, 100});
  require(common && common->u == "-12.34" && common->variable == 3 &&
              common->addend == 1 && common->scale == 10 && common->multiplier == -10,
          "derive the exact displaced intercept before applying the common scale");
  require(!core::plan_ms_affine(707, {100, 1, 0, 0}), "order zero can destroy Y");
  require(!core::plan_ms_affine(999, {10, 1, 0, 0}), "order carry can signal an error");
  require(!core::plan_ms_affine(100, {3, 0, 0, 1}), "do not round a repeating bias");
  require(!core::plan_ms_affine(2000, {10, 100, 0, 1}), "a third live operand is not preserved");

  const std::string source = R"mk(program Signal {
  state {
    right: counter 2..5 = stack.Y in {2,5}
    middle: counter 2..5 = stack.T in {2,5}
    left: counter 2..5 = stack.Z in {2,5}
    hops: counter 0..3
    saved: counter 2..5 = stack.X in {2,5}
  }
  left = 2
  pause(left, middle, right)
  hops = entered(1, 3)
  while hops > 0 {
    saved = right
    right = middle
    middle = left
    left = saved
    hops--
  }
  middle = 7 - middle
  halt(left, middle, right)
})mk";
  const auto ordinary = compile_source(source);
  CompileOptions options;
  options.allow_ms = true;
  require(compiler_options_fingerprint(options) != compiler_options_fingerprint({}),
          "timed and ordinary delivery must have different identities");
  const auto packed = compile_source(source, options);
  require(ordinary.implemented && !ordinary.manual_startup_sequence &&
              packed.implemented && packed.manual_startup_sequence &&
              packed.steps.size() == 23U && packed.steps.size() < ordinary.steps.size(),
          "use a different bias, multiplier, width and incoming stack order");
  for (int bits = 0; bits < 16; ++bits) {
    std::string digits(4, '2');
    for (std::size_t i = 0; i < digits.size(); ++i)
      if (bits & (1 << i)) digits[i] = '5';
    MK61 machine;
    start(machine, packed, digits);
    const std::string first{'2', digits[0], digits[2]};
    expect_stop(machine, first, digits);
    for (int shift = 1; shift <= 3; ++shift) {
      auto child = machine.fork();
      child.press_sequence({std::to_string(shift), "С/П"});
      auto rotated = first;
      std::rotate(rotated.rbegin(), rotated.rbegin() + shift, rotated.rend());
      rotated[1] = rotated[1] == '2' ? '5' : '2';
      expect_stop(child, rotated, digits + "/" + std::to_string(shift));
    }
  }
}

namespace {

void check_bochonok(bool allow_ms) {
  std::ifstream input("examples/bochonok.mkpro");
  require(input.good(), "missing Bochonok source");
  std::string source{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  CompileOptions options;
  options.allow_ms = allow_ms;
  const auto program = compile_source(source, options);
  require(program.implemented && program.feature_profile == FeatureProfile::Standard &&
              program.manual_startup_sequence.has_value() == allow_ms &&
              program.steps.size() == (allow_ms ? 26U : 28U) && program.setup_program &&
              program.setup_program->steps.size() == (allow_ms ? 99U : 103U) &&
              program.manual_setup_inputs.size() == 4U,
          "Bochonok must fit ordinary MK-61 memory with a separate checked setup");
  require(std::none_of(program.items.begin(), program.items.end(),
                       [](const auto& item) { return item.raw; }),
          "the optimized image must remain compiler-owned");
  const auto display = std::find_if(program.steps.begin(), program.steps.end(),
                                    [](const auto& step) { return step.opcode == 0x50; });
  require(display != program.steps.end(), "missing shared display");
  PlayTree tree;
  tree.image = bytes(program.steps);
  tree.image.resize(105, 0);
  tree.resume = format_address(display->address + 1);
  for (int bits = 0; bits < 16; ++bits) {
    std::string digits(4, '6');
    for (std::size_t i = 0; i < digits.size(); ++i)
      if ((bits & (1 << i)) != 0) digits[i] = '9';
    MK61 machine;
    start(machine, program, digits);
    tree.play(machine, digits, 0, digits);
  }
  require(tree.stops == 960 && tree.wins == std::array<int, 5>{4, 16, 64, 128, 512},
          "expected every legal history through the first win");
  for (std::size_t i = 0; i < 4U; ++i) {
    std::string digits = "9669";
    digits[i] = '5';
    MK61 machine;
    setup(machine, program, digits);
    require(machine.display_text() == "ЕГГ0Г", "unchecked setup input: " + digits);
  }

  if (allow_ms) {
    // Change only U in the actual key stream, not the marker or any
    // register charge. The documented control experiment must differ.
    auto control = program;
    auto& keys = control.manual_startup_sequence->steps;
    const auto sign = std::find(keys.begin(), keys.end(), "/-/");
    require(sign != keys.begin() && sign != keys.end() && *(sign - 1) == "6",
            "expected the inferred fractional digit of U");
    *(sign - 1) = "5";
    MK61 changed;
    start(changed, control, "9669");
    expect_stop(changed, "6659", "U perturbation");
  }

  const std::string name = "program Bochonok";
  source.replace(source.find(name), name.size(), "program Rotation");
  const std::string first = "nw = 6\n  se = 6";
  source.replace(source.find(first), first.size(), "se = 6\n  nw = 6");
  const auto reordered = compile_source(source, options);
  require(reordered.implemented && reordered.setup_program &&
              bytes(reordered.steps) == bytes(program.steps) &&
              bytes(reordered.setup_program->steps) == bytes(program.setup_program->steps),
          "renaming and independent scheduling must not affect synthesis");
}

} // namespace

void emulator_bochonok_exhaustive() { check_bochonok(false); }

void emulator_bochonok_ms_exhaustive() { check_bochonok(true); }

} // namespace mkpro::tests
