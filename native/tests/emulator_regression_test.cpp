#include "example_input_contract.hpp"
#include "mkpro/compiler.hpp"
#include "mkpro/core/format.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::tests {

namespace {

std::string read_text(const std::filesystem::path& path) {
  std::ifstream input(path);
  if (!input)
    throw std::runtime_error("cannot read fixture: " + path.string());
  std::ostringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

std::vector<int> step_opcodes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> codes;
  codes.reserve(steps.size());
  for (const ResolvedStep& step : steps)
    codes.push_back(step.opcode);
  return codes;
}

std::filesystem::path resolve_fixture_argument(const std::string& argument,
                                               const std::filesystem::path& default_directory) {
  std::filesystem::path path(argument);
  if (path.is_absolute())
    return path;
  const std::filesystem::path root = std::filesystem::current_path();
  if (path.has_parent_path())
    return root / path;
  return root / default_directory / path;
}

bool has_optimization(const CompileResult& result, const std::string& name) {
  return std::ranges::any_of(result.optimizations, [&](const OptimizationReport& item) {
    return item.name == name;
  });
}

bool diagnostics_contain(const CompileResult& result, const std::string& needle) {
  return std::ranges::any_of(result.diagnostics, [&](const Diagnostic& diagnostic) {
    return diagnostic.message.find(needle) != std::string::npos;
  });
}

std::string compact(std::string text) {
  text.erase(std::remove_if(text.begin(), text.end(),
                            [](unsigned char ch) {
                              return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r';
                            }),
             text.end());
  return text;
}

bool display_is_number(const std::string& display, const std::string& value) {
  const std::string text = compact(display);
  return text == value || text == value + "," || text == value + ".";
}

int read_integer_register(emulator::MK61& calc, const std::string& register_name) {
  return std::stoi(calc.read_register(register_name));
}

std::string require_register(const CompileResult& result, const std::string& name) {
  const auto it = result.registers.find(name);
  require(it != result.registers.end(), "missing register for " + name);
  return it->second;
}

struct Scenario {
  std::string name;
  std::string example;
  std::map<std::string, std::string> registers;
  std::vector<std::string> keys;
  bool expect_stop = true;
  std::string expect_display_number;
  int max_frames = 400;
};

void run_scenario(const Scenario& scenario) {
  const std::filesystem::path root = std::filesystem::current_path();
  const CompileResult result = compile_source(read_text(root / "examples" / scenario.example));
  require(result.implemented, "scenario should compile: " + scenario.name);
  emulator::MK61 calc;
  const emulator::ProgramLoadResult loaded = calc.load_program(step_opcodes(result.steps));
  require(loaded.diagnostics.empty(), "scenario should load: " + scenario.name);
  for (const auto& [reg, value] : scenario.registers)
    calc.set_register(reg, value);
  calc.press_sequence(scenario.keys);
  const emulator::RunResult run = calc.run_until_stable(scenario.max_frames, 5);
  require(run.stopped == scenario.expect_stop, "scenario stopped state mismatch: " + scenario.name);
  if (!scenario.expect_display_number.empty()) {
    require(display_is_number(calc.display_text(), scenario.expect_display_number),
            "scenario display mismatch: " + scenario.name + ", got " + calc.display_text());
  }
}

} // namespace

void emulator_regression_opcode_and_stop_flow_matches_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  {
    const OpcodeInfo* opcode = find_opcode_name("FBx");
    require(opcode != nullptr && opcode->code == 0x0f,
            "Anvarov Latin FBx spelling should parse as F Вx");
  }

  {
    emulator::MK61 calc;
    const emulator::ProgramLoadResult loaded = calc.load_program({0x50, 0x50, 0x50});
    require(loaded.diagnostics.empty(), "consecutive stop program should load");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(300, 6).stopped, "first consecutive stop should stabilize");
    require(calc.program_counter() == "01",
            "first consecutive stop should leave PC at the next command, got " +
                calc.program_counter());
    calc.press("С/П");
    require(calc.run_until_stable(300, 6).stopped, "second consecutive stop should stabilize");
    require(calc.program_counter() == "02",
            "second consecutive stop should leave PC at the next command, got " +
                calc.program_counter());
  }

  // A first-cell splice has already opened exponent entry. A second VP
  // changes an all-zero mantissa into one, even though the nonzero cases
  // happen to look equivalent.
  {
    const auto observe = [](const std::string& body, const std::string& leader,
                            bool repeat_exponent_entry) {
      std::vector<int> codes{0x64, 0x62, 0x14, 0x54, 0x0c};
      if (repeat_exponent_entry) codes.push_back(0x0c);
      codes.push_back(static_cast<int>(body.size()) - 2);
      codes.push_back(0x50);
      emulator::MK61 calc;
      require(calc.load_program(codes).diagnostics.empty(), "zero-leader splice must load");
      calc.set_register("2", body).set_register("4", leader);
      calc.press_sequence({"В/О", "С/П"});
      require(calc.run_until_stable(500, 5).stopped, "zero-leader splice must stop");
      std::vector<std::string> result{calc.display_text()};
      for (const char* reg : {"x", "y", "z", "t", "x1"})
        result.push_back(calc.read_register(reg));
      calc.press(".");
      result.push_back(calc.display_text());
      return result;
    };
    for (const std::string body : {"9.0", "9.12", "9.2345678", "9.-3"}) {
      for (const std::string leader : {"0", "1", "9", "-", "L", "С", "Г", "Е"}) {
        const auto single = observe(body, leader, false);
        const auto repeated = observe(body, leader, true);
        if (body == "9.0" && leader == "0") {
          require(single.front() == "0," && repeated.front() == "10,",
                  "reentering VP must expose the zero-to-one mantissa hazard");
          require(std::equal(single.begin() + 2, single.end() - 1, repeated.begin() + 2),
                  "correcting the zero leader must preserve Y/Z/T and physical X1");
          require(single.back() == "0,", "decimal entry after a zero screen must remain zero");
        } else {
          require(single == repeated,
                  "single exponent entry must preserve digits, video cells and hidden state");
        }
      }
    }
  }
}

void emulator_regression_example_loads(const std::string& example_file) {
  // Traceability: tests/emulator/regression.test.ts
  const std::filesystem::path file = resolve_fixture_argument(example_file, "examples");
  const CompileResult result = compile_source(read_text(file), example_options(file));
  require(result.implemented, "example should compile for emulator loading: " + file.string() +
              " (" + std::to_string(result.steps.size()) + " cells)" +
              (result.diagnostics.empty() ? "" : ": " + result.diagnostics.front().message));
  const std::vector<int> codes = step_opcodes(result.steps);
  emulator::MK61 calc;
  const emulator::ProgramLoadResult loaded = calc.load_program(codes);
  require(loaded.diagnostics.empty(),
          "example should load into emulator without diagnostics: " + file.string() +
              (loaded.diagnostics.empty() ? "" : ": " + loaded.diagnostics.front()));
  require(calc.read_program_codes(static_cast<int>(codes.size())) == codes,
          "example program memory should round-trip after load: " + file.string());

  if (file.filename() == "giants-country.mkpro") {
    // Source-level state oracle, independent of register allocation and byte
    // layout. Cover suspended encounters, both replies, floor wrap and death.
    int deaths = 0;
    int encounters = 0;
    int moves = 0;
    for (long long initial_plans : {81763221LL, 7777777LL, 0LL}) {
      emulator::MK61 play({.angle_mode = "grad"});
      require(play.load_program(codes).diagnostics.empty(),
              "giants-country gameplay must load into the stock ROM");
      const auto& plans_register = result.registers.at("plans");
      for (const auto& preload : result.preloads)
        if (preload.register_name != plans_register)
          play.set_register(preload.register_name, preload.value);
      play.set_register(plans_register, std::to_string(initial_plans));
      play.press_sequence({"В/О", "С/П"});
      require(play.run_until_stable(4000, 6).stopped,
              "giants-country must reach its initial hall display");
      const auto hall_display = play.display_text();
      long long plans = initial_plans;
      int floor = 1, slot = 1, strength = 40, score = 0;
      const auto numeric = [&](const std::string& reg) {
        auto text = play.read_register(reg);
        std::replace(text.begin(), text.end(), ',', '.');
        return std::stod(text);
      };
      const auto value = [&](const std::string& name) {
        return numeric(result.registers.at(name));
      };
      const auto submit = [&](int command) {
        play.input_number(std::to_string(command), true).press("С/П");
        require(play.run_until_stable(10000, 6).stopped,
                "giants-country must complete every command");
      };
      bool dead = false;
      for (int turn = 0; turn < 80; ++turn) {
        const int action = turn % 5 == 0 ? 0 : 1;
        int tile = 0;
        if (action == 0) {
          floor = floor % 3 + 1;
          strength -= floor;
        } else {
          --strength;
          long long divisor = 1;
          for (int i = 1; i < slot && i < 10; ++i) divisor *= 10;
          tile = slot > 9 ? 0 : static_cast<int>((plans / divisor) % 10);
          if (tile == 8) strength -= 7;
        }
        submit(action);
        if (action != 0 && tile != 0 && tile != 8) {
          ++encounters;
          require(numeric("x") == tile && numeric("y") == 70000008,
                  "giants-country must retain its encounter display and preview");
          const bool correct = initial_plans == 7777777LL || slot % 3 != 0;
          if (correct) {
            if (tile == 1) {
              floor = floor % 3 + 1;
              strength += floor;
            } else {
              score += tile - 2;
              strength += 4 - tile;
              if (tile == 7) {
                --strength;
                ++score;
              }
            }
            long long divisor = 1;
            for (int i = 1; i < slot; ++i) divisor *= 10;
            plans -= static_cast<long long>(tile) * divisor;
          } else {
            strength -= tile;
            if (tile == 7) --strength;
          }
          submit(correct ? tile : 9);
        }
        if (action != 0 && tile != 8) ++slot;
        ++moves;
        if (strength <= 0) {
          require(value("score") == score &&
                      compact(play.display_text()).find("ЕГГ") != std::string::npos,
                  "giants-country must expose the final score at its death stop");
          dead = true;
          ++deaths;
          break;
        }
        require(play.display_text() == hall_display &&
                    value("strength") == strength && value("slot") == slot &&
                    value("floor") == floor && value("score") == score &&
                    value("plans") == static_cast<double>(plans),
                "giants-country must preserve source state across hall continuations");
      }
      require(dead, "giants-country gameplay fixture must reach a terminal death");
    }
    require(moves == 55 && encounters == 14 && deaths == 3,
            "giants-country gameplay coverage must include all scripted paths");
  }

  if (file.filename() == "dangerous-loading.mkpro") {
    // Boot-only checks missed an empty-stack return reached only by wait().
    // Validate UI against source state after both explicit and default commands.
    emulator::MK61 play({.angle_mode = "grad"});
    require(play.load_program(codes).diagnostics.empty(),
            "dangerous-loading turn contract must load");
    for (const auto& preload : result.preloads)
      play.set_register(preload.register_name, preload.value);
    const auto numeric = [](std::string value) {
      std::replace(value.begin(), value.end(), ',', '.');
      return std::stod(value);
    };
    const auto value = [&](const std::string& name) {
      return numeric(play.read_register(result.registers.at(name)));
    };
    play.press_sequence({"В/О", "С/П"});
    for (const auto& [command, boat] :
         std::vector<std::pair<std::string, int>>{
             {"", 8}, {"5", 8}, {"4", 7}, {"6", 8}, {"0", 8}, {"5", 8}}) {
      if (!command.empty()) {
        // Keep this a return/UI test, independent of the next random attack.
        play.set_register(result.registers.at("threat"), "1");
        play.input_number(command, true).press("С/П");
      }
      require(play.run_until_stable(2000, 5).stopped,
              "dangerous-loading must complete command " + command);
      require(value("boat") == boat && value("cargo_left") == 9 &&
                  value("boats_left") == 3 && value("threat") >= 1 &&
                  value("threat") <= 8,
              "dangerous-loading must preserve state across move and wait continuations");
      const double expected = 9000 + 100 * boat + 10 * value("threat") + 3;
      require(numeric(play.display_text()) == expected,
              "dangerous-loading wait must restart the whole display: expected " +
                  std::to_string(expected) + ", got " + play.display_text());
    }
  }
}

void emulator_regression_pending_optimizer_source_stays_before_loading(
    const std::string& source_file) {
  // Traceability: tests/emulator/regression.test.ts
  const std::filesystem::path file =
      resolve_fixture_argument(source_file, "examples/pending-optimizer");
  CompileOptions options;
  options.budget = 999;
  const CompileResult result = compile_source(read_text(file), options);
  require(!diagnostics_contain(result, "real rule lowerers before code generation"),
          "pending optimizer should stay before emulator loading: " + file.string());
}

void emulator_regression_basic_scenario_matches_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  run_scenario({
      .name = "basic input/show/halt cycle",
      .example = "basic.mkpro",
      .keys = {"В/О", "С/П", "3", "С/П", "4", "С/П", "С/П"},
      .expect_display_number = "7",
  });
}

void emulator_regression_boot_scenarios_match_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  run_scenario({
      .name = "lunar accepts initial state",
      .example = "lunar.mkpro",
      .registers = {{"2", "100"}, {"3", "500"}, {"4", "5"}},
      .keys = {"В/О", "С/П"},
  });
  run_scenario({
      .name = "tiny-game boots",
      .example = "tiny-game.mkpro",
      .keys = {"В/О", "С/П"},
  });
  run_scenario({
      .name = "human boots",
      .example = "human.mkpro",
      .keys = {"В/О", "С/П"},
  });
}

void emulator_regression_human_paths_match_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  run_scenario({
      .name = "human train path",
      .example = "human.mkpro",
      .registers = {{"1", "0"}, {"2", "5"}},
      .keys = {"В/О", "С/П", "2", "С/П", "С/П"},
  });
  run_scenario({
      .name = "human spend path",
      .example = "human.mkpro",
      .registers = {{"1", "3"}, {"2", "5"}},
      .keys = {"В/О", "С/П", "8", "С/П", "С/П"},
  });
}

void emulator_regression_tiny_game_drain_path_matches_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  run_scenario({
      .name = "tiny-game drain path",
      .example = "tiny-game.mkpro",
      .registers = {{"0", "80000078"}, {"2", "8"}},
      .keys = {"В/О", "С/П", "4", "С/П", "С/П"},
  });
}

void emulator_regression_stack_stop_risk_matches_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  const std::string source = R"mkpro(
program StackStopRiskProbe {
  state {
    stake_value: counter 0..99 = 2
    fight_entry: counter 0..99 = 0
    result: counter 0..99 = 0
  }

  loop {
    result = robber_fight(stake_value)
    halt(result)
  }

  fn robber_fight(stake) {
    pause(stake)
    fight_entry = read()
    return int(stake * (1 + sin(fight_entry)))
  }
}
)mkpro";
  CompileOptions options;
  options.analysis = true;
  options.budget = 999;
  const CompileResult result = compile_source(source, options);
  require(result.implemented, "cave robber stack-stop probe should compile");
  require(has_optimization(result, "show-read-stack-stop-risk-lowering"),
          "cave robber stack-stop probe should report TS optimization");

  auto run_choice = [&](const std::vector<std::string>& keys) {
    emulator::MK61 calc;
    const emulator::ProgramLoadResult loaded = calc.load_program(step_opcodes(result.steps));
    require(loaded.diagnostics.empty(), "cave robber probe should load");
    for (const PreloadReport& preload : result.preloads)
      calc.set_register(preload.register_name, preload.value);
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(500, 6).stopped, "cave robber probe should stop on stake");
    require(display_is_number(calc.display_text(), "2"), "cave robber probe should display stake");
    calc.press_sequence(keys);
    require(calc.run_until_stable(500, 6).stopped, "cave robber probe should stop after choice");
    return calc.display_text();
  };

  require(display_is_number(run_choice({"0", "С/П"}), "2"),
          "cave robber zero choice should keep stake");
  require(display_is_number(run_choice({"В↑", "С/П"}), "3"),
          "cave robber stack choice should avoid fresh random draw");
}

void emulator_regression_cos_stack_stop_matches_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  const std::string source = R"mkpro(
program StakeCosProbe {
  state {
    stake_value: counter 0..99 = 2
    result: counter 0..99 = 0
  }

  loop {
    result = robber_fight(stake_value)
    halt(result)
  }

  fn robber_fight(stake) {
    pause(stake)
    return int(stake * (1 + cos(read())))
  }
}
)mkpro";
  CompileOptions options;
  options.analysis = true;
  options.budget = 999;
  const CompileResult result = compile_source(source, options);
  require(result.implemented, "cos stack-stop probe should compile");
  require(has_optimization(result, "x-param-stack-stop-risk-inline"),
          "cos stack-stop probe should report inline TS optimization");
  require(!has_optimization(result, "x-param-stack-stop-risk-read"),
          "cos stack-stop probe should not report read fallback optimization");

  emulator::MK61 calc;
  const emulator::ProgramLoadResult loaded = calc.load_program(step_opcodes(result.steps));
  require(loaded.diagnostics.empty(), "cos stack-stop probe should load");
  for (const PreloadReport& preload : result.preloads)
    calc.set_register(preload.register_name, preload.value);
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(500, 6).stopped, "cos stack-stop probe should stop on stake");
  require(display_is_number(calc.display_text(), "2"), "cos stack-stop probe should display stake");
  calc.press_sequence({"0", "С/П"});
  require(calc.run_until_stable(500, 6).stopped, "cos stack-stop probe should stop after input");
  require(display_is_number(calc.display_text(), "4"), "cos stack-stop zero input should return 4");
}

void emulator_regression_resource_underflow_matches_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  const std::string source = R"mkpro(
program ResourceUnderflowProbe {
  state {
    food: counter 0..9 = 0
  }

  loop {
    food--
    if food < 0 {
      halt("ЕГГ0Г")
    }
    halt(food)
  }
}
)mkpro";
  CompileOptions options;
  options.analysis = true;
  options.budget = 999;
  const CompileResult result = compile_source(source, options);
  require(result.implemented, "resource underflow probe should compile");
  require(has_optimization(result, "decrement-underflow-domain-guard"),
          "resource underflow probe should report TS optimization");
  const std::string food_register = require_register(result, "food");

  auto run_with_food = [&](const std::string& food) {
    emulator::MK61 calc;
    const emulator::ProgramLoadResult loaded = calc.load_program(step_opcodes(result.steps));
    require(loaded.diagnostics.empty(), "resource underflow probe should load");
    calc.set_register(food_register, food);
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(500, 6).stopped, "resource underflow probe should stop");
    return calc.display_text();
  };

  require(display_is_number(run_with_food("2"), "1"),
          "resource underflow should decrement positive food");
  require(compact(run_with_food("0")).find("ЕГГ") != std::string::npos,
          "resource underflow should stop with error after exhaustion");
}

void emulator_regression_wumpus_setup_matches_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  const std::filesystem::path root = std::filesystem::current_path();
  CompileOptions options;
  options.analysis = true;
  options.budget = 999;
  const CompileResult result =
      compile_source(read_text(root / "examples" / "wumpus.mkpro"), options);
  require(result.implemented, "wumpus setup regression should compile");
  for (const auto& [name, allocated_register] : result.registers) {
    (void)allocated_register;
    require(!name.starts_with("__const_"),
            "wumpus public register report should not expose internal constant " + name);
  }
  require(result.setup_program.has_value(), "wumpus should expose setup program");
  require(result.steps.size() <= 105, "wumpus main program should fit");

  emulator::MK61 calc;
  const emulator::ProgramLoadResult setup_loaded =
      calc.load_program(step_opcodes(result.setup_program->steps));
  require(setup_loaded.diagnostics.empty(), "wumpus setup should load");
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(1000, 8).stopped, "wumpus setup should stop");

  for (const std::string& field :
       {"wumpus", "hazard_pit_1", "hazard_pit_2", "hazard_bat_1", "hazard_bat_2"}) {
    const int value = read_integer_register(calc, require_register(result, field));
    require(value >= 1, "wumpus setup field should be >= 1: " + field);
    require(value <= 20, "wumpus setup field should be <= 20: " + field);
  }

  const emulator::ProgramLoadResult main_loaded = calc.load_program(step_opcodes(result.steps));
  require(main_loaded.diagnostics.empty(), "wumpus main program should load after setup");
}

void emulator_regression_wumpus_arrow_exhaustion_matches_typescript_contract() {
  // Traceability: tests/emulator/regression.test.ts
  const std::filesystem::path root = std::filesystem::current_path();
  CompileOptions options;
  options.analysis = true;
  options.budget = 999;
  const CompileResult result =
      compile_source(read_text(root / "examples" / "wumpus.mkpro"), options);
  require(result.implemented, "wumpus arrow regression should compile");

  emulator::MK61 calc;
  const emulator::ProgramLoadResult loaded = calc.load_program(step_opcodes(result.steps));
  require(loaded.diagnostics.empty(), "wumpus arrow regression should load");

  const std::string room_register = require_register(result, "room");
  const std::string target_register = require_register(result, "target");
  const std::string arrows_register = require_register(result, "arrows");
  const std::string clue_register = require_register(result, "clue");
  const std::string wumpus_register = require_register(result, "wumpus");
  const std::string pit_1_register = require_register(result, "hazard_pit_1");
  const std::string pit_2_register = require_register(result, "hazard_pit_2");
  const std::string bat_1_register = require_register(result, "hazard_bat_1");
  const std::string bat_2_register = require_register(result, "hazard_bat_2");

  const std::set<std::string> state_registers = {
      room_register,   target_register, arrows_register, clue_register,  wumpus_register,
      pit_1_register,  pit_2_register,  bat_1_register,  bat_2_register,
  };
  for (const PreloadReport& preload : result.preloads) {
    if (!state_registers.contains(preload.register_name))
      calc.set_register(preload.register_name, preload.value);
  }

  calc.set_register(room_register, "1");
  calc.set_register(target_register, "0");
  calc.set_register(arrows_register, "5");
  calc.set_register(clue_register, "0");
  calc.set_register(wumpus_register, "10");
  calc.set_register(pit_1_register, "15");
  calc.set_register(pit_2_register, "16");
  calc.set_register(bat_1_register, "18");
  calc.set_register(bat_2_register, "19");

  auto shoot_miss = [&]() {
    calc.press("С/П");
    require(calc.run_until_stable(800, 6).stopped,
            "wumpus should stop on its clue before accepting a shot");
    require(display_is_number(calc.display_text(),
                              std::to_string(read_integer_register(calc, clue_register))),
            "wumpus clue stop must display the current clue");
    calc.input_number("5", true);
    calc.press("/-/");
    calc.press("С/П");
    require(calc.run_until_stable(1500, 6).stopped,
            "wumpus should finish each shot at a prompt or terminal result");
    return compact(calc.display_text());
  };

  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(800, 6).stopped,
          "wumpus should reach its initial room/arrows stop");
  require(display_is_number(calc.display_text(), "1,5") &&
              read_integer_register(calc, room_register) == 1 &&
              read_integer_register(calc, arrows_register) == 5,
          "wumpus should initially show room 1 and five arrows, got " +
              compact(calc.display_text()));

  bool died = false;
  for (int shot = 1; shot <= 6 && !died; ++shot) {
    const std::string display = shoot_miss();
    require(read_integer_register(calc, arrows_register) == 5 - shot,
            "each missed shot must consume exactly one arrow");
    if (shot < 5)
      require(display_is_number(display, "1," + std::to_string(5 - shot)),
              "a missed shot must return to the room/arrows prompt");
    else
      require(display.find("Г") != std::string::npos,
              "zero arrows must reach the terminal error, not an adjacent procedure");
    if (display.find("Г") != std::string::npos) {
      require(shot == 5, "wumpus should die on the fifth missed arrow, got shot " +
                             std::to_string(shot) + " with display " + display +
                             ", arrows=" + compact(calc.read_register(arrows_register)) +
                             ", room=" + compact(calc.read_register(room_register)) +
                             ", wumpus=" + compact(calc.read_register(wumpus_register)));
      died = true;
    }
  }
  require(died, "wumpus arrow exhaustion should eventually kill the player");
}

} // namespace mkpro::tests
