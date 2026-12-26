#include "mkpro/core/compiler.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "catalog_listing.hpp"
#include "test_support.hpp"

#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace mkpro::tests {
namespace {

using emulator::MK61;

void resume(MK61& calc, const std::string& context) {
  calc.press("С/П");
  require(calc.run_until_stable(1000, 8).stopped, context + ": no stop");
}

void start(MK61& calc, const std::vector<int>& codes, const std::string& context) {
  require(calc.load_program(codes).diagnostics.empty(), context + ": load failed");
  calc.press("В/О");
  resume(calc, context);
}

int play(const std::vector<int>& original, const CompileResult& program,
         std::string_view moves, bool zero_seed = false) {
  MK61 reference, port;
  for (const char reg : std::string_view("0123456789abcd"))
    reference.set_register(std::string(1, reg), "0");
  reference.input_number("0.1234", true).press_sequence({"X→П", "В↑"});

  std::vector<int> setup, main;
  for (const auto& step : program.setup_program->steps)
    setup.push_back(step.opcode);
  for (const auto& step : program.steps)
    main.push_back(step.opcode);
  start(port, setup, "setup");
  // A zero fractional result makes ВП 9 start a new mantissa on the next draw.
  const auto& seed_reg = program.registers.at("seed");
  if (zero_seed) {
    reference.set_register("e", "0");
    port.set_register(seed_reg, "0");
  }
  start(reference, original, "catalogue");
  start(port, main, "main");

  int score = 0;
  std::string trace;
  const auto compare_prompt = [&] {
    const auto expected = std::to_string(score * 1000) + ",";
    require(reference.display_text() == expected && port.display_text() == expected,
            trace + ": expected score " + expected + " got " +
                reference.display_text() + " / " + port.display_text());
    const auto seed = reference.read_register("e");
    const auto actual = port.read_register(seed_reg);
    require(seed == actual, trace + ": generator diverged: " + seed + " / " + actual);
  };
  compare_prompt();
  for (const char move : moves) {
    trace += move;
    // The catalogue listing commits R9 before seeing the player's input.
    const auto prediction = reference.read_register("9");
    for (auto* calc : {&reference, &port}) {
      calc->press(std::string(1, move));
      resume(*calc, trace);
    }
    if (move != '0' && move != '1') {
      --score;
    } else {
      require((prediction == "0," || prediction == "1,") &&
                  reference.display_text() == prediction && port.display_text() == prediction,
              trace + ": expected forecast " + prediction + " got " +
                  reference.display_text() + " / " + port.display_text());
      score += prediction.front() == move ? -1 : 1;
      for (auto* calc : {&reference, &port}) {
        if (trace.size() % 2 == 0) {
          calc->press("↔");
          require(calc->display_text() == std::string(1, move) + ",",
                  trace + ": exchange did not reveal the player's move: " +
                      calc->display_text());
        }
        resume(*calc, trace);
      }
    }
    compare_prompt();
  }
  return score;
}

}  // namespace

void emulator_chet_nechet_reference_and_source_contract() {
  const auto original =
      catalog::parse_reference_listing("games/logic/chet-nechet-3-modern.txt");
  require(original.size() == 105U, "ChetNechet3 reference must fill 00..A4");
  std::ifstream input("examples/chet-nechet-3.mkpro");
  require(input.good(), "cannot open ChetNechet3 example");
  const std::string source{std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>()};
  const auto program = compile_source(source, CompileOptions{});
  require(program.implemented && program.setup_program.has_value(),
          "ChetNechet3 failed to compile");
  require(program.steps.size() <= 102U && program.setup_program->steps.size() <= 27U,
          "ChetNechet3 main/setup grew beyond 102/27 cells");

  // 00010111 visits all eight histories. Repeat to exercise ties, weak and
  // strong preferences. The first two invalid moves must not advance the RNG.
  require(play(original, program, "29000101110001011100010111") == -6,
          "ChetNechet3 history or penalty changed");
  // Players track the two limits themselves; neither should end the loop.
  require(play(original, program, "10001100101") == 11, "ChetNechet3 winning streak");
  require(play(original, program, "00000000000") == -11, "ChetNechet3 losing streak");
  play(original, program, "011", true);
}

}  // namespace mkpro::tests
