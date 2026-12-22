#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/emit/lowering/proc_raw_setup.hpp"
#include "mkpro/core/multirole_word_synthesis.hpp"
#include "mkpro/core/raw_bcd_unary_selector.hpp"
#include "mkpro/core/raw_bcd_word.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace mkpro;
using tests::require;

std::string compact(std::string value) {
  value.erase(std::remove(value.begin(), value.end(), ' '), value.end());
  return value;
}

std::vector<std::string> words() {
  std::vector<std::string> result;
  for (int order = 1; order <= 4; ++order)
    for (const char digit : std::string("ABCD"))
      for (const bool negative : {false, true})
        result.push_back((negative ? "-" : "") + std::string(1, digit) + "E-" + std::to_string(order));
  return result;
}

std::vector<std::string> power_seeds() {
  auto seeds = words();
  for (int order : {1, 2})
    for (char digit : std::string("ABCD"))
      for (bool negative : {false, true})
        seeds.push_back(std::string(negative ? "-" : "") + digit + ".0FE-" +
                        std::to_string(order));
  return seeds;
}

void complete_rom_product_domain() {
  for (const auto& word : power_seeds()) {
    const auto decoded = core::decode_raw_power10_seed(word);
    require(decoded.has_value(), "enumerated word must decode");
    for (int power = -8; power <= 8; ++power) {
      const auto fact = core::evaluate_raw_right_power10_product(power, word);
      require(fact.has_value(), "power product must be certified inside its finite domain");
      emulator::MK61 raw;
      emulator::MK61 ordinary;
      raw.set_register("1", word);
      ordinary.set_register("1", (decoded->negative ? "-1E" : "1E") +
                                    std::to_string(decoded->exponent + 1));
      for (auto* calc : {&raw, &ordinary}) {
        calc->set_register("2", "1E" + std::to_string(power));
        calc->load_program({0x62, 0x61, 0x12, 0x50});
        calc->press_sequence({"В/О", "С/П"});
        require(calc->run_until_stable(500, 4).stopped, "product probe must stop");
      }
      emulator::MK61 expected;
      expected.set_register("0", (fact->negative ? "-1E" : "1E") + std::to_string(fact->exponent));
      require(compact(raw.read_register("x")) == compact(ordinary.read_register("x")) &&
                  compact(raw.read_register("x")) == compact(expected.read_register("0")),
              "certified raw product must match ROM: 1E" + std::to_string(power) + " * " + word);
      for (const std::string reg : {"y", "z", "t"})
        require(raw.read_register(reg) == ordinary.read_register(reg),
                "binary product must retain lower stack cells");
      require(raw.read_register("x1") == raw.read_register("1") &&
                  raw.read_register("x1") != ordinary.read_register("x1"),
              "numeric coefficient equivalence MUST NOT assert X1 equivalence");
    }
  }
  require(!core::evaluate_raw_right_power10_product(-9, "DE-2") &&
              !core::evaluate_raw_right_power10_product(9, "DE-2") &&
              !core::evaluate_raw_right_power10_product(0, "EE-2"),
          "unknown operand or raw-word families must fail closed");
  emulator::MK61 reversed;
  reversed.set_register("1", "DE-2");
  reversed.set_register("2", "1");
  reversed.load_program({0x61, 0x62, 0x12, 0x50});
  reversed.press_sequence({"В/О", "С/П"});
  require(reversed.run_until_stable(500, 4).stopped &&
              compact(reversed.read_register("x")) != "1,-1",
          "the raw right coefficient must not be made commutative");
}

void complete_rom_direct_selector_domain() {
  for (const auto& word : power_seeds()) {
    const auto decoded = core::decode_raw_power10_seed(word);
    require(decoded.has_value(), "direct selector seed must decode");
    for (int reg = 7; reg <= 14; ++reg) {
      const std::string selector(1, "0123456789abcde"[reg]);
      for (const auto operation : {core::IndirectOperationKind::Flow, core::IndirectOperationKind::Memory}) {
        const auto fact = core::evaluate_indirect_address(selector, word, operation);
        if (decoded->exponent == -4) {
          require(!fact, "order -4 changes the delivered word and is outside the direct codec");
          continue;
        }
        require(fact && core::indirect_writeback_preserves_literal_value(*fact, word),
                "stable raw selector must preserve its delivered word");
        const auto repeated = core::evaluate_indirect_address(selector, *fact->result_value, operation);
        require(repeated && repeated->result_value == fact->result_value &&
                    repeated->actual_flow_target == fact->actual_flow_target &&
                    repeated->memory_target == fact->memory_target,
                "a repeated access must retain word type and target");
        emulator::MK61 calc;
        std::vector<int> program(105, 0x50);
        program[10] = (operation == core::IndirectOperationKind::Flow ? 0x80 : 0xd0) + reg;
        calc.load_program(program);
        calc.set_register(selector, word);
        calc.set_register("0", "7");
        const auto delivered = calc.read_register(selector);
        for (int access = 0; access < 2; ++access) {
          calc.press_sequence({"БП", "1", "0", "С/П"});
          require(calc.run_until_stable(500, 4).stopped, "direct selector probe must stop");
          require(calc.read_register(selector) == delivered,
                  "ROM must preserve a repeatedly used raw selector");
          if (operation == core::IndirectOperationKind::Flow)
            require(fact->actual_flow_target == 0 && calc.program_counter() == "01",
                    "raw selector must choose the certified physical command");
          else
            require(fact->memory_target == 0 && compact(calc.read_register("x")) == "7,",
                    "raw selector must choose the certified memory register");
        }
      }
    }
    for (const std::string counter : {"0", "3", "4", "6"})
      require(!core::evaluate_indirect_address(counter, word, core::IndirectOperationKind::Flow),
              "raw mutating selectors have no stable-word certificate");
  }
  // The rejected boundary genuinely changes the word, including sign fill.
  for (const std::string word : {"DE-4", "-DE-4"}) {
    emulator::MK61 calc;
    calc.set_register("a", word);
    const auto before = calc.read_register("a");
    std::vector<int> program(105, 0x50);
    program[10] = 0x8a;
    calc.load_program(program);
    calc.press_sequence({"БП", "1", "0", "С/П"});
    require(calc.run_until_stable(500, 4).stopped && calc.read_register("a") != before,
            "order -4 must not be silently admitted as immutable raw state");
  }
}

// A nonzero suffix survives as a mutating memory selector. It is NOT covered
// by the exact raw product law above, even when rounding at the addition hides
// the difference. Compare machine outputs rather than parsing display words.
void fractional_selector_product_observations() {
  for (const bool negative : {false, true}) {
    const std::string sign = negative ? "-" : "";
    const auto word = [&](int suffix) {
      return sign + "D.000000" + std::to_string(suffix) + "E-2";
    };
    require(!core::evaluate_raw_right_decimal_scale(word(8)) &&
                !core::evaluate_raw_right_power10_product(4, word(8)),
            "a mutating suffix must not inherit the exact scalar-product proof");
    for (const bool large_accumulator : {false, true}) {
      emulator::MK61 raw, reference;
      for (auto* calc : {&raw, &reference}) {
        calc->set_register("0", word(8));
        calc->set_register("8", sign + "0.1");
        calc->set_register("9", "10000");
        calc->set_register("a", large_accumulator ? "44444.4" : "1");
      }
      for (int suffix = 8; suffix >= 5; --suffix) {
        const std::string destination = std::to_string(suffix - 1);
        for (auto* calc : {&raw, &reference}) {
          // Accumulator + 10000 * coefficient; save the unrounded-by-addition
          // product separately, and write the sum through the evolving R0.
          calc->load_program({0x6a, 0x69, calc == &raw ? 0x60 : 0x68,
                              0x12, 0x4b, 0x10, 0xb0, 0x50});
          calc->press_sequence({"В/О", "С/П"});
          require(calc->run_until_stable(600, 4).stopped,
                  "fractional selector product must stop");
          calc->set_register("c", word(suffix - 1));
          require(calc->read_register("0") == calc->read_register("c") &&
                      calc->read_register(destination) == calc->read_register("x"),
                  "selector must update exactly one suffix digit and address its register");
        }
        require(raw.read_register("b") != reference.read_register("b"),
                "a nonzero suffix changes the separately observable product");
        require((raw.read_register(destination) == reference.read_register(destination)) ==
                    large_accumulator,
                "only the larger accumulator hides this product difference");
      }
    }
  }
  for (const auto& [digit, after_tangent] :
       std::vector<std::pair<char, std::string>>{{'B', "31"}, {'C', "60"}, {'D', "90"}}) {
    for (const bool negative : {false, true}) {
      const auto word = std::string(negative ? "-" : "") + digit + ".0000008E-2";
      for (const bool tangent : {false, true}) {
        emulator::MK61 calc({.extended = true, .angle_mode = "deg"});
        // Enter away from every destination; each target contains a stop.
        std::vector<int> program(105, 0x50);
        std::size_t pc = 16;
        program.at(pc++) = 0x6a;
        if (tangent) program.at(pc++) = 0x1e;
        program.at(pc++) = 0x4c;
        program.at(pc) = 0x8c;
        calc.load_program(program);
        calc.set_register("a", word);
        calc.press_sequence({"БП", "1", "6", "С/П"});
        require(calc.run_until_stable(600, 4).stopped &&
                    calc.program_counter() == (tangent ? after_tangent : "09"),
                "stable flow consumes the exact selector digits in each projection");
      }
    }
  }
}

core::RawWordSynthesisRequest request_for(int coefficient_exponent,
                                        const std::vector<int>& destinations) {
  core::RawWordSynthesisRequest request;
  for (const int sign : {1, -1}) {
    core::RawWordMode mode;
    mode.sign = sign;
    for (int input = -8; input <= 8; ++input)
      mode.right_products.push_back({input, input + coefficient_exponent, sign});
    mode.control = {
        {core::RawWordControlView::StoredWord, {"return", "a", {0}}, sign},
        {core::RawWordControlView::DegreeTangent, {"callback", "e", destinations}, sign}};
    request.modes.push_back(std::move(mode));
  }
  request.transitions = {{0, 1, core::RawWordTransitionKind::Negate},
                         {1, 0, core::RawWordTransitionKind::Negate}};
  return request;
}

void spaced_seed_setup_and_dispatch() {
  using core::mk61_trig::Function;
  for (const auto& word : power_seeds()) {
    const auto seed = core::decode_raw_power10_seed(word);
    if (!seed || !seed->spaced_f)
      continue;
    require(!core::decode_raw_single_hex_word(word) &&
                !core::evaluate_raw_right_decimal_scale(word),
            "a power-of-ten proof cannot justify arbitrary decimal multiplication");
    PreloadReport preload;
    preload.register_name = "a";
    preload.value = word;
    const auto setup = core::emit::lowering::compile_setup_program_with_preloads(
        {}, {}, {preload}, {});
    std::vector<int> bytes;
    for (const auto& step : setup.steps)
      bytes.push_back(step.opcode);
    emulator::MK61 calc({.angle_mode = "deg"});
    require(!bytes.empty() && calc.load_program(bytes).diagnostics.empty(),
            "spaced seed must have a real installer");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(500, 4).stopped, "raw installer must stop");
    calc.set_register("b", word);
    require(calc.read_register("a") == calc.read_register("b"),
            "setup did not deliver " + word);
    for (const auto function : {Function::Sin, Function::Tg}) {
      const auto fact = core::evaluate_raw_bcd_unary_indirect_selector(
          core::mk61_trig::AngleMode::Deg, function, word, "e");
      require(fact && fact->actual_flow_target >= 10 && fact->actual_flow_target < 100,
              "spaced seed must have a checked destination");
      // Check the significant mantissa before alignment, then exercise the
      // saved seed and the derived selector twice, without recharging.
      std::vector<int> program(105, 0x50);
      program[0] = 0x52;
      program[1] = 0x6a;
      program[2] = function == Function::Sin ? 0x1c : 0x1e;
      program[3] = 0x4e;
      program[5] = 0xaa;
      program[6] = 0xae;
      program[7] = 0xae;
      program[static_cast<std::size_t>(fact->actual_flow_target)] = 0x52;
      calc.set_register("c", fact->raw_result);
      calc.load_program(program);
      calc.press_sequence({"В/О", "С/П"});
      require(calc.run_until_stable(500, 4).stopped && calc.program_counter() == "05" &&
                  calc.read_register("e") == calc.read_register("c"),
              "installed raw operand has wrong unary image: " + word);
      calc.press("С/П");
      require(calc.run_until_stable(500, 4).stopped && calc.program_counter() == "09" &&
                  calc.read_register("a") == calc.read_register("b"),
              "repeated dispatch changed an address or seed: " + word);
      auto request = request_for(seed->exponent + 1, {fact->actual_flow_target});
      if (function == Function::Sin)
        for (auto& mode : request.modes)
          mode.control.back().view = core::RawWordControlView::DegreeSine;
      const auto solved = core::synthesize_raw_multirole_words(request);
      require(!solved.exhausted && std::any_of(solved.encodings.begin(), solved.encodings.end(),
                  [&](const auto& choice) {
                    return choice.words.at(seed->negative ? 1U : 0U) == word &&
                           core::certify_raw_multirole_words(choice, request);
                  }), "joint search must rediscover the installed word: " + word);
    }
  }
  for (const auto* invalid : {"D.0FE-3", "D.0EE-2", "D.00FE-2", "D.0F1E-2", "F.0FE-1"})
    require(!core::evaluate_raw_right_power10_product(1, invalid),
            "unproved nibble or order leaked into the product domain");
}

void addressed_decade_rom_contract() {
  using namespace mkpro;
  emulator::MK61 calc({.angle_mode = "deg"});
  const auto run = [&] {
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(500, 4).stopped, "addressed decade ROM probe stalled");
    return calc.read_register("X");
  };
  // Only test same-band translations here. A full-range certificate also
  // has to establish the bank, the number of debits and the exponent lattice.
  bool saw_difference = false;
  for (char high : std::string("ABCD")) {
    for (int low = 0; low < 100; ++low) {
      if (low % 10 != 0 && low % 10 != 9)
        continue;
      for (bool negative : {false, true}) {
        const std::string prefix = std::string(negative ? "-" : "") + high;
        const auto word = prefix + ".F0000" + std::to_string(100 + low).substr(1) + "E-2";
        require(!core::evaluate_raw_right_power10_product(4, word) &&
                    !core::evaluate_raw_right_decimal_scale(word),
                "rounded equality must not become exact product equality");
        PreloadReport w;
        w.register_name = "a";
        w.value = word;
        const auto setup = core::emit::lowering::compile_setup_program_with_preloads({}, {}, {w}, {});
        std::vector<int> bytes;
        for (const auto& step : setup.steps)
          bytes.push_back(step.opcode);
        require(calc.load_program(bytes).diagnostics.empty(), "invalid addressed seed setup");
        run();
        calc.set_register("b", word);
        require(calc.read_register("a") == calc.read_register("b"), "incorrect installer: " + word);
        const auto projection = core::evaluate_indirect_address(
            "a", word, core::IndirectOperationKind::Flow);
        require(projection && projection->actual_flow_target == low &&
                    projection->result_value == word &&
                    core::indirect_writeback_preserves_literal_word(*projection, word),
                "unstable low-pair projection: " + word);
        const auto sine = core::addressed_decade_sine(word);
        require(sine.has_value(), "missing degree sine observation");
        calc.set_register("b", *sine);
        calc.load_program({0x6a, 0x1c, 0x50});
        require(run() == calc.read_register("b"), "degree sine observation: " + word);
        const auto tangent = core::addressed_decade_tangent(word);
        require(tangent.has_value(), "missing degree observation");
        calc.set_register("b", *tangent);
        calc.load_program({0x6a, 0x1e, 0x50});
        require(run() == calc.read_register("b"), "degree observation: " + word);
        calc.load_program({0x61, 0x62, 0x15, 0x6c, 0x12, 0x11, 0x50});
        calc.set_register("1", "50000");
        bool matches = true;
        for (int k = 2; k <= 40; k += 2) {
          if (k > 20 && k % 4 != 0 && k % 10 != 0)
            continue;
          calc.set_register("2", std::to_string(k / 10) + "." + std::to_string(k % 10));
          calc.set_register("c", prefix + "E-2");
          const auto old = run();
          calc.set_register("c", word);
          const bool same = run() == old;
          require(k > 20 || same, "short lattice translation: " + word);
          matches = matches && same;
        }
        saw_difference = saw_difference || !matches;
        require(core::preserves_rounded_decade_update(word, 4, 48000, 52000) == matches,
                "rounded translation boundary: " + word);
        // Compare whole lattices to ROM, not just the largest exponent.
        // For each order probe all tenths in the last decade (where the
        // suffix may survive), a discarded decade and the first larger
        // order. The integral part of the lattice is checked separately.
        for (int order = 0, band = 1; order <= 7; ++order, band *= 10) {
          calc.set_register("1", std::to_string(5 * band));
          const auto equal_update = [&](int tenths) {
            calc.set_register("2", std::to_string(tenths / 10) + "." + std::to_string(tenths % 10));
            calc.set_register("c", prefix + "E-2");
            const auto plain = run();
            calc.set_register("c", word);
            return run() == plain;
          };
          bool last = true;
          if (order > 0) {
            for (int digit = 1; digit <= 10; ++digit) {
              const int exponent = digit * order;
              if (exponent > 10 * (order - 1))
                last = equal_update(exponent) && last;
            }
          }
          if (order > 1)
            require(equal_update(10 * (order - 1)), "discarded suffix changed ROM: " + word);
          const bool above = equal_update(10 * (order + 1));
          for (int width = 1; width <= order + 1; ++width) {
            const bool expected = width > order ? above : width < order || last;
            require(core::preserves_rounded_decade_update(word, width, band, 10 * band - 1) == expected,
                    "rounded lattice at order " + std::to_string(order) +
                    " width " + std::to_string(width) + ": " + word);
          }
        }
      }
    }
  }
  require(saw_difference &&
              !core::preserves_rounded_decade_update("A.F000010E-2", 4, 9999, 50000) &&
              !core::preserves_rounded_decade_update("B.F000020E-2", 4, 50000, 100000) &&
              core::preserves_rounded_decade_update("C.F000020E-2", 3, 25000, 75000) &&
              !core::preserves_rounded_decade_update("C.F000020E-2", 3, 2500, 7500) &&
              !core::preserves_rounded_decade_update("C.F000020E-2", 0, 25000, 75000) &&
              !core::preserves_rounded_decade_update("C.F000000E-2", 6, 25000, 75000) &&
              !core::preserves_rounded_decade_update("C.F000000E-2", 1, 0, 1) &&
              !core::preserves_rounded_decade_update("C.F000000E-2", 1, 100000000, 100000000) &&
              !core::decode_addressed_decade("C.F000021E-2") &&
              !core::decode_addressed_decade("D.F000029E-3"),
          "unknown lattices, orders and unconstructible mantissas must fail closed");
}

void synthesis_is_joint_and_independently_checked() {
  auto sine = request_for(-1, {87});
  for (auto& mode : sine.modes)
    mode.control.back().view = core::RawWordControlView::DegreeSine;
  const auto shifted = core::synthesize_raw_multirole_words(sine);
  require(!shifted.exhausted && shifted.encodings.size() == 1 &&
              shifted.encodings.front().words == std::vector<std::string>{"DE-2", "-DE-2"} &&
              core::certify_raw_multirole_words(shifted.encodings.front(), sine) &&
              !core::certify_raw_multirole_words(shifted.encodings.front(), request_for(-1, {87})),
          "changing the projection must invalidate an otherwise identical selector proof");
  auto alternate = request_for(0, {14, 39, 83});
  for (auto& mode : alternate.modes)
    mode.control.back().view = core::RawWordControlView::DegreeSine;
  require(core::synthesize_raw_multirole_words(alternate).encodings.size() == 3,
          "sine must solve multiple coefficients and unrelated layouts");
  auto request = request_for(-1, {88});
  const auto result = core::synthesize_raw_multirole_words(request);
  require(result.encodings.size() == 1U && !result.exhausted &&
              result.encodings[0].words == std::vector<std::string>{"DE-2", "-DE-2"} &&
              core::certify_raw_multirole_words(result.encodings[0], request),
          "coefficient, two addresses and the closed transition must synthesize one shared word");
  const auto other = core::synthesize_raw_multirole_words(request_for(-2, {65}));
  require(other.encodings.size() == 1U &&
              other.encodings[0].words == std::vector<std::string>{"CE-3", "-CE-3"},
          "changing consumer constraints must synthesize a different word");
  const auto freedom = core::synthesize_raw_multirole_words(request_for(0, {9, 26, 55}));
  require(freedom.encodings.size() == 3U,
          "layout freedom must retain all independently certified word/target alternatives");
  const auto repeat = core::synthesize_raw_multirole_words(request_for(0, {9, 26, 55}));
  require(repeat.work == freedom.work && repeat.encodings.size() == freedom.encodings.size(),
          "search work and alternatives must be deterministic");
  for (std::size_t i = 0; i < freedom.encodings.size(); ++i)
    require(repeat.encodings[i].words == freedom.encodings[i].words &&
                repeat.encodings[i].target_bindings == freedom.encodings[i].target_bindings,
            "deterministic search must include target assignments");
  auto forged = result.encodings[0];
  forged.words[1] = "-CE-2";
  require(!core::certify_raw_multirole_words(forged, request), "forged state edge must fail");
  forged = result.encodings[0];
  forged.target_bindings["callback"] = 89;
  require(!core::certify_raw_multirole_words(forged, request), "stale layout certificate must fail");
  require(core::synthesize_raw_multirole_words(request_for(-2, {88})).encodings.empty(),
          "arithmetic and control requirements must be intersected, not accepted separately");
  request.modes[1].control[1].address.identity = "another-callback";
  require(core::synthesize_raw_multirole_words(request).encodings.empty(),
          "different logical destinations must not silently share one physical cell");
  request = request_for(-1, {88});
  request.angle_mode = core::mk61_trig::AngleMode::Rad;
  require(core::synthesize_raw_multirole_words(request).encodings.empty(),
          "unsupported angle mode must fail closed");
  request = request_for(-1, {88});
  request.transitions[0].kind = core::RawWordTransitionKind::Identity;
  require(core::synthesize_raw_multirole_words(request).encodings.empty(),
          "consumer-equivalent rows must also satisfy every state transition");
  request = request_for(-1, {88});
  request.modes[0].control[0].address.selector = "3";
  require(core::synthesize_raw_multirole_words(request).encodings.empty(),
          "a decrementing selector is not an immutable dual-use word");
  const auto bounded = core::synthesize_raw_multirole_words(request_for(0, {9, 26, 55}),
      {.maximum_work = 2, .maximum_candidates = 64});
  require(bounded.exhausted && bounded.work <= 2U,
          "search exhaustion must be explicit rather than an impossibility claim");
  const auto capped = core::synthesize_raw_multirole_words(request_for(0, {9, 26, 55}),
      {.maximum_work = 4096, .maximum_candidates = 1});
  require(capped.exhausted && capped.encodings.size() == 1U,
          "candidate bound must retain valid results and report incompleteness");
}

} // namespace

int main() {
  try {
    complete_rom_product_domain();
    complete_rom_direct_selector_domain();
    fractional_selector_product_observations();
    spaced_seed_setup_and_dispatch();
    addressed_decade_rom_contract();
    synthesis_is_joint_and_independently_checked();
    std::cout << "raw_multirole_word_test: ok\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "raw_multirole_word_test: " << error.what() << '\n';
    return 1;
  }
}
