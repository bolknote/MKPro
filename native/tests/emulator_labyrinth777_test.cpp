#include "mkpro/compiler.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace mkpro::tests {
namespace {

std::vector<int> opcodes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> result;
  for (const auto& step : steps)
    result.push_back(step.opcode);
  return result;
}

std::string number_literal(const std::string& value) {
  // The ROM separates the mantissa and exponent with spaces, e.g. 7,0733   -2.
  std::istringstream parts(value);
  std::string mantissa, exponent;
  parts >> mantissa;
  std::replace(mantissa.begin(), mantissa.end(), ',', '.');
  if (parts >> exponent)
    mantissa += "E" + exponent;
  return mantissa;
}

void start(emulator::MK61& calculator, const std::string& context) {
  calculator.press_sequence({"В/О", "С/П"});
  require(calculator.run_until_stable(10000, 6).stopped, context + " should stop");
}

struct RowFacts {
  std::string packed;
  int digit = 0;
};

// Evaluate the source's elementary operations directly on ROM, independently
// of compiler layout, helper sharing, preloads and indirect branch selectors.
// Host floating point is not an oracle for MK-61 sine or packed BCD bit_and.
RowFacts row_facts(const std::string& seed, int floor, int row, int room) {
  emulator::MK61 calculator({.angle_mode = "rad"});
  require(calculator.load_program({
              0x60, 0x61, 0x1c, 0x13, 0x62, 0x12, 0x64, 0x37, 0x47,
              0x63, 0x15, 0x13, 0x35, 0x65, 0x12, 0x34, 0x46, 0x50,
          }).diagnostics.empty(), "labyrinth row oracle should load");
  calculator.set_register("0", seed);
  calculator.set_register("1", std::to_string(floor));
  calculator.set_register("2", std::to_string(row));
  calculator.set_register("3", std::to_string(room));
  calculator.set_register("4", "9.5555555");
  calculator.set_register("5", "10");
  start(calculator, "labyrinth row oracle");
  return {calculator.read_register("7"),
          static_cast<int>(std::stod(number_literal(calculator.read_register("6"))))};
}

std::string row_display(int row, const std::string& packed) {
  emulator::MK61 calculator({.angle_mode = "rad"});
  require(calculator.load_program({0x60, 0x61, 0x14, 0x25, 0x0c, 0x50}).diagnostics.empty(),
          "labyrinth display oracle should load");
  calculator.set_register("0", std::to_string(row));
  calculator.set_register("1", number_literal(packed));
  start(calculator, "labyrinth display oracle");
  return calculator.display_text();
}

struct Scenario {
  const char* name;
  int room;
  int energy;
  int command;
  int next_row;
  int next_room;
  bool victory = false;
  int row = 4;
};

// Isolate the original subroutine. On entry 81 doubles as a recall of R6
// (the upper bound) and the target byte of the preceding loop instruction.
void check_original_movement() {
  std::ifstream listing("games/adventure/labyrinth777.txt");
  require(static_cast<bool>(listing), "the original labyrinth777 listing should be readable");
  const std::map<std::string, int> opcodes_by_name{
      {"66", 0x66}, {"Кmax", 0x36}, {"FВx", 0x0f}, {"-", 0x11}, {"КЗН", 0x32}};
  std::vector<int> code{0x60}; // Supply the candidate in X.
  for (std::string line; std::getline(listing, line);) {
    std::istringstream row(line);
    std::string address, mnemonic;
    if (!(row >> address >> mnemonic) || address < "81" || address > "86")
      continue;
    require(address == std::to_string(80 + code.size()), "unexpected movement cell " + address);
    require(opcodes_by_name.contains(mnemonic), "unexpected movement command " + mnemonic);
    code.push_back(opcodes_by_name.at(mnemonic));
  }
  require(code.size() == 7U, "expected the six movement cells at 81..86");
  code.push_back(0x50); // Stop instead of returning to the main loop.
  for (int candidate = 0; candidate <= 8; ++candidate) {
    emulator::MK61 calculator;
    require(calculator.load_program(code).diagnostics.empty(), "movement oracle should load");
    calculator.set_register("0", std::to_string(candidate));
    calculator.set_register("6", "7");
    start(calculator, "labyrinth movement oracle");
    require(calculator.read_register("X") == std::to_string(std::clamp(candidate, 1, 7)) + ",",
            "original labyrinth777 keeps one-step moves within 1..7");
  }
}

void check_generated_exit(const CompileResult& compiled) {
  emulator::MK61 calculator({.angle_mode = "rad"});
  const auto codes = opcodes(compiled.setup_program->steps);
  require(codes.size() <= 62 && calculator.load_program(codes).diagnostics.empty(),
          "the two coordinate draws must fit the original installer size");
  start(calculator, "labyrinth777 setup");
  const auto seed = number_literal(calculator.read_register(compiled.registers.at("seed")));
  const auto exit = calculator.read_register(compiled.registers.at("exit_view"));
  // Losing the quotient in X on the second К СЧ can create an unreachable exit.
  for (int floor = 1; floor <= 7; ++floor)
    for (int row = 1; row <= 7; ++row)
      if (row_facts(seed, floor, row, 1).packed == exit)
        return;
  throw std::runtime_error("generated exit does not match any of the 49 labyrinth rows");
}

void check_scenario(const CompileResult& compiled, const Scenario& scenario,
                    const std::string& mode) {
  const std::string context = "labyrinth777 " + mode + " " + scenario.name;
  constexpr int floor = 4;
  const int row = scenario.row;
  const std::string seed = "0.1234567";
  const RowFacts before = row_facts(seed, floor, row, scenario.room);
  const int energy = scenario.energy + 1 - before.digit;
  const bool drained = energy < 0;
  const int next_row = drained ? row : scenario.next_row;
  const int next_room = drained ? scenario.room : scenario.next_room;
  const RowFacts after = row_facts(seed, floor, next_row, next_room);

  emulator::MK61 calculator({.angle_mode = "rad"});
  require(calculator.load_program(opcodes(compiled.setup_program->steps)).diagnostics.empty(),
          context + " setup should fit calculator memory");
  start(calculator, context + " setup");
  const auto set = [&](const std::string& name, const std::string& value) {
    calculator.set_register(compiled.registers.at(name), value);
  };
  const auto read = [&](const std::string& name) {
    return calculator.read_register(compiled.registers.at(name));
  };
  set("seed", seed);
  set("floor", std::to_string(floor));
  set("row", std::to_string(row));
  set("room", std::to_string(scenario.room));
  set("energy", std::to_string(scenario.energy));
  set("exit_view", scenario.victory ? number_literal(after.packed) : "9.9999999");
  set("row_view", "0");
  require(calculator.load_program(opcodes(compiled.steps)).diagnostics.empty(),
          context + " main program should fit calculator memory");
  start(calculator, context + " first prompt");
  const std::string prompt_pc = calculator.program_counter();
  require(calculator.display_text() == row_display(row, "0"),
          context + " should preserve the initial packed-row display");

  calculator.input_number(std::to_string(scenario.command), true);
  calculator.press("С/П");
  require(calculator.run_until_stable(10000, 6).stopped, context + " turn should stop");
  require(read("floor") == std::to_string(floor) + "," &&
              read("row") == std::to_string(next_row) + "," &&
              read("room") == std::to_string(next_room) + ",",
          context + " should preserve the source coordinate updates");
  require(read("energy") == std::to_string(energy) + ",",
          context + " should charge the room being left before moving");
  require(read("row_view") == (drained ? before.packed : after.packed),
          context + " should regenerate the correct row");
  if (drained || scenario.victory) {
    require(calculator.program_counter() != prompt_pc,
            context + " should reach a terminal stop rather than another prompt");
    require(calculator.display_text() == (drained ? std::to_string(energy) + "," : "0,"),
            context + " should display the loss energy or victory zero");
    return;
  }
  require(calculator.program_counter() == prompt_pc &&
              calculator.display_text() == row_display(next_row, after.packed),
          context + " should return to the packed-row input prompt");

  // A second turn exercises the return to the input screen, not just boot.
  calculator.input_number("1", true);
  calculator.press("С/П");
  require(calculator.run_until_stable(10000, 6).stopped,
          context + " inspection continuation should stop");
  if (energy + 1 - after.digit < 0) {
    require(calculator.program_counter() != prompt_pc &&
                calculator.display_text() == std::to_string(energy + 1 - after.digit) + ",",
            context + " a second exit cost can drain the remaining energy");
    return;
  }
  require(calculator.program_counter() == prompt_pc &&
              calculator.display_text() == row_display(next_row, after.packed) &&
              read("energy") == std::to_string(energy + 1 - after.digit) + "," &&
              read("floor") == std::to_string(floor) + "," &&
              read("row") == std::to_string(next_row) + "," &&
              read("room") == std::to_string(next_room) + ",",
          context + " should accept another command without losing state");
}

} // namespace

void emulator_labyrinth777_preserves_gameplay_contract() {
  check_original_movement();
  std::ifstream input("examples/labyrinth777.mkpro");
  require(static_cast<bool>(input), "labyrinth777 source should be readable");
  const std::string source((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
  const std::vector<Scenario> scenarios{
      {"right", 4, 4, 6, 4, 5},
      {"left", 4, 4, 4, 4, 3},
      {"next-row", 4, 4, 8, 5, 4},
      {"previous-row", 4, 4, 2, 3, 4},
      {"left-edge", 1, 9, 4, 4, 1},
      {"right-edge", 7, 9, 6, 4, 7},
      {"first-row", 4, 9, 2, 1, 4, false, 1},
      {"last-row", 4, 9, 8, 7, 4, false, 7},
      {"inspect", 4, 4, 1, 4, 4},
      {"no-jumper", 4, 4, 5, 4, 4},
      {"zero-energy-is-not-defeat", 1, 7, 6, 4, 2},
      {"drained-before-movement", 1, 0, 6, 4, 2},
      {"victory", 4, 4, 1, 4, 4, true},
  };
  for (const bool fast : {false, true}) {
    CompileOptions options;
    options.fast_candidate_search = fast;
    const CompileResult compiled = compile_source(source, options);
    require(compiled.implemented && compiled.diagnostics.empty() &&
                compiled.steps.size() <= 105U && compiled.setup_program.has_value(),
            "labyrinth777 should compile and initialize within stock MK-61 memory");
    require(std::count_if(compiled.optimizations.begin(), compiled.optimizations.end(),
                          [](const OptimizationReport& opt) {
                            return opt.name == "one-step-integer-clamp";
                          }) == 2,
            "both inlined sign parameters should admit the compact correction");
    check_generated_exit(compiled);
    for (const Scenario& scenario : scenarios)
      check_scenario(compiled, scenario, fast ? "fast" : "normal");
  }
}

} // namespace mkpro::tests
