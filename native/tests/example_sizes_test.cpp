#include "control_flow_test_support.hpp"
#include "example_input_contract.hpp"
#include "mkpro/compiler.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/packed_bcd_popcount.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"
#include "example_selection.hpp"
#include "tic_tac_toe_4x4_opening_reference.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace mkpro::tests {

namespace {

std::string read_file(const std::filesystem::path& path) {
  std::ifstream input(path);
  if (!input)
    throw std::runtime_error("cannot read fixture: " + path.string());
  std::ostringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

// A shorter decay routine used to discard the original operand before the
// final subtraction. Even a well-defended front would lose on the first turn.
void require_first_round(const CompileResult& result) {
  emulator::MK61 calc({.extended = true, .angle_mode = "grad"});
  const auto load = [&](const std::vector<ResolvedStep>& steps) {
    std::vector<int> codes;
    for (const auto& step : steps)
      codes.push_back(step.opcode);
    require(calc.load_program(codes).diagnostics.empty(), "load Rambo III");
    calc.press("В/О");
  };
  const auto resume = [&] {
    calc.press("С/П");
    require(calc.run_until_stable(5000, 6).stopped, "Rambo III must pause for input");
    return calc.display_text();
  };
  require(result.setup_program.has_value(), "Rambo III needs its initial bank and seed");
  load(result.setup_program->steps);
  resume();
  load(result.steps);
  require(resume() == "25," && resume() == "1,", "show time and the first front");
  for (const auto* expected : {"2,", "3,", "24,"}) {
    calc.input_number("5000");
    require(resume() == expected, "defend all three fronts and advance the turn");
  }
}

void require_raja_yoga_moves(const CompileResult& result) {
  require(result.setup_program.has_value(), "Raja Yoga must initialize the life line");
  const auto start = [&] {
    emulator::MK61 calc({.extended = true, .angle_mode = "grad"});
    control_flow::run_listing(calc, result.setup_program->steps, "Raja Yoga setup");
    control_flow::run_listing(calc, result.steps, "Raja Yoga first turn");
    require(calc.display_text() == "160267,", "start at the right edge with 16 goals left");
    return calc;
  };
  auto calc = start();
  const auto resume = [&] {
    calc.press("С/П");
    require(calc.run_until_stable(2000, 6).stopped, "Raja Yoga must stop after a move");
  };
  const auto play = [&](std::initializer_list<int> efforts) {
    for (const int effort : efforts) {
      calc.input_number(std::to_string(std::abs(effort)), true);
      if (effort < 0)
        calc.press("/-/");
      resume();
    }
    return calc.display_text();
  };

  // Replay both halves of all eight stages with Anvarov's example seed.
  // The old port always lost on the seventh valid move, even on a clear path.
  require(play({-2}) == "152017,", "a goal resets age and redraws Laziness");
  require(play({-1, 3}) == "140357,", "the second goal completes stage one");
  require(play({-3, 3, -3, -3, 1, 3}) == "122047,", "survive stage two");
  require(play({2, 0, 0, -2, -3}) == "105247,", "survive stage three");
  require(play({3, 0, -1, 3}) == "80267,", "survive stage four");
  require(play({-2, 1, 1, -3}) == "63447,", "survive stage five");
  require(play({1, 1, -3, 1, 3}) == "40327,", "survive stage six");
  require(play({0, -3, 2}) == "21537,", "survive stage seven");
  require(play({0, 1, -3, -2, 3}) == "35,", "all 16 goals must yield the move count");

  calc = start();
  require(play({4}) == "160267,", "out-of-range effort must leave the board unchanged");
  calc.input_number("1.5", true);
  resume();
  require(calc.display_text() == "160267," &&
              calc.read_register(result.registers.at("moves")) == "3,",
          "both rejected inputs must count without advancing age or Laziness");
  require(play({3}) == "160256,", "crossing the edge must cost a turn in place");

  calc = start();
  require(play({-3, -2}) == "-999,", "landing on Laziness must lose");
  calc = start();
  require(play({-2, 2}) == "-999,", "Laziness can catch the adept even on the goal");
  calc = start();
  require(play({-2, -1, -3}) == "-999,", "landing on Old Age must lose");
  calc = start();
  require(play({-2, -1, -2}) == "-999,", "advancing Old Age can catch the adept");
  calc = start();
  require(play({0, 0, 0, 0, 0, -3, -1}) == "164230,", "Old Age can reach the right edge");
  require(play({-1}) == "-999,", "the next move must lose when Old Age leaves the board");
}

emulator::MK61 start_board_game(const CompileResult& result, const std::string& game,
                                const std::string& count = {}) {
  emulator::MK61 calc({.extended = true, .angle_mode = "grad"});
  require(result.setup_program.has_value(), game + " needs setup");
  if (!count.empty())
    calc.input_number(count, true);
  control_flow::run_listing(calc, result.setup_program->steps, game + " setup");
  control_flow::run_listing(calc, result.steps, game + " first turn");
  return calc;
}

std::string play_board_turn(emulator::MK61& calc, int key) {
  calc.input_number(std::to_string(std::abs(key)), true);
  if (key < 0)
    calc.press("/-/");
  calc.press("С/П");
  require(calc.run_until_stable(2000, 6).stopped, "board game must stop after each reply");
  return calc.display_text();
}

void require_sea_battle_shots(const CompileResult& result) {
  // Exercise setup and the actual keyboard protocol. Patching the fleet
  // register here used to hide a game that started without any targets.
  auto calc = start_board_game(result, "Sea Battle", "3");
  const auto shot = [](const std::string& text) {
    return text.size() >= 2 && text.size() <= 3 && text.back() == ',' &&
           text.find_first_not_of("0123456789") == text.size() - 1;
  };
  require(shot(calc.display_text()), "the calculator must open with a square in 00..99");
  int left = 3;
  for (int cell = 0; cell < 100; ++cell) {
    const auto report = play_board_turn(calc, cell);
    if (shot(report))
      continue;
    if (--left == 0) {
      require(report == "-8,СЕС6-L-", "the third hit must win the game");
      break;
    }
    require(report == "-" + std::to_string(left) + ",", "a hit must show the remaining fleet");
    require(shot(play_board_turn(calc, cell)), "a repeated shot must miss the cleared square");
  }
  require(left == 0, "all ships must be reachable on the keyboard");
  calc = start_board_game(result, "Sea Battle", "3");
  require(shot(play_board_turn(calc, -1)) && shot(play_board_turn(calc, -1)) &&
              play_board_turn(calc, -1) == "33333331,",
          "three negative replies must win for the calculator");
  calc = start_board_game(result, "Sea Battle", "99");
  require(shot(calc.display_text()), "the largest fleet must finish setup");
}

void require_river_battle_shots(const CompileResult& result) {
  auto calc = start_board_game(result, "River Battle");
  require(calc.display_text() == "70,", "seven shells and no previous hit");
  std::vector<int> fleet;
  for (int i = 0; i < 5; ++i) {
    const auto value = calc.read_register(result.registers.at("__coord_list_fleet_" + std::to_string(i)));
    const int cell = std::stoi(value);
    require(cell >= 0 && cell <= 9 && std::find(fleet.begin(), fleet.end(), cell) == fleet.end(),
            "a one-row random_unique fleet needs five distinct single digits");
    fleet.push_back(cell);
  }
  int miss = 0;
  while (std::find(fleet.begin(), fleet.end(), miss) != fleet.end())
    ++miss;
  const auto fire = [&](int cell, int shells, int hit) {
    const auto reply = play_board_turn(calc, cell);
    require(reply.size() == 2 && reply.back() == ',', "a return shot must be a single digit");
    require(play_board_turn(calc, 0) == std::to_string(10 * shells + hit) + ",",
            "the report must reflect the shot that was just resolved");
  };
  fire(miss, 6, 0);
  fire(miss, 5, 0);
  for (int i = 0; i < 4; ++i)
    fire(fleet.at(static_cast<std::size_t>(i)), 4 - i, 1);
  require(play_board_turn(calc, fleet.back()) == "9,", "the seventh shell can win");
  calc = start_board_game(result, "River Battle");
  for (int remaining = 6; remaining > 0; --remaining)
    fire(miss, remaining, 0);
  require(play_board_turn(calc, miss) == "-7,", "a seventh miss must end the game");
}

void require_mine_clues(const CompileResult& result, int first_y, int last_y) {
  auto calc = start_board_game(result, "Minesweeper");
  // Decode the four words independently of the compiler's address arithmetic.
  std::array<bool, 100> occupied{};
  for (int bank = 0; bank < 4; ++bank) {
    const auto word = calc.read_register(result.registers.at("__seg_bitplane_mines_" +
                                                            std::to_string(bank)));
    require(word.starts_with("8,") || word == "0,", "a mine bank needs an anchored mantissa");
    for (int bit = 0; bit < 25; ++bit) {
      const auto digit = static_cast<std::size_t>(2 + bit / 4);
      const int value = digit < word.size() ? word[digit] - '0' : 0;
      const int cell = 25 * bank + bit;
      const bool mine = (value & (1 << (bit % 4))) != 0;
      if (cell % 10 == 0 || cell / 10 < first_y || cell / 10 > last_y)
        require(!mine, "no mine may be placed in row padding");
      occupied.at(static_cast<std::size_t>(cell)) = mine;
    }
  }
  int checked = 0;
  int exploded = -1;
  for (const int y : {first_y, (first_y + last_y) / 2, last_y}) {
    for (const int x : {1, 2, 5, 8, 9}) {
      const int cell = 10 * y + x;
      if (occupied.at(static_cast<std::size_t>(cell))) {
        exploded = cell;
        continue;
      }
      int count = 0;
      for (int j = std::max(first_y, y - 1); j <= std::min(last_y, y + 1); ++j)
        for (int i = std::max(1, x - 1); i <= std::min(9, x + 1); ++i)
          if ((i != x || j != y) && occupied.at(static_cast<std::size_t>(10 * j + i)))
            ++count;
      require(play_board_turn(calc, cell) == std::to_string(count) + ",",
              "wrong number of neighbors at " + std::to_string(cell));
      ++checked;
    }
  }
  require(checked > 0 && exploded >= 0 && play_board_turn(calc, exploded) == "ЕГГ0Г",
          "a mine must end the game after safe probes");
}

bool has_error_diagnostic(const CompileResult& result) {
  return std::any_of(result.diagnostics.begin(), result.diagnostics.end(),
                     [](const Diagnostic& diagnostic) {
                       return diagnostic.severity == DiagnosticSeverity::Error;
                     });
}

bool has_optimization(const CompileResult& result, const std::string& name) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                     [&](const OptimizationReport& optimization) {
                       return optimization.name == name;
                     });
}

// Candidate presence, addresses and register allocation change with valid
// lowering/proof improvements. Validate the context of every reported control
// opportunity instead of requiring one obsolete candidate from a named game.
void require_selector_opportunity_context(const CompileResult& result) {
  for (const auto& opportunity : result.size_attribution.opportunities) {
    if (opportunity.variant != "fractional-constant-selector-dead-int" ||
        opportunity.blocker_kind != "indirect-address-control-use")
      continue;
    const auto& details = opportunity.details;
    for (const char* key : {
             "consumerAddress", "selectorTarget", "fractionalSelectorConsumer",
             "consumerControlKind", "fractionalSelectorSourceRegister",
             "deadIntegerSelectorCarrierRegister", "integerPartUseRole",
             "fractionalPartUseRole", "deadIntegerProofRequiredArtifact",
             "deadIntegerConsumerRegister", "requiredAction", "proofEffortPriority",
             "proofEffortReason", "sizeFirstAction"}) {
      require(details.contains(key) && !details.at(key).empty(),
              std::string("control-selector opportunity lacks proof context: ") + key);
    }
    for (const char* key : {"consumerAddress", "selectorTarget"}) {
      const auto& address = details.at(key);
      require(std::all_of(address.begin(), address.end(),
                          [](char ch) { return ch >= '0' && ch <= '9'; }),
              std::string("control-selector address must be an explicit numeric identity: ") + key);
    }
    for (const char* key : {"fractionalSelectorSourceRegister",
                            "deadIntegerSelectorCarrierRegister", "deadIntegerConsumerRegister"}) {
      const auto& reg = details.at(key);
      require(reg.size() == 1U && std::string("0123456789abcdef").find(reg) != std::string::npos,
              std::string("control-selector context must name its actual register: ") + key);
    }
    if (opportunity.candidate_steps > opportunity.current_steps) {
      require(details.at("proofEffortPriority") == "defer-until-size-positive" &&
                  details.at("proofEffortReason") == "candidate-larger-than-current-before-proof" &&
                  details.at("sizeFirstAction") == "find-size-positive-candidate-shape-before-proof",
              "a size-negative control-selector opportunity must defer expensive proof work");
    }
  }
}

void require_selector_data_opportunity_context(const CompileResult& result) {
  for (const auto& opportunity : result.size_attribution.opportunities) {
    const auto& details = opportunity.details;
    const auto failure = details.find("proofFailure");
    if (failure == details.end() || failure->second != "selector-register-used-as-data")
      continue;
    for (const char* key : {"proofFamily", "missingProof", "selectorRegister",
                             "consumerAddress", "consumerOpcodeHex",
                             "selectorDataConflictKind", "selectorDataConflictPrecision"}) {
      require(details.contains(key) && !details.at(key).empty(),
              std::string("selector/data overlap must retain its actual proof context: ") + key);
    }
    require(opportunity.blocker_kind == "static-proof-gate" &&
                details.at("proofFamily") == "indirect-flow-targets" &&
                details.at("missingProof") == "selector-register-preservation",
            "selector/data overlap must remain a proof rejection, not an accepted saving");
    require(opportunity.current_steps == static_cast<int>(result.steps.size()) &&
                opportunity.savings == opportunity.current_steps - opportunity.candidate_steps,
            "selector/data cost accounting must use the actual selected layout");
    if (details.contains("selectorDataPayloadMinPackedAccessOverheadCells")) {
      for (const char* key : {"selectorDataPayloadPackingOverheadBudgetCells",
                               "selectorDataPayloadPackingNetLowerBoundCells",
                               "estimatedCandidateStepsAfterPayloadPackingLowerBound"})
        require(details.contains(key),
                std::string("payload packing lacks lower-bound accounting: ") + key);
      const int overhead = std::stoi(details.at("selectorDataPayloadMinPackedAccessOverheadCells"));
      const int budget = std::stoi(details.at("selectorDataPayloadPackingOverheadBudgetCells"));
      const int estimate = opportunity.current_steps - budget + overhead;
      require(overhead >= 0 && budget >= 0 &&
                  std::stoi(details.at("selectorDataPayloadPackingNetLowerBoundCells")) ==
                      budget - overhead &&
                  std::stoi(details.at("estimatedCandidateStepsAfterPayloadPackingLowerBound")) ==
                      estimate && opportunity.candidate_steps == estimate,
              "payload packing must charge its complete access-cost lower bound");
    }
    if (opportunity.savings <= 0)
      require(std::none_of(result.size_attribution.next_actions.begin(),
                           result.size_attribution.next_actions.end(), [&](const auto& action) {
                             return action.best_site == opportunity.site &&
                                    action.best_variant == opportunity.variant;
                           }),
              "a nonpositive selector/data estimate must not rank as a profitable next action");
  }
}

CompileResult compile_example(const std::filesystem::path& path, const CompileOptions& options) {
  const CompileResult result = compile_source(read_file(path), options);
  require(result.implemented, "native compiler should implement example: " + path.string());
  require(!has_error_diagnostic(result), "example compile diagnostics should not include errors: " + path.string());
  if (std::getenv("MKPRO_NATIVE_EXAMPLE_SIZE_ONLY") == nullptr) {
    require_selector_opportunity_context(result);
    require_selector_data_opportunity_context(result);
  }
  return result;
}

CompileResult compile_example(const std::filesystem::path& path, bool analysis_budgeted) {
  CompileOptions options;
  if (analysis_budgeted) {
    options.analysis = true;
    options.budget = 999999;
  }
  return compile_example(path, options);
}


const SizeSelectedOptimizationReport* find_size_selected_optimization(
    const CompileResult& result, const std::string& variant) {
  const auto it = std::find_if(
      result.size_attribution.selected_optimizations.begin(),
      result.size_attribution.selected_optimizations.end(),
      [&](const SizeSelectedOptimizationReport& selected) {
        return selected.variant == variant;
      });
  return it == result.size_attribution.selected_optimizations.end() ? nullptr : &*it;
}

const SizeOpportunityReport* find_size_opportunity_detail(const CompileResult& result,
                                                          const std::string& variant,
                                                          const std::string& key,
                                                          const std::string& value) {
  const auto it = std::find_if(result.size_attribution.opportunities.begin(),
                               result.size_attribution.opportunities.end(),
                               [&](const SizeOpportunityReport& opportunity) {
                                 const auto detail = opportunity.details.find(key);
                                 return opportunity.variant == variant &&
                                        detail != opportunity.details.end() &&
                                        detail->second == value;
                               });
  return it == result.size_attribution.opportunities.end() ? nullptr : &*it;
}

const SizeHelperSummaryReport* find_size_helper(const CompileResult& result,
                                                const std::string& label) {
  const auto it = std::find_if(result.size_attribution.helpers.begin(),
                               result.size_attribution.helpers.end(),
                               [&](const SizeHelperSummaryReport& helper) {
                                 return helper.label == label;
                               });
  return it == result.size_attribution.helpers.end() ? nullptr : &*it;
}

const SizeNextActionSummaryReport* find_size_next_action(const CompileResult& result,
                                                         const std::string& source,
                                                         const std::string& action) {
  const auto it = std::find_if(result.size_attribution.next_actions.begin(),
                               result.size_attribution.next_actions.end(),
                               [&](const SizeNextActionSummaryReport& next_action) {
                                 return next_action.source == source &&
                                        next_action.action == action;
                               });
  return it == result.size_attribution.next_actions.end() ? nullptr : &*it;
}

std::vector<std::string> example_file_names(const std::filesystem::path& dir) {
  std::vector<std::string> names;
  for (const auto& entry : std::filesystem::directory_iterator(dir)) {
    if (entry.is_regular_file() && entry.path().extension() == ".mkpro")
      names.push_back(entry.path().stem().string());
  }
  std::sort(names.begin(), names.end());
  return names;
}

} // namespace

void example_sizes_match_typescript_baselines() {
  // Traceability:
  // - tests/compiler/example-sizes.test.ts
  // - tests/compiler/example-baselines.ts
  const std::map<std::string, std::size_t> EXAMPLE_BASELINE{
      {"99-bottles", 9},
      {"alaram", 66},
      {"basic", 7},
      {"cave-highlevel-baseline", 103},
      {"cave-sketch", 38},
      {"cave-treasure", 105},
      {"clock", 33}, // The incremented counter needs a value recall after D0..D6.
      {"dangerous-loading", 84},
      {"dungeon", 75},
      {"e-94-digits", 64},
      {"functions-demo", 12},
      {"fox-hunt-100", 97},
      {"fox-hunt-mk61", 65},
      {"game-100-pig", 103},
      {"giants-country", 103}, // Preserve the same indirect-counter value contract.
      {"human", 27},
      {"jack-pot", 94},
      {"labyrinth777", 102},
      {"lunar", 43},
      {"minesweeper-9x7", 66},
      {"minesweeper-9x9", 70},
      {"nekromant", 104},
      {"raja-yoga", 97},
      {"rambo-iii", 103},
      {"river-battle", 90},
      {"sea-battle", 63},
      {"teleport", 96},
      {"tic-tac-toe", 105},
      {"tic-tac-toe-4x4", 105},
      {"tiny-game", 23},
      {"treasure-hunter-2", 103},
      {"wumpus", 105},
      {"zagaday-tsifru", 104},
  };
  struct PendingSizeBaseline {
    std::size_t cells;
    int analysis_budget = 999999;
    OutputFormat output = OutputFormat::Listing;
  };
  const std::map<std::string, PendingSizeBaseline> PENDING_BASELINE{
      {"podvodnaya-lodka-lazarev", {.cells = 175}},
  };

  const std::filesystem::path root = std::filesystem::current_path();
  const std::filesystem::path examples_root = root / "examples";
  const std::filesystem::path pending_root = examples_root / "pending-optimizer";

  const std::vector<std::string> expected_examples = [&] {
    std::vector<std::string> names;
    names.reserve(EXAMPLE_BASELINE.size());
    for (const auto& entry : EXAMPLE_BASELINE)
      names.push_back(entry.first);
    return names;
  }();

  const std::vector<std::string> expected_pending = [&] {
    std::vector<std::string> names;
    names.reserve(PENDING_BASELINE.size());
    for (const auto& entry : PENDING_BASELINE)
      names.push_back(entry.first);
    return names;
  }();

  require(example_file_names(examples_root) == expected_examples,
          "native examples list should exactly match TS baseline keys");
  require(example_file_names(pending_root) == expected_pending,
          "native pending-optimizer examples list should exactly match TS baseline keys");

  const bool progress = std::getenv("MKPRO_NATIVE_EXAMPLE_PROGRESS") != nullptr;
  const bool size_only = std::getenv("MKPRO_NATIVE_EXAMPLE_SIZE_ONLY") != nullptr;
  require(example_matches_selection("tic-tac-toe", "tic-tac-toe", nullptr) &&
              !example_matches_selection("tic-tac-toe-4x4",
                                         "tic-tac-toe", nullptr) &&
              example_matches_selection("tic-tac-toe-4x4",
                                        nullptr, "tic-tac-toe") &&
              !example_matches_selection("clock", "human", "clock") &&
              example_matches_selection("clock", nullptr, nullptr),
          "exact example selection must take priority over substring filtering");
  const auto included = [&](const std::string& name, bool pending = false) {
    return example_selected(pending ? "pending-optimizer/" + name : name);
  };
  std::size_t progress_index = 0;
  const std::size_t progress_total = static_cast<std::size_t>(
      std::count_if(EXAMPLE_BASELINE.begin(), EXAMPLE_BASELINE.end(),
                    [&](const auto& entry) { return included(entry.first); }) +
      std::count_if(PENDING_BASELINE.begin(), PENDING_BASELINE.end(),
                    [&](const auto& entry) { return included(entry.first, true); }));
  require(progress_total != 0U, "no examples matched the requested size-baseline selection");
  std::string size_mismatches;
  const auto record_size_mismatch = [&](const std::string& category, const std::string& name,
                                        std::size_t expected, std::size_t actual) {
    if (progress)
      std::cerr << "[example-size-result] " << category << " " << name
                << " expected=" << expected << " actual=" << actual << std::endl;
    if (actual == expected)
      return;
    if (!size_mismatches.empty())
      size_mismatches += "; ";
    size_mismatches += category + " " + name + " expected=" + std::to_string(expected) +
                       " actual=" + std::to_string(actual);
  };
  for (const auto& [name, expected] : EXAMPLE_BASELINE) {
    if (!included(name)) continue;
    if (progress) {
      ++progress_index;
      std::cerr << "[example-size] " << progress_index << "/" << progress_total << " " << name
                << std::endl;
    }
    const std::filesystem::path path = examples_root / (name + ".mkpro");
    auto input = example_options(path);
    if (input.ordinary_decimal_keyboard_input) {
      input.analysis = true;
      input.output = OutputFormat::Json;
    }
    const auto measured = compile_example(path, input);
    const std::size_t actual = measured.steps.size();
    if (input.ordinary_decimal_keyboard_input)
      require(has_optimization(measured, "ordinary-decimal-keyboard-input-contract"),
              "example must report its measured decimal keyboard contract: " + name);
    if (name == "tic-tac-toe-4x4")
      require_4x4_openings_on_rom(measured);
    if (name == "sea-battle")
      require_sea_battle_shots(measured);
    if (name == "river-battle")
      require_river_battle_shots(measured);
    if (name == "minesweeper-9x7")
      require_mine_clues(measured, 0, 6);
    if (name == "minesweeper-9x9")
      require_mine_clues(measured, 1, 9);
    if (name == "raja-yoga")
      require_raja_yoga_moves(measured);
    if (!size_only && name == "tic-tac-toe-4x4") {
      const auto& result = measured;
      const SizeHelperSummaryReport* packed_score =
          find_size_helper(result, "packed_score accumulator helper");
      // The straight-line leaf still executes eight commands. The last
      // one is the shared return at 00, not an eighth private cell.
      require(result.steps.size() == 105U && has_optimization(result, "rounded-phase-tail") &&
                  result.steps.front().opcode == 0x52 &&
                  result.steps[98].opcode == 0x15 && result.steps[99].opcode == 0x13 &&
                  result.steps[100].opcode == 0x35 &&
                  (result.steps[101].opcode & 0xf0) == 0x60 &&
                  result.steps[102].opcode == 0x11 && result.steps[103].opcode == 0x22 &&
                  result.steps[104].opcode == 0x10,
              "the accumulator must reach the shared return by physical wrap");
      require(packed_score != nullptr && packed_score->body_cells == 7 &&
                  !packed_score->details.contains("valueAwareMixedStateTempCarrierNames"),
              "packed_score must not charge the shared return twice or absorb caller loop state");
      const SizeHelperSummaryReport* mark_lines =
          find_size_helper(result, "mark_lines_and_check");
      require(mark_lines != nullptr, "tic-tac-toe should retain its line-update helper");
      const auto& mark_details = mark_lines->details;
      const auto detail_has_name = [&](const std::string& key, const std::string& field) {
        const auto found = mark_details.find(key);
        return found != mark_details.end() &&
               ("," + found->second + ",").find("," + field + ",") != std::string::npos;
      };
      const bool control_crossing =
          mark_details.contains("valueAwareMixedStateControlCrossingNames") &&
          mark_details.at("valueAwareMixedStateControlCrossingNames") == "best_score" &&
          mark_details.contains("valueAwareMixedStateLifetimeStatus") &&
          mark_details.at("valueAwareMixedStateLifetimeStatus") ==
              "crosses-control-flow-or-external-entry" &&
          mark_details.contains("valueAwareSchedulerPlanStatus") &&
          mark_details.at("valueAwareSchedulerPlanStatus") ==
              "control-crossing-state-not-stack-carrier";
      // The ordinary-call layout stores the sign here and reads it in mark_one;
      // the callee-hole layout additionally exposes a mixed control-crossing
      // lifetime. Both require persistent storage, not a removable local value.
      const bool nested_input =
          mark_details.contains("valueAwareNestedCallInputNames") &&
          mark_details.at("valueAwareNestedCallInputNames") == "best_score" &&
          mark_details.contains("valueAwareSchedulerPlanStatus") &&
          (mark_details.at("valueAwareSchedulerPlanStatus") ==
               "blocked-by-stack-mutating-callee" ||
           (mark_details.at("valueAwareSchedulerPlanStatus") ==
                "nested-call-inputs-not-direct-scheduler-savings" &&
            mark_details.contains("valueAwareSchedulerTrafficShape") &&
            mark_details.at("valueAwareSchedulerTrafficShape") ==
                "nested-call-inputs-only" &&
            mark_details.contains("valueAwareEstimatedNetSavingsExcludes") &&
            mark_details.at("valueAwareEstimatedNetSavingsExcludes") ==
                "persistent-nested-call-input-stores"));
      // The faithful response protocol adds a persistent output to this helper.
      // Its report can now discuss other stack inputs (such as Y) as well as
      // the sign. A positive gross estimate for those inputs is not permission
      // to remove best_score: the complete callee-ABI cost still blocks it.
      const bool nested_input_with_output =
          detail_has_name("valueAwareNestedCallInputNames", "best_score") &&
          detail_has_name("valueAwareStateOutputNames", "display_x") &&
          !detail_has_name("valueAwareProfitableStackInputNames", "best_score") &&
          !detail_has_name("valueAwareSuggestedResidentInputNames", "best_score") &&
          mark_details.contains("valueAwareStateOutputPlanStatus") &&
          mark_details.at("valueAwareStateOutputPlanStatus") == "requires-persistent-state-store" &&
          mark_details.contains("valueAwareSchedulerPlanStatus") &&
          ((mark_details.at("valueAwareSchedulerPlanStatus") == "callee-abi-lower-bound-not-positive" &&
            mark_details.contains("valueAwareCalleeAbiNetAfterLowerBoundCells") &&
            std::stoi(mark_details.at("valueAwareCalleeAbiNetAfterLowerBoundCells")) <= 0) ||
           (mark_details.at("valueAwareSchedulerPlanStatus") ==
                "no-profitable-stack-input-materialization" &&
            mark_details.contains("valueAwareProfitableStackInputCount") &&
            mark_details.at("valueAwareProfitableStackInputCount") == "0" &&
            mark_details.contains("valueAwareEstimatedNetSavingsAfterMaterialization") &&
            std::stoi(mark_details.at("valueAwareEstimatedNetSavingsAfterMaterialization")) <= 0) ||
           (mark_details.at("valueAwareSchedulerPlanStatus") == "blocked-by-stack-mutating-callee" &&
            mark_details.contains("valueAwareEstimatedNetSavingsAfterMaterialization") &&
            std::stoi(mark_details.at("valueAwareEstimatedNetSavingsAfterMaterialization")) <= 0));
      const bool old_nonpositive_model =
          (control_crossing || nested_input) &&
          mark_details.contains("valueAwareEstimatedNetSavingsAfterMaterialization") &&
          std::stoi(mark_details.at("valueAwareEstimatedNetSavingsAfterMaterialization")) <= 0;
      // Prefix placement can end this helper before its shared consumer.
      // Its persistent argument then becomes output state of the short helper,
      // not a removable local input. Require the explicit persistent-store
      // classification and zero/nonpositive net estimate, not the old boundary.
      const bool persistent_continuation_output =
          detail_has_name("valueAwareStateOutputNames", "best_score") &&
          !detail_has_name("valueAwareProfitableStackInputNames", "best_score") &&
          !detail_has_name("valueAwareSuggestedResidentInputNames", "best_score") &&
          mark_details.contains("valueAwareStateOutputPlanStatus") &&
          mark_details.at("valueAwareStateOutputPlanStatus") == "requires-persistent-state-store" &&
          mark_details.contains("valueAwareSchedulerPlanStatus") &&
          mark_details.at("valueAwareSchedulerPlanStatus") == "requires-persistent-state-store" &&
          mark_details.contains("valueAwareEstimatedNetSavingsExcludes") &&
          mark_details.at("valueAwareEstimatedNetSavingsExcludes") == "persistent-state-output-stores" &&
          mark_details.contains("valueAwareStateOutputCells") &&
          std::stoi(mark_details.at("valueAwareStateOutputCells")) > 0 &&
          mark_details.contains("valueAwareEstimatedNetSavingsAfterMaterialization") &&
          std::stoi(mark_details.at("valueAwareEstimatedNetSavingsAfterMaterialization")) <= 0;
      require((old_nonpositive_model || nested_input_with_output || persistent_continuation_output) &&
                  !detail_has_name("valueAwareMixedStateTempCarrierNames", "best_score"),
              "tic-tac-toe best_score must remain persistent across nested calls "
              "instead of being reported as a removable local stack carrier");
      const SizeOpportunityReport* mark_lines_traffic =
          find_size_opportunity_detail(result, "helper-register-traffic", "helperLabel",
                                       "mark_lines_and_check");
      require(mark_lines_traffic != nullptr && mark_lines_traffic->savings <= 0 &&
                  mark_lines_traffic->details.contains("sizeImpactStatus") &&
                  mark_lines_traffic->details.at("sizeImpactStatus") ==
                      "estimated-nonpositive-net",
              "tic-tac-toe persistent best_score traffic must remain a nonpositive-saving "
              "blocker instead of a positive optimizer opportunity");
    }
    // Hardware capacity is independent of regenerated exact-size snapshots.
    require(actual <= 105U, "standard MK-61 example exceeds 105 cells: " + name +
                               " actual=" + std::to_string(actual));
    record_size_mismatch("top-level example", name, expected, actual);
    if (size_only)
      continue;
    if (name == "zagaday-tsifru") {
      const CompileResult result = compile_example(path, /*analysis_budgeted=*/true);
      require(result.steps.size() == 104U,
              "corrected zagaday-tsifru semantic source should fit in addresses 00..A4");
      require(!has_optimization(result, "borrowed-entry-phase-selector") &&
                  has_optimization(result, "packed-bcd-loop-zero-reset"),
              "the input register must be reset before every ascending prediction loop");
      require(has_optimization(result, "packed-bcd-horner-threshold-loop"),
              "zagaday-tsifru should select the proved packed-BCD majority threshold");
      require(std::any_of(result.steps.begin(), result.steps.end(), [](const ResolvedStep& step) {
                return step.opcode == 0x1c;
              }) &&
                  std::none_of(result.steps.begin(), result.steps.end(),
                               [](const ResolvedStep& step) { return step.opcode == 0x3b; }),
              "final zagaday-tsifru learning should contain F sin and no K random command");
      require(std::none_of(result.steps.begin(), result.steps.end(), [](const ResolvedStep& step) {
                return step.comment == "set correction" || step.comment == "recall correction";
              }),
              "corrected zagaday-tsifru should keep the deterministic correction in X");
      require(std::none_of(result.steps.begin(), result.steps.end(),
                           [](const ResolvedStep& step) {
                             return step.comment == "packed BCD remove anchor";
                           }),
              "biased threshold lowering should divide its anchored fold by 19 without an "
              "extra anchor-removal pair");
      require(std::any_of(result.items.begin(), result.items.end(), [](const MachineItem& item) {
                return item.indirect_memory_targets == std::optional<std::vector<int>>{{1, 2, 3}};
              }),
              "packed BCD indexed weights should retain exact typed memory-target proof facts");

      int resumable_stops = 0;
      int prompt_anchors = 0;
      int single_step_anchors = 0;
      int continuous_resume_anchors = 0;
      for (const MachineItem& item : result.items) {
        if (item.kind != MachineItemKind::Op)
          continue;
        if (item.opcode == 0x50 && item.stop_disposition == StopDisposition::Resumable)
          ++resumable_stops;
        if (!item.manual_interaction.has_value())
          continue;
        switch (item.manual_interaction->kind) {
        case ManualInteractionAnchorKind::PromptStop:
          ++prompt_anchors;
          break;
        case ManualInteractionAnchorKind::SingleStepCommand:
          ++single_step_anchors;
          break;
        case ManualInteractionAnchorKind::ContinuousResume:
          ++continuous_resume_anchors;
          break;
        }
      }
      // Check the score/input/prediction sequence independently of source line numbers.
      const std::array<int, 5> expected_ui{
          0x60 + register_index(result.registers.at("score")), 0x50,
          0x40 + register_index(result.registers.at("player")),
          0x60 + register_index(result.registers.at("prediction")), 0x50};
      const bool expected_ui_sequence =
          std::search(result.steps.begin(), result.steps.end(), expected_ui.begin(),
                      expected_ui.end(), [](const ResolvedStep& step, int opcode) {
                        return step.opcode == opcode;
                      }) != result.steps.end();
      require(resumable_stops == 2 && prompt_anchors == 1 && single_step_anchors == 0 &&
                  continuous_resume_anchors == 1 && expected_ui_sequence &&
                  result.interaction_protocols.size() == 1U &&
                  result.interaction_protocols.front().phases.size() == 1U &&
                  result.interaction_protocols.front().phases.front().admitted_domain.minimum ==
                      0 &&
                  result.interaction_protocols.front().phases.front().admitted_domain.maximum ==
                      7,
              "zagaday-tsifru semantic source should show a positive octal prediction after "
              "bounded input");

      require(has_optimization(result, "packed-bcd-one-hot-bitplane-loop") &&
                  has_optimization(result, "packed-bcd-history-prepend") &&
                  !result.registers.contains("player_bit") &&
                  !result.registers.contains("predicted_bit"),
              "training and history should share the encoded digit without extra bit registers");

      const auto original = read_file(path);
      const auto changed = [&](const std::string& before, const std::string& after) {
        auto source = original;
        const auto pos = source.find(before);
        require(pos != std::string::npos, "missing proof fixture " + before);
        source.replace(pos, before.size(), after);
        return source;
      };
      CompileOptions options;
      options.analysis = true;
      options.budget = 999999;
      options.disable_candidate_search = true;
      const auto unsafe_bias = compile_source(changed("(ones + 8) / 19", "(ones + 12) / 19"),
                                              options);
      require(unsafe_bias.implemented && !has_error_diagnostic(unsafe_bias) &&
                  !has_optimization(unsafe_bias, "packed-bcd-horner-threshold-loop"),
              "the packed threshold requires a proved majority bit");

      // Check the proof before register allocation. An unfused training
      // expression may require more temporary registers than the MK-61 has.
      const auto rejects = [&](const std::string& before, const std::string& after,
                               const std::string& optimization) {
        auto ast = parse_program(changed(before, after));
        std::vector<OptimizationReport> reports;
        core::fold_proved_packed_bcd_popcount_loops(*ast.v2, reports);
        require(std::none_of(reports.begin(), reports.end(), [&](const OptimizationReport& r) {
                  return r.name == optimization;
                }), "unexpected " + optimization + " after changing " + before);
      };
      rejects("place *= 2", "place /= 2", "packed-bcd-one-hot-bitplane-loop");
      rejects("bit_and(correction, sin(correction))", "bit_and(correction, sin(history))",
              "packed-bcd-one-hot-bitplane-loop");
      rejects("int(player / place) % 2", "bit_and(player, place) / place",
              "packed-bcd-one-hot-bitplane-loop");
      rejects("history = bit_or", "pause(correction)\n    history = bit_or",
              "packed-bcd-one-hot-bitplane-loop");
      rejects("history = bit_or", "pause(place)\n    history = bit_or",
              "packed-bcd-one-hot-bitplane-loop");
      rejects("history = bit_or", "pause(player_bit)\n    history = bit_or",
              "packed-bcd-one-hot-bitplane-loop");
      rejects("player_bit != predicted_bit", "player_bit != player_bit",
              "packed-bcd-one-hot-bitplane-loop");
      rejects("pause(score)", "pause(neuron_index)", "packed-bcd-horner-threshold-loop");
      rejects("pause(score)", "pause(player)", "packed-bcd-history-prepend");
      rejects("entered(0, 7)", "entered()", "packed-bcd-history-prepend");

      const auto skipped = compile_source(
          changed("pause(score)", "if score == 7 { continue }\n    pause(score)"), options);
      require(skipped.implemented && !has_error_diagnostic(skipped) &&
                  has_optimization(skipped, "packed-bcd-one-hot-bitplane-loop") &&
                  !has_optimization(skipped, "packed-bcd-loop-zero-reset"),
              "a continue before input can skip the reset, so initialization must stay at entry");
    }
    if (name == "fox-hunt-mk61") {
      const CompileResult result = compile_example(path, /*analysis_budgeted=*/true);
      require(std::any_of(result.items.begin(), result.items.end(), [](const MachineItem& item) {
                return item.kind == MachineItemKind::Op && (item.opcode & 0xf0) == 0xd0 &&
                       item.indirect_memory_targets.has_value() &&
                       item.indirect_memory_targets->size() == 9U &&
                       std::all_of(item.indirect_memory_targets->begin(),
                                   item.indirect_memory_targets->end(),
                                   [](int target) { return target >= 0 && target <= 0x0e; });
              }),
              "the coordinate-list read must carry its complete typed nine-register payload");
      // The unsafe 60-cell artifact is no longer generated. Its former report
      // is not an optimization contract; actual overlap opportunities are
      // checked generically, and the synthetic ROM/data-flow test exercises
      // the prohibition even when search never constructs an invalid layout.
    }
    if (name == "functions-demo") {
      const CompileResult result = compile_example(path, /*analysis_budgeted=*/true);
      const SizeHelperSummaryReport* sum_of_squares_stack_entry =
          find_size_helper(result, "sum_of_squares stack entry");
      require(sum_of_squares_stack_entry == nullptr,
              "functions-demo should not attribute a fully inlined sum_of_squares body as a "
              "remaining helper");
      const SizeSelectedOptimizationReport* stack_entry =
          find_size_selected_optimization(result, "stack-resident-function-entries");
      require(stack_entry != nullptr && stack_entry->current_steps == 13 &&
                  stack_entry->baseline_steps == 19 && stack_entry->savings == 6 &&
                  stack_entry->details.contains("estimateKind") &&
                  stack_entry->details.at("estimateKind") == "measured-selected-candidate-delta",
              "functions-demo value-aware attribution should report the selected stack-entry "
              "function ABI as a measured size win");
      const auto* layout =
          find_size_selected_optimization(result, "aggressive-post-layout-incumbent");
      require(layout != nullptr && layout->current_steps == 12 &&
                  layout->baseline_steps == stack_entry->current_steps && layout->savings == 1 &&
                  layout->details.at("estimateKind") == "measured-selected-candidate-delta" &&
                  result.steps.size() == 12U,
              "final layout must carry its own measured delta from the selected stack entry");
      require(find_size_selected_optimization(result, "aggressive-post-layout-indirect-flow") ==
                  nullptr,
              "an independent layout displaced by the stack entry is not one of its ancestors");
    }
    if (name == "game-100-pig") {
      const CompileResult result = compile_example(path, /*analysis_budgeted=*/true);
      const SizeHelperSummaryReport* roll_die = find_size_helper(result, "roll_die");
      require(roll_die != nullptr &&
                  roll_die->details.contains("valueAwareSchedulerTrafficShape") &&
                  roll_die->details.at("valueAwareSchedulerTrafficShape") ==
                      "deferred-state-outputs-only" &&
                  roll_die->details.contains("valueAwareStateOutputNames") &&
                  roll_die->details.at("valueAwareStateOutputNames") == "die" &&
                  roll_die->details.contains("valueAwareStateOutputPlanStatus") &&
                  roll_die->details.at("valueAwareStateOutputPlanStatus") ==
                      "requires-persistent-state-store" &&
                  roll_die->details.contains("valueAwareStateOutputNetCells") &&
                  roll_die->details.at("valueAwareStateOutputNetCells") == "0" &&
                  roll_die->details.contains("valueAwareEstimatedNetSavingsAfterMaterialization") &&
                  roll_die->details.at("valueAwareEstimatedNetSavingsAfterMaterialization") ==
                      "0" &&
                  roll_die->details.contains("valueAwareSchedulerPlanStatus") &&
                  roll_die->details.at("valueAwareSchedulerPlanStatus") ==
                      "requires-persistent-state-store",
              "game-100-pig should expose roll_die's persistent die store without counting it as "
              "direct scheduler savings");
      const SizeOpportunityReport* roll_die_register_traffic =
          find_size_opportunity_detail(result, "helper-register-traffic", "helperLabel",
                                       "roll_die");
      require(roll_die_register_traffic != nullptr &&
                  roll_die_register_traffic->savings == 0 &&
                  roll_die_register_traffic->details.contains("sizeImpactStatus") &&
                  roll_die_register_traffic->details.at("sizeImpactStatus") ==
                      "estimated-nonpositive-net",
              "game-100-pig should keep roll_die traffic visible while ranking persistent state "
              "output as non-positive");
      const SizeNextActionSummaryReport* state_output_action =
          find_size_next_action(result, "trafficShapeAction", "defer-helper-state-output-stores");
      require(state_output_action == nullptr,
              "game-100-pig should not rank persistent die stores as a positive next scheduler "
              "action");
    }
    if (name == "nekromant") {
      const CompileResult result = compile_example(path, /*analysis_budgeted=*/true);
      const SizeHelperSummaryReport* draw = find_size_helper(result, "draw stack entry");
      require(draw != nullptr &&
                  draw->details.contains("valueAwareMixedStateRequiredUpdateNames") &&
                  draw->details.at("valueAwareMixedStateRequiredUpdateNames")
                          .find("random_state") != std::string::npos &&
                  draw->details.contains(
                      "valueAwareEstimatedNetSavingsAfterMaterialization") &&
                  draw->details.at(
                      "valueAwareEstimatedNetSavingsAfterMaterialization") == "0" &&
                  !draw->details.contains("valueAwareMixedStateTempCarrierNames"),
              "nekromant random_state recall-before-store must remain among persistent RNG "
              "updates");
      const SizeOpportunityReport* draw_traffic =
          find_size_opportunity_detail(result, "helper-register-traffic", "helperLabel",
                                       "draw stack entry");
      require(draw_traffic != nullptr && draw_traffic->savings == 0 &&
                  draw_traffic->details.contains("sizeImpactStatus") &&
                  draw_traffic->details.at("sizeImpactStatus") ==
                      "estimated-nonpositive-net",
              "nekromant RNG state update must not be ranked as removable register traffic");
    }
    if (name == "rambo-iii") {
      const CompileResult result = compile_example(path, /*analysis_budgeted=*/true);
      require_first_round(result);
      // The out-of-line generator now owns the seed read and write. Charging
      // either to front_stop would overstate what stack forwarding could save.
      const auto* front_stop = find_size_helper(result, "front_stop");
      const auto* draw = find_size_helper(result, "random_92");
      require(front_stop && draw && !front_stop->details.contains("valueAwareMixedStateNames") &&
                  front_stop->details.at("valueAwareRegisterTrafficNames") == "cells_7" &&
                  front_stop->details.at("valueAwareSchedulerPlanStatus") ==
                      "requires-persistent-state-store" &&
                  front_stop->details.at("valueAwareStateOutputNames") == "cells_7" &&
                  !front_stop->details.contains("valueAwareNestedCallInputNames") &&
                  draw->details.at("valueAwareMixedStateRequiredUpdateNames") == "random_state",
              "separate reserve stores from the generator's persistent seed");
      for (const std::string helper : {"front_stop", "random_92"}) {
        const auto* traffic =
            find_size_opportunity_detail(result, "helper-register-traffic", "helperLabel", helper);
        require(traffic && traffic->savings == 0 &&
                    traffic->candidate_steps == static_cast<int>(result.steps.size()) &&
                    traffic->details.at("savingsModel") ==
                        "estimated-net-after-callsite-materialization" &&
                    traffic->details.at("candidateStepsStatus") ==
                        "synthetic-net-estimate-not-compiled" &&
                    traffic->details.at("sizeImpactStatus") == "estimated-nonpositive-net" &&
                    traffic->details.at("netSavingsStatus") ==
                        "estimated-nonpositive-after-callsite-materialization" &&
                    traffic->details.at("trafficShapeAction") ==
                        (helper == "front_stop" ? "defer-helper-state-output-stores"
                                                : "prove-local-mixed-state-stack-value-flow"),
                helper + " should account for the cost of restoring state at the call site");
        require(!find_size_next_action(result, "trafficShapeAction",
                                       traffic->details.at("trafficShapeAction")),
                helper + " should not be ranked as a saving without a net gain");
      }
    }
  }

  for (const auto& [name, expected] : PENDING_BASELINE) {
    if (!included(name, true)) continue;
    if (progress) {
      ++progress_index;
      std::cerr << "[example-size] " << progress_index << "/" << progress_total << " " << name
                << std::endl;
    }
    const std::filesystem::path path = pending_root / (name + ".mkpro");
    CompileOptions options;
    options.analysis = true;
    options.budget = expected.analysis_budget;
    options.output = expected.output;
    const CompileResult result = compile_example(path, options);
    record_size_mismatch("pending example", name, expected.cells, result.steps.size());
  }
  require(size_mismatches.empty(), "example size mismatches: " + size_mismatches);
}

} // namespace mkpro::tests
