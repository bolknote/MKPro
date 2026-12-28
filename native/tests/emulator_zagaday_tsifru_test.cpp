#include "mkpro/compiler.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/packed_bcd_popcount.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mkpro::tests {

namespace {

std::string trim_ascii(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0)
    value.erase(value.begin());
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0)
    value.pop_back();
  return value;
}

std::filesystem::path fixture_root() {
  const std::filesystem::path current = std::filesystem::current_path();
  if (std::filesystem::exists(current / "games" / "logic" / "zagaday-tsifru-hs-on-modern.txt"))
    return current;
  if (std::filesystem::exists(current.parent_path() / "games" / "logic" /
                              "zagaday-tsifru-hs-on-modern.txt"))
    return current.parent_path();
  throw std::runtime_error("cannot locate Zagaday Tsifru fixtures from " + current.string());
}

std::string read_text(const std::filesystem::path& path) {
  std::ifstream input(path);
  require(input.good(), "should read " + path.string());
  std::ostringstream source;
  source << input.rdbuf();
  return source.str();
}

std::optional<int> compact_register_opcode(std::string_view mnemonic) {
  const auto with_register = [&](std::string_view prefix, int base) -> std::optional<int> {
    if (!mnemonic.starts_with(prefix))
      return std::nullopt;
    const std::string_view suffix = mnemonic.substr(prefix.size());
    if (suffix.empty())
      return std::nullopt;
    try {
      std::string register_name(suffix);
      if (register_name == "А")
        register_name = "a";
      else if (register_name == "В")
        register_name = "b";
      else if (register_name == "С")
        register_name = "c";
      else if (register_name == "Д")
        register_name = "d";
      else if (register_name == "Е")
        register_name = "e";
      else
        register_name = register_from_text(register_name);
      return base + register_index(register_name);
    } catch (const std::runtime_error&) {
      return std::nullopt;
    }
  };

  for (const auto& [prefix, base] : {
           std::pair<std::string_view, int>{"Пх", 0x60},
           {"хП", 0x40},
           {"КПП", 0xa0},
           {"КБП", 0x80},
           {"КПх", 0xd0},
           {"КхП", 0xb0},
           {"Кx=0", 0xe0},
           {"Кx≠0", 0x70},
           {"Кx≥0", 0x90},
           {"Кx<0", 0xc0},
       }) {
    if (const std::optional<int> opcode = with_register(prefix, base))
      return opcode;
  }
  return std::nullopt;
}

int parse_listing_opcode(const std::string& mnemonic, const std::string& context) {
  if (mnemonic == "↔")
    return 0x14;
  if (const OpcodeInfo* opcode = find_opcode_name(mnemonic))
    return opcode->code;
  if (const std::optional<int> opcode = compact_register_opcode(mnemonic))
    return *opcode;
  throw std::runtime_error(context + ": unknown MK-61 mnemonic " + mnemonic);
}

std::vector<int> parse_final_listing(const std::filesystem::path& path) {
  std::ifstream input(path);
  if (!input)
    throw std::runtime_error("cannot read Zagaday Tsifru listing: " + path.string());

  std::vector<int> codes;
  std::string line;
  int source_line = 0;
  while (std::getline(input, line)) {
    ++source_line;
    if (trim_ascii(line).empty())
      continue;
    const std::size_t separator = line.find('\t');
    require(separator != std::string::npos,
            "Zagaday Tsifru listing line should contain address and mnemonic");
    const std::string address = trim_ascii(line.substr(0, separator));
    const std::string mnemonic = trim_ascii(line.substr(separator + 1U));
    require(address == format_address(static_cast<int>(codes.size())),
            "Zagaday Tsifru listing should be contiguous at source line " +
                std::to_string(source_line));
    codes.push_back(
        parse_listing_opcode(mnemonic, path.string() + ":" + std::to_string(source_line)));
  }
  require(codes.size() == 105U, "final Zagaday Tsifru listing should occupy addresses 00..A4");
  return codes;
}

std::vector<int> setup_program() {
  return {
      // Ra = the dark 5.40000A8-02 value:
      // 55400003 B-up 80000008 K-OR K-frac X->R0 K-R->X0 K-R->X0 R0 VP 1 /-/
      0x05,
      0x05,
      0x04,
      0x00,
      0x00,
      0x00,
      0x00,
      0x03,
      0x0e,
      0x08,
      0x00,
      0x00,
      0x00,
      0x00,
      0x00,
      0x00,
      0x08,
      0x38,
      0x35,
      0x40,
      0xd0,
      0xd0,
      0x60,
      0x0c,
      0x01,
      0x0b,
      0x4a,
      // Form Ra before assigning R0. Its key sequence uses R0 as scratch.
      0x03, 0x40, // R0 = 3, prediction counter
      // R3 = 7.7777777.
      0x07,
      0x0a,
      0x07,
      0x07,
      0x07,
      0x07,
      0x07,
      0x07,
      0x07,
      0x43,
      0x04, 0x44, // R4 = 4, advancing weight selector
      // R9 = 9.9999999-02: bit mask, approximate 1/10, and target 99.
      0x09,
      0x0a,
      0x09,
      0x09,
      0x09,
      0x09,
      0x09,
      0x09,
      0x09,
      0x0c,
      0x00,
      0x02,
      0x0b,
      0x49,
      // Rb = 11: duplicate the player digit.
      0x01,
      0x01,
      0x4b,
      0x01, 0x07, 0x4d, // Rd = 17, digit mask and horizontal fold address
      // Reproducible cold start: clear weights, history, and previous prediction.
      0x0d,
      0x45,
      0x46,
      0x47,
      0x48,
      0x42,
      0x50,
  };
}

void require_stop(emulator::MK61& calculator, const std::string& phase, int max_frames = 30000) {
  const emulator::RunResult run = calculator.run_until_stable(max_frames, 8);
  require(run.stopped, "final Zagaday Tsifru should stop at " + phase +
                           ", pc=" + calculator.program_counter() +
                           ", display=" + trim_ascii(calculator.display_text()) +
                           ", frames=" + std::to_string(run.frames));
}

std::vector<int> step_opcodes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> opcodes;
  opcodes.reserve(steps.size());
  for (const ResolvedStep& step : steps)
    opcodes.push_back(step.opcode);
  return opcodes;
}

std::vector<int> step_opcodes(const CompileResult& result) {
  return step_opcodes(result.steps);
}

void start_packed_input(emulator::MK61& calculator, const CompileResult& compiled) {
  if (compiled.setup_program.has_value()) {
    require(calculator.load_program(step_opcodes(compiled.setup_program->steps))
                .diagnostics.empty(),
            "standalone packed threshold setup must load");
    calculator.press_sequence({"В/О", "С/П"});
    require_stop(calculator, "standalone packed threshold setup");
  } else {
    // Small artifacts can publish manual preloads instead of a setup program.
    for (const PreloadReport& preload : compiled.preloads) {
      const bool raw_word =
          preload.value.find_first_of("ABCDEF") != std::string::npos &&
          preload.value.find_first_not_of("0123456789ABCDEF") == std::string::npos;
      std::string value;
      const std::vector<std::string> glyphs{"-", "L", "С", "Г", "Е", "_"};
      for (const char ch : preload.value) {
        const std::size_t nibble = std::string_view("ABCDEF").find(ch);
        if (raw_word && nibble != std::string_view::npos)
          value += glyphs.at(nibble);
        else
          value.push_back(ch);
      }
      calculator.set_register(preload.register_name, value);
    }
  }
  require(calculator.load_program(step_opcodes(compiled)).diagnostics.empty(),
          "standalone packed threshold must load without truncation");
  calculator.press_sequence({"В/О", "С/П"});
  require_stop(calculator, "standalone packed threshold input");
}

void check_packed_threshold(const CompileResult& compiled, const std::vector<unsigned>& masks) {
  emulator::MK61 calculator;
  start_packed_input(calculator, compiled);
  std::vector<std::string> histories;
  for (int ones = 0; ones <= 21; ++ones) {
    int remaining_bits = ones;
    std::string digits(7U, '0');
    for (char& digit : digits) {
      const int bits = std::min(remaining_bits, 3);
      digit = static_cast<char>('0' + (1 << bits) - 1);
      remaining_bits -= bits;
    }
    histories.push_back("8." + digits);
  }
  histories.push_back("8.7654321");
  histories.push_back("8.1234567");
  histories.push_back("8.8888888");
  histories.push_back("8.9999999");
  histories.push_back("8.0000777");
  for (const std::string& history : histories) {
    int expected = 0;
    for (const unsigned mask : masks) {
      int ones = 0;
      for (std::size_t index = 2U; index < history.size(); ++index)
        ones += std::popcount((static_cast<unsigned>(history.at(index) - '0') ^ mask) & 7U);
      expected = expected * 2 + (ones + 8) / 19;
    }
    calculator.input_number(history, true);
    calculator.press("С/П");
    require_stop(calculator, "standalone packed threshold result for " + history);
    require(trim_ascii(calculator.display_text()) == std::to_string(expected) + ",",
            "partial packed fold must use scale ten on every iteration: history=" +
                history + ", expected=" + std::to_string(expected) +
                ", actual=" + trim_ascii(calculator.display_text()));
    calculator.press("С/П");
    require_stop(calculator, "standalone packed threshold next input");
  }
}

} // namespace

void emulator_packed_bcd_partial_horner_preserves_threshold() {
  const std::string source = R"mkpro(
program IndependentPackedThreshold {
  const OCTAL_DIGITS = 7.7777777
  state {
    masks: packed[1..3] = [0, 8.1111111, 8.7777777]
    sample: packed = 8
    answer: counter 0..7 = 0
    total: counter 0..21 = 0
    remaining: counter 0..7 = 0
    index: counter 0..4 = 1
    digit: counter 0..7 = 0
    half: counter 0..3 = 0
  }
  fn classify(word) {
    word = frac(bit_and(bit_xor(sample, word), OCTAL_DIGITS))
    total = 0
    remaining = 7
    while remaining >= 1 {
      word *= 10
      digit = int(word)
      half = int(digit / 2)
      total += digit - half - int(half / 2)
      word = frac(word)
      remaining--
    }
    return int((total + 8) / 19)
  }
  loop {
    sample = read()
    answer = 0
    index = 3
    while index >= 1 {
      answer = answer * 2 + classify(masks[index])
      index--
    }
    pause(answer)
  }
}
)mkpro";
  CompileOptions options;
  options.analysis = true;
  options.budget = 999;
  const CompileResult compiled = compile_source(source, options);
  const auto reports = [](const CompileResult& result, std::string_view name) {
    return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                       [&](const OptimizationReport& report) { return report.name == name; });
  };
  require(compiled.implemented && compiled.diagnostics.empty() &&
              compiled.steps.size() <= 105U,
          "standalone packed threshold must compile within the stock MK-61 window");
  require(reports(compiled, "packed-bcd-horner-threshold-loop") &&
              !reports(compiled, "packed-bcd-one-hot-bitplane-loop"),
          "the test must exercise partial Horner folding without a companion update kernel");
  check_packed_threshold(compiled, {7U, 1U, 0U});

  const auto replace = [](std::string& text, std::string_view from, std::string_view to) {
    const auto offset = text.find(from);
    require(offset != std::string::npos, "missing fixture fragment " + std::string(from));
    text.replace(offset, from.size(), to);
  };
  std::string addition = source;
  replace(addition, "answer * 2", "answer + answer");
  const auto repeated = compile_source(addition, options);
  require(step_opcodes(repeated) == step_opcodes(compiled),
          "the equivalent Horner addition must select the same compact code");
  check_packed_threshold(repeated, {7U, 1U, 0U});

  const auto check_results = [&](const std::string& text,
                                 const std::vector<std::pair<std::string, int>>& cases) {
    const auto result = compile_source(text, options);
    require(result.implemented && result.diagnostics.empty() && result.steps.size() <= 105U,
            "standalone count or extra call must fit on the MK-61");
    for (const auto& [input, expected] : cases) {
      emulator::MK61 machine;
      start_packed_input(machine, result);
      machine.input_number(input, true);
      machine.press("С/П");
      require_stop(machine, "packed count " + input);
      require(trim_ascii(machine.display_text()) == std::to_string(expected) + ",",
              "wrong count for " + input + " got " + machine.display_text());
    }
  };
  std::string extra = source;
  replace(extra, "pause(answer)", "halt(answer + classify(0))");
  check_results(extra, {{"8.7777777", 4}, {"8.8888888", 4}});

  std::string standalone = source;
  replace(standalone, "return int((total + 8) / 19)", "return total");
  standalone.erase(standalone.find("answer = 0"));
  standalone += "halt(classify(0))\n  }\n}";
  check_results(standalone, {{"8.7777777", 21}, {"8.0000777", 9}, {"8.8888888", 0}});
  replace(standalone, "remaining >= 1", "remaining > 0");
  check_results(standalone, {{"8.1111111", 7}, {"8.9999999", 7}});
  replace(standalone, "remaining = 7", "remaining = 3");
  replace(standalone, "7.7777777", "7.777");
  check_results(standalone, {{"8.7777777", 9}, {"8.0007777", 0}});

  // Unlike the game, this ascending loop cannot borrow the input register.
  // It must initialize the advancing selector on each new sample.
  std::string ascending = source;
  const std::string countdown = "index = 3\n    while index >= 1";
  ascending.replace(ascending.find(countdown), countdown.size(), "index = 1\n    while index <= 3");
  ascending.replace(ascending.find("index--"), 7U, "index++");
  const CompileResult forward = compile_source(ascending, options);
  require(forward.implemented && forward.diagnostics.empty() &&
              reports(forward, "packed-bcd-horner-threshold-loop") &&
              !reports(forward, "packed-bcd-loop-zero-reset"),
          "ascending standalone threshold should initialize its own selector");
  check_packed_threshold(forward, {0U, 1U, 7U});

  std::string unproved = source;
  const std::size_t mask = unproved.find("7.7777777");
  require(mask != std::string::npos, "negative fixture must contain its octal mask");
  unproved.replace(mask, std::string("7.7777777").size(), "9.9999999");
  const CompileResult rejected = compile_source(unproved, options);
  require(!reports(rejected, "packed-bcd-horner-threshold-loop"),
          "non-octal input digits must not acquire the packed threshold proof");

  // Isolate the majority threshold from the register needs of the update loop.
  std::string unsafe = source;
  const std::string threshold = "(total + 8) / 19";
  unsafe.replace(unsafe.find(threshold), threshold.size(), "(total + 12) / 19");
  const CompileResult unsafe_bias = compile_source(unsafe, options);
  require(unsafe_bias.implemented && unsafe_bias.diagnostics.empty() &&
              !reports(unsafe_bias, "packed-bcd-horner-threshold-loop"),
          "a non-majority bias must not acquire the packed threshold proof");
}

void emulator_zagaday_tsifru_corrected_revision_preserves_history_and_ui() {
  const std::filesystem::path root = fixture_root();
  const std::vector<int> listing =
      parse_final_listing(root / "games" / "logic" / "zagaday-tsifru-hs-on-modern.txt");

  require(listing.at(9) == 0xd4 && listing.at(23) == 0xed && listing.at(33) == 0x5d &&
              listing.at(34) == 0x09,
          "prediction must visit R5..R7 and use Rd for the horizontal fold");
  require(listing.at(35) == 0x6c && listing.at(36) == 0x62 && listing.at(37) == 0x50 &&
              listing.at(44) == 0x6e && listing.at(45) == 0x42,
          "the single stop should show the preceding prediction in X and score in Y");
  require(listing.at(73) == 0x1d && listing.at(82) == 0x1d && listing.at(83) == 0x5c &&
              listing.at(84) == 0x59 && std::ranges::count(listing, 0x1d) == 2,
          "the two cosines select the weight mask and terminate the descending index loop");
  require(listing.at(94) == 0x80 &&
              std::count(listing.begin() + 95, listing.begin() + 99, 0) == 4 &&
              listing.at(99) == 0x69 && listing.at(104) == 0x13,
          "addresses 95..98 should be free before the 99..A4 helper tail");

  const std::string semantic_source = read_text(root / "examples" / "zagaday-tsifru.mkpro");
  const CompileResult semantic = compile_source(semantic_source);
  require(semantic.implemented && semantic.diagnostics.empty() && semantic.setup_program &&
              semantic.steps.size() <= 105U,
          "the semantic game must fit in the MK-61 window");
  const std::vector<int> semantic_opcodes = step_opcodes(semantic);
  require(std::ranges::count(semantic_opcodes, 0x1d) == 1 &&
              std::ranges::count(semantic_opcodes, 0x1c) == 0 &&
              std::ranges::count(semantic_opcodes, 0x3b) == 0 &&
              std::ranges::count(semantic_opcodes, 0x50) == 1,
          "the compiled game needs one stop, cosine learning and a counted index loop");

  const auto start = [](emulator::MK61& machine, const std::vector<int>& program,
                        const std::string& phase) {
    require(machine.load_program(program).diagnostics.empty(), phase + " should load");
    machine.press_sequence({"В/О", "С/П"});
    require_stop(machine, phase);
  };
  const auto reg = [](emulator::MK61& machine, const std::string& name) {
    return trim_ascii(machine.read_register(name));
  };
  emulator::MK61 original({.extended = true, .angle_mode = "rad"});
  emulator::MK61 compiled({.extended = true, .angle_mode = "rad"});
  start(original, setup_program(), "reference setup");
  const auto ra = reg(original, "a");
  const auto r9 = reg(original, "9");
  require(reg(original, "0") == "3," && reg(original, "3") == "7,7777777" &&
              reg(original, "4") == "4," && reg(original, "b").ends_with("11,") &&
              reg(original, "d").ends_with("17,") && ra.starts_with("5,40000-8") &&
              ra.ends_with("-2") && r9.starts_with("9,9999999") && r9.ends_with("-2"),
          "setup must build dark Ra before initializing R0 and use the positive R3 mask");
  start(original, listing, "reference start");
  start(compiled, step_opcodes(semantic.setup_program->steps), "semantic setup");
  start(compiled, semantic_opcodes, "semantic start");
  require(original.program_counter() == "38", "the reference must stop at 37");
  for (auto* machine : {&original, &compiled})
    require(reg(*machine, "x") == "0," && reg(*machine, "y") == "0,",
            "cold start must display a zero prediction and a zero score");

  const std::vector<std::pair<std::string, std::string>> reference_registers{
      {"previous", "2"}, {"score", "c"}, {"prediction", "e"}, {"history", "8"},
      {"weights_1", "5"}, {"weights_2", "6"}, {"weights_3", "7"}};
  const auto compare_turns = [&](const std::string& moves) {
    auto reference = original.fork();
    auto port = compiled.fork();
    int score = 0;
    std::string history;
    std::string played;
    for (const char digit : moves) {
      played += digit;
      const int move = (digit - '0') % 8;
      const auto predicted = reg(reference, "e");
      score += std::stoi(predicted) == move ? -7 : 1;
      history.insert(history.begin(), static_cast<char>('0' + move));
      if (history.size() > 7U) history.pop_back();
      while (history.ends_with('0')) history.pop_back();

      for (auto* machine : {&reference, &port}) {
        machine->press_sequence({std::string(1, digit), "С/П"});
        require_stop(*machine, "input " + played);
        require(reg(*machine, "x") == predicted &&
                    reg(*machine, "y") == std::to_string(score) + ",",
                "one resume must reveal the used prediction and updated score after " + played);
      }
      require(reg(reference, "8") == "8," + history,
              "history should hold the last seven octal digits, newest first, after " + played);
      for (const auto& [name, address] : reference_registers) {
        const auto expected = reg(reference, address);
        const auto actual = reg(port, semantic.registers.at(name));
        require(actual == expected, name + " after " + played + " expected " + expected +
                                        ", got " + actual);
      }
      if (played == "1") {
        require(reg(reference, "7") == "8,1701572" && reg(reference, "e") == "0,",
                "a first one must train the low bit with cosine in radians");
      } else if (played == "11") {
        require(reg(reference, "7") == "8,4767773" && reg(reference, "e") == "1," && score == 2,
                "after two ones the next prediction must be one");
      }
    }
  };
  compare_turns("1111");
  compare_turns("00000000012345670123456789");
  compare_turns("7744112255663300");
  compare_turns("89890987");

  // The wider input domain is safe only when the explicit reduction and
  // every use of its result are accounted for by the same transformation.
  const auto folds_update = [](const std::string& source) {
    auto program = parse_program(source).v2.value();
    std::vector<OptimizationReport> reports;
    core::fold_proved_packed_bcd_popcount_loops(program, reports);
    return std::ranges::any_of(reports, [](const auto& report) {
      return report.name == "packed-bcd-one-hot-bitplane-loop";
    });
  };
  require(folds_update(semantic_source), "expected the reduced digit to use the packed update");
  for (const auto* replacement : {"", "player %= 7", "player %= 8\n    pause(player)"}) {
    auto unsafe = semantic_source;
    const std::string reduction = "player %= 8";
    unsafe.replace(unsafe.find(reduction), reduction.size(), replacement);
    require(!folds_update(unsafe), std::string("unsafe digit reduction: ") + replacement);
  }
  auto unrelated = semantic_source;
  const std::string mask = "cos(correction)";
  unrelated.replace(unrelated.rfind(mask), mask.size(), "cos(history)");
  require(!folds_update(unrelated), "a different cosine argument cannot reuse the correction");

  auto sine = semantic_source;
  sine.replace(sine.find("\"rad\""), 5U, "\"grd\"");
  sine.replace(sine.rfind(mask), mask.size(), "sin(correction)");
  const auto legacy = compile_source(sine);
  require(legacy.implemented && legacy.diagnostics.empty() && legacy.setup_program &&
              std::ranges::count(step_opcodes(legacy), 0x1c) == 1,
          "the packed sine variant must still emit F sin");
  emulator::MK61 grad({.extended = true, .angle_mode = "grad"});
  start(grad, step_opcodes(legacy.setup_program->steps), "sine setup");
  start(grad, step_opcodes(legacy), "sine start");
  for (int turn = 1; turn <= 2; ++turn) {
    grad.press_sequence({"1", "С/П"});
    require_stop(grad, "sine turn");
  }
  require(reg(grad, "x") == "1," && reg(grad, "y") == "-6,",
          "sine in grads should predict the second one");

  auto custom = semantic_source;
  custom.insert(custom.find("  loop {"), "  fn cos(x) { return 0 }\n");
  const auto frozen = compile_source(custom);
  require(frozen.implemented && frozen.diagnostics.empty() && frozen.setup_program &&
              frozen.steps.size() <= 105U,
          "a constant user mask should fit without a cosine instruction");
  const auto frozen_codes = step_opcodes(frozen);
  require(std::ranges::count(frozen_codes, 0x1d) == 0,
          "a user-defined cos must not emit hardware cosine");
  emulator::MK61 machine({.extended = true, .angle_mode = "rad"});
  start(machine, step_opcodes(frozen.setup_program->steps), "constant mask setup");
  start(machine, frozen_codes, "constant mask start");
  for (int turn = 1; turn <= 3; ++turn) {
    machine.press_sequence({"1", "С/П"});
    require_stop(machine, "constant mask turn");
    require(reg(machine, "x") == "0," && reg(machine, "y") == std::to_string(turn) + ",",
            "an untrained predictor should miss all three ones");
  }

  for (int ones = 0; ones <= 21; ++ones) {
    const int published = static_cast<int>(std::floor((ones + 8) * 0.054000098));
    require((ones + 8) / 19 == published,
            "semantic threshold should equal the published factor for every reachable popcount");
  }
}

} // namespace mkpro::tests
