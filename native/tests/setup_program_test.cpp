#include "mkpro/compiler.hpp"
#include "mkpro/core/emit/lowering/proc_raw_setup.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace mkpro::tests {

namespace {

bool has_setup_optimization_detail(const SetupProgramReport& report, const std::string& name,
                                   const std::string& detail) {
  return std::any_of(report.optimizations.begin(), report.optimizations.end(),
                     [&](const OptimizationReport& item) {
                       return item.name == name && item.detail.find(detail) != std::string::npos;
                     });
}

std::vector<int> step_opcodes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> codes;
  codes.reserve(steps.size());
  for (const ResolvedStep& step : steps)
    codes.push_back(step.opcode);
  return codes;
}

} // namespace

void setup_program_matches_typescript_contract() {
  const CompileOptions options;
  {
    const auto setup = core::emit::lowering::compile_setup_program_with_preloads(
        {}, {}, {{.register_name = "8", .value = "-0.000001"}}, options);
    require(setup.steps.size() <= 7, "use the shorter VP entry for a small negative constant");
    emulator::MK61 calc;
    require(calc.load_program(step_opcodes(setup.steps)).diagnostics.empty(), "load small preload");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(1000, 6).stopped, "small preload setup stops");
    // Read R8 and scale back by 10^6 to check both signs on the ROM.
    require(calc.load_program({0x68, 0x06, 0x15, 0x12, 0x50}).diagnostics.empty(),
            "load small preload check");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(1000, 6).stopped && calc.display_text() == "-1,",
            "the installed value must equal -1e-6");
  }
  for (const std::string raw : {"CE-2", "-CE-2", "DE-2", "-DE-2", "AE-2", "BE-2"}) {
    CompileResult sample;
    sample.implemented = true;
    sample.preloads = {
        {.register_name = "2", .value = "stack.X", .setup_target_name = "input",
         .setup_input_values = {0, 3}},
        {.register_name = "7", .value = "613"},
        {.register_name = "b", .value = raw},
        {.register_name = "8", .value = "24"},
    };
    sample.setup_program = core::emit::lowering::compile_setup_program_with_preloads(
        {}, {}, sample.preloads, options);
    const auto original = step_opcodes(sample.setup_program->steps);
    const auto prefix = [](int second) {
      return std::vector<ResolvedStep>{{.address = 0, .opcode = 0x52},
                                       {.address = 1, .opcode = 0x62},
                                       {.address = 2, .opcode = second},
                                       {.address = 3, .opcode = 0x50}};
    };
    sample.steps = prefix(0x25);
    core::emit::lowering::compact_delivered_setup(sample, options);
    require(step_opcodes(sample.setup_program->steps) == original,
            "a rotation exposes the discarded operand; keep the original installer");
    sample.steps = prefix(0x68);
    core::emit::lowering::compact_delivered_setup(sample, options);
    const auto candidate = step_opcodes(sample.setup_program->steps);
    const bool decimal_mask = raw.find_first_of("CD") != std::string::npos;
    require(candidate.size() + (decimal_mask ? 2U : 0U) == original.size(),
            "only decimal XOR masks shorten a raw installer: " + raw);
    for (const std::string entry : {"0", "3"}) {
      const auto run = [&](const std::vector<int>& program) {
        emulator::MK61 calc;
        require(calc.load_program(program).diagnostics.empty(), "load checked raw setup");
        calc.press_sequence({"9", "В↑", "6", "В↑", entry, "В/О", "С/П"});
        require(calc.run_until_stable(1000, 6).stopped, "checked raw setup stops");
        require(calc.load_program(step_opcodes(sample.steps)).diagnostics.empty(), "load entry");
        calc.press_sequence({"В/О", "С/П"});
        require(calc.run_until_stable(1000, 6).stopped, "entry stops");
        std::vector<std::string> observed;
        for (const auto* reg : {"2", "7", "8", "b", "X", "Y", "Z", "T", "X1"})
          observed.push_back(calc.read_register(reg));
        return observed;
      };
      require(run(original) == run(candidate), "ROM raw setup handoff: " + raw);
    }
  }

  const std::vector<PreloadReport> duplicate_preloads = {
      PreloadReport{.register_name = "7", .value = "42", .counts_against_program = false},
      PreloadReport{.register_name = "8", .value = "42", .counts_against_program = false},
      PreloadReport{.register_name = "7", .value = "42", .counts_against_program = false},
  };

  const SetupProgramReport report = core::emit::lowering::compile_setup_program_with_preloads(
      {}, {}, duplicate_preloads, options);

  require(has_setup_optimization_detail(report, "duplicate-preload-store-reuse", "R7, R8"),
          "duplicate setup preloads should report TS duplicate-preload-store-reuse");
  require(has_setup_optimization_detail(report, "duplicate-preload-register-elision", "R7"),
          "duplicate setup preloads should report TS duplicate-preload-register-elision");

  const std::size_t stores_to_r7 =
      static_cast<std::size_t>(std::count_if(report.steps.begin(), report.steps.end(),
                                            [](const ResolvedStep& step) {
                                              return step.comment == "setup R7";
                                            }));
  require(stores_to_r7 == 1U, "duplicate setup preload should store R7 only once");

  for (const std::string mode : {"rad", "deg", "grd"}) {
    const SetupProgramReport mode_report = core::emit::lowering::compile_setup_program_with_preloads(
        {}, {}, {}, options, mode);
    require(has_setup_optimization_detail(mode_report, "expected-mode-setup-check",
                                          "expected_mode(\"" + mode + "\")"),
            "expected mode setup check should report mode " + mode);
    require(std::any_of(mode_report.steps.begin(), mode_report.steps.end(),
                        [&](const ResolvedStep& step) {
                          return step.opcode == 0x1d && step.comment.has_value() &&
                                 *step.comment == "expected_mode(\"" + mode + "\") cosine";
                        }),
            "expected mode setup check should emit cosine for " + mode);
    require(std::any_of(mode_report.steps.begin(), mode_report.steps.end(),
                        [&](const ResolvedStep& step) {
                          return step.opcode == 0x18 && step.comment.has_value() &&
                                 *step.comment == "expected_mode(\"" + mode + "\") domain guard";
                        }),
            "expected mode setup check should emit domain guard for " + mode);
    const auto first_commented_it =
        std::find_if(mode_report.steps.begin(), mode_report.steps.end(),
                     [](const ResolvedStep& step) {
                       return step.comment.has_value() && !step.comment->empty();
                     });
    require(first_commented_it != mode_report.steps.end() &&
                first_commented_it->comment->starts_with("expected_mode(\"" + mode + "\")"),
            "expected mode setup guard should be first when setup has no input preloads");
  }

  const SetupProgramReport guarded_preload_report =
      core::emit::lowering::compile_setup_program_with_preloads(
          {}, {}, {PreloadReport{.register_name = "1", .value = "100"}}, options, "rad");
  const auto guard_it = std::find_if(guarded_preload_report.steps.begin(),
                                    guarded_preload_report.steps.end(),
                                    [](const ResolvedStep& step) {
                                      return step.comment == "expected_mode(\"rad\") domain guard";
                                    });
  const auto setup_it = std::find_if(guarded_preload_report.steps.begin(),
                                    guarded_preload_report.steps.end(),
                                    [](const ResolvedStep& step) {
                                      return step.comment == "setup R1";
                                    });
  require(guard_it != guarded_preload_report.steps.end() &&
              setup_it != guarded_preload_report.steps.end() && guard_it < setup_it,
          "expected mode setup guard should run before non-input state preload setup");
  require(has_setup_optimization_detail(guarded_preload_report, "expected-mode-setup-check",
                                        "guard with probe 100"),
          "first expected mode setup guard should use its own probe instead of a future preload");
  const auto guarded_codes = step_opcodes(guarded_preload_report.steps);
  require(guarded_codes.size() >= 2 && guarded_codes[0] == 2 && guarded_codes[1] == 0x15,
          "the radian guard should form 100 in two cells");
  for (const std::string mode : {"rad", "deg", "grad"}) {
    emulator::MK61 calc({.angle_mode = mode});
    require(calc.load_program(guarded_codes).diagnostics.empty(), "load radian guard");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(300, 6).stopped &&
                calc.read_register("1") == (mode == "rad" ? "100," : "0,"),
            "only radians may reach the first preload in the guarded setup");
  }

  const SetupProgramReport stack_guarded_preload_report =
      core::emit::lowering::compile_setup_program_with_preloads(
          {},
          {},
          {
              PreloadReport{.register_name = "0", .value = "stack.X"},
              PreloadReport{.register_name = "1", .value = "100"},
          },
          options, "rad");
  const auto stack_setup_it =
      std::find_if(stack_guarded_preload_report.steps.begin(),
                   stack_guarded_preload_report.steps.end(),
                   [](const ResolvedStep& step) { return step.comment == "setup R0"; });
  const auto stack_guard_it =
      std::find_if(stack_guarded_preload_report.steps.begin(),
                   stack_guarded_preload_report.steps.end(), [](const ResolvedStep& step) {
                     return step.comment == "expected_mode(\"rad\") domain guard";
                   });
  const auto numeric_setup_it =
      std::find_if(stack_guarded_preload_report.steps.begin(),
                   stack_guarded_preload_report.steps.end(),
                   [](const ResolvedStep& step) { return step.comment == "setup R1"; });
  require(stack_setup_it != stack_guarded_preload_report.steps.end() &&
              stack_guard_it != stack_guarded_preload_report.steps.end() &&
              numeric_setup_it != stack_guarded_preload_report.steps.end() &&
              stack_setup_it < stack_guard_it && stack_guard_it < numeric_setup_it,
          "expected mode setup guard should run immediately after stack input setup and before "
          "other state preload setup");

  const SetupProgramReport x2_guarded_preload_report =
      core::emit::lowering::compile_setup_program_with_preloads(
          {},
          {},
          {
              PreloadReport{.register_name = "0", .value = "stack.X2"},
              PreloadReport{.register_name = "1", .value = "stack.X"},
              PreloadReport{.register_name = "2", .value = "100"},
          },
          options, "rad");
  const auto x_store_it =
      std::find_if(x2_guarded_preload_report.steps.begin(),
                   x2_guarded_preload_report.steps.end(),
                   [](const ResolvedStep& step) { return step.comment == "setup R1"; });
  const auto x2_restore_it =
      std::find_if(x2_guarded_preload_report.steps.begin(),
                   x2_guarded_preload_report.steps.end(), [](const ResolvedStep& step) {
                     return step.opcode == 0x0a && step.comment == "setup R0 from stack.X2";
                   });
  const auto x2_store_it =
      std::find_if(x2_guarded_preload_report.steps.begin(),
                   x2_guarded_preload_report.steps.end(),
                   [](const ResolvedStep& step) { return step.comment == "setup R0"; });
  const auto x2_guard_it =
      std::find_if(x2_guarded_preload_report.steps.begin(),
                   x2_guarded_preload_report.steps.end(), [](const ResolvedStep& step) {
                     return step.comment == "expected_mode(\"rad\") domain guard";
                   });
  const auto x2_numeric_setup_it =
      std::find_if(x2_guarded_preload_report.steps.begin(),
                   x2_guarded_preload_report.steps.end(),
                   [](const ResolvedStep& step) { return step.comment == "setup R2"; });
  require(x_store_it != x2_guarded_preload_report.steps.end() &&
              x2_restore_it != x2_guarded_preload_report.steps.end() &&
              x2_store_it != x2_guarded_preload_report.steps.end() &&
              x2_guard_it != x2_guarded_preload_report.steps.end() &&
              x2_numeric_setup_it != x2_guarded_preload_report.steps.end() &&
              x_store_it < x2_restore_it && x2_restore_it < x2_store_it &&
              x2_store_it < x2_guard_it && x2_guard_it < x2_numeric_setup_it,
          "stack.X2 setup should run after stack.X storage and before mode/numeric setup");

  const SetupProgramReport full_stack_report =
      core::emit::lowering::compile_setup_program_with_preloads(
          {},
          {},
          {
              PreloadReport{.register_name = "0", .value = "stack.X"},
              PreloadReport{.register_name = "1", .value = "stack.Y"},
              PreloadReport{.register_name = "2", .value = "stack.Z"},
              PreloadReport{.register_name = "3", .value = "stack.T"},
              PreloadReport{.register_name = "5", .value = "99"},
          },
          options);
  emulator::MK61 calc;
  calc.set_register("x", "11");
  calc.set_register("y", "22");
  calc.set_register("z", "33");
  calc.set_register("t", "44");
  calc.load_program(step_opcodes(full_stack_report.steps));
  calc.press_sequence({"В/О", "С/П"});
  const emulator::RunResult full_stack_run = calc.run_until_stable(500, 5);
  require(full_stack_run.stopped, "full stack setup program should stop");
  const std::string stored_x = calc.read_register("0");
  const std::string stored_y = calc.read_register("1");
  const std::string stored_z = calc.read_register("2");
  const std::string stored_t = calc.read_register("3");
  require(stored_x == "11,", "stack.X setup should store initial X, got " + stored_x);
  require(stored_y == "22,", "stack.Y setup should store initial Y, got " + stored_y);
  require(stored_z == "33,", "stack.Z setup should store initial Z, got " + stored_z);
  require(stored_t == "44,", "stack.T setup should store initial T, got " + stored_t);
  require(calc.read_register("5") == "99,", "numeric setup should still run after stack setup");

  const auto check_scale = [&](const std::string& literal, const std::vector<int>& original,
                               std::size_t saved) {
    const auto setup = core::emit::lowering::compile_setup_program_with_preloads(
        {}, {}, {{.register_name = "8", .value = literal}}, options);
    const auto code = step_opcodes(setup.steps);
    require(code.size() + saved == original.size(), "wrong setup entry cost for " + literal);
    const auto run = [&](const std::vector<int>& bytes) {
      emulator::MK61 machine;
      machine.set_register("x", "234");
      machine.set_register("y", "567");
      require(machine.load_program(bytes).diagnostics.empty(), "load decimal entry");
      machine.press_sequence({"В/О", "С/П"});
      require(machine.run_until_stable(500, 5).stopped, "decimal entry must stop");
      return std::vector<std::string>{machine.read_register("8"), machine.read_register("x"),
          machine.read_register("y"), machine.read_register("z"), machine.read_register("t")};
    };
    require(run(code) == run(original), "lost an exact decimal digit or stack lane for " + literal);
  };
  check_scale("0.81924008", {8, 0x0a, 1, 9, 2, 4, 0, 0, 8, 0x0c, 1, 0x0b, 0x48, 0x50}, 1);
  check_scale("-1.2345678E-2", {1, 0x0a, 2, 3, 4, 5, 6, 7, 8, 0x0b, 0x0c, 2, 0x0b, 0x48, 0x50}, 1);
  check_scale("0.0012345678", {1, 0x0a, 2, 3, 4, 5, 6, 7, 8, 0x0c, 3, 0x0b, 0x48, 0x50}, 0);

  // Address words A0-A4 are not the decimal values 100-104. Exercise the
  // executable setup and two subsequent indirect transfers on the real ROM.
  for (const int target : {14, 99, 100, 101, 102, 103, 104}) {
    const std::string selector = target == 14 ? "C6" :
        target == 99 ? "99" : "A" + std::to_string(target - 100);
    const std::vector<PreloadReport> preloads{
        {.register_name = "7", .value = selector},
        {.register_name = "8", .value = "42"},
    };
    const SetupProgramReport address_setup =
        core::emit::lowering::compile_setup_program_with_preloads({}, {}, preloads, options);
    require(preloads.front().value == selector,
            "executable address encoding must not mutate preload provenance");
    emulator::MK61 address_calc;
    require(address_calc.load_program(step_opcodes(address_setup.steps)).diagnostics.empty(),
            "address setup should fit hardware");
    address_calc.press_sequence({"В/О", "С/П"});
    require(address_calc.run_until_stable(2000, 6).stopped, "address setup should stop");
    require(address_calc.read_register("8") == "42,",
            "address synthesis must preserve other setup registers");
    require(has_setup_optimization_detail(address_setup, "formal-address-preload-encoding",
                                          std::to_string(target)) == (target >= 100),
            "only non-decimal physical selectors require BCD synthesis");
    require(has_setup_optimization_detail(address_setup, "formal-address-fraction-entry",
                                          "R7") == (target >= 100),
            "only physical high addresses may use the normalized selector recipe");
    std::vector<int> main(105, 0x54);
    main[0] = 0x07;
    main[1] = 0x87;
    main[2] = 0x50;
    main.at(static_cast<std::size_t>(target)) = 0x50;
    require(address_calc.load_program(main).diagnostics.empty(),
            "indirect-address probe should fit hardware");
    const std::string expected_pc = target < 99 ? std::to_string(target + 1) :
        "-" + std::to_string(target - 99);
    for (int attempt = 0; attempt < 2; ++attempt) {
      address_calc.press_sequence({"В/О", "С/П"});
      require(address_calc.run_until_stable(2000, 6).stopped &&
                  address_calc.display_text() == "7," &&
                  address_calc.program_counter() == expected_pc,
              "setup selector " + selector + " should repeatedly reach its physical target");
    }
  }

  const SetupProgramReport decimal_setup =
      core::emit::lowering::compile_setup_program_with_preloads(
          {}, {}, {{.register_name = "7", .value = "100"}}, options);
  emulator::MK61 decimal_calc;
  decimal_calc.load_program(step_opcodes(decimal_setup.steps));
  decimal_calc.press_sequence({"В/О", "С/П"});
  require(decimal_calc.run_until_stable(2000, 6).stopped &&
              decimal_calc.read_register("7") == "100,",
          "ordinary decimal 100 must not be reinterpreted as an address word");

  CompileOptions expanded_options;
  expanded_options.feature_profile = FeatureProfile::Mk61SMiniExpanded;
  for (int target = 105; target <= 111; ++target) {
    const std::string selector = target < 110 ? "A" + std::to_string(target - 100) :
        "B" + std::to_string(target - 110);
    const SetupProgramReport expanded_setup =
        core::emit::lowering::compile_setup_program_with_preloads(
            {}, {}, {{.register_name = "7", .value = selector}}, expanded_options);
    emulator::MK61 word_calc;
    word_calc.load_program(step_opcodes(expanded_setup.steps));
    word_calc.press_sequence({"В/О", "С/П"});
    const std::string expected_word = target < 110 ? "-" + std::to_string(target - 100) :
        "L" + std::to_string(target - 110);
    const bool stopped = word_calc.run_until_stable(2000, 6).stopped;
    std::string actual_word = word_calc.read_register("7");
    while (!actual_word.empty() && actual_word.back() == ' ')
      actual_word.pop_back();
    require(stopped && actual_word == expected_word + ",",
            "expanded setup must preserve " + selector + ", not a stock-model alias: expected " +
                expected_word + ", got " + actual_word);
  }
}

void setup_input_domains_match_rom() {
  CompileOptions options;
  options.disable_candidate_search = true;
  const auto compiled = compile_source(R"(
program SetupChoices {
  state {
    input_x: packed = stack.X in {0, 4}
    input_y: packed = stack.Y in {-2, 7}
    input_y_again: packed = stack.Y
    input_z: packed = stack.Z in {11}
    input_t: packed = stack.T in {23}
    marker: packed = 99
  }
  halt(input_x + input_y + input_y_again + input_z + input_t + marker)
}
)", options);
  require(compiled.implemented && compiled.diagnostics.empty() && compiled.setup_program,
          "visible stack input domains must compile into setup");
  require(compiled.listing.find("one of {-2, 7} in Y") != std::string::npos,
          "the setup listing must tell the user which values to enter");
  require(std::any_of(compiled.preloads.begin(), compiled.preloads.end(),
                      [](const PreloadReport& preload) {
                        return preload.value == "stack.Y" &&
                               preload.setup_input_values == std::vector<int>{-2, 7};
                      }),
          "the delivered startup facts must retain the exact finite set");

  const auto setup = step_opcodes(compiled.setup_program->steps);
  const auto game = step_opcodes(compiled.steps);
  const std::string& marker = compiled.registers.at("marker");
  const auto run = [&](const std::array<std::string, 4>& words, bool accepted) {
    emulator::MK61 calc;
    require(calc.load_program(setup).diagnostics.empty(), "domain guards must fit real ROM memory");
    calc.set_register("X", words[0])
        .set_register("Y", words[1])
        .set_register("Z", words[2])
        .set_register("T", words[3])
        .set_register(marker, "77");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(2000, 6).stopped, "setup must reach a definite stop");
    if (!accepted) {
      require(calc.read_register(marker) == "77,", "invalid input must stop before other setup");
      calc.press("С/П");
      require(calc.run_until_stable(2000, 6).stopped && calc.read_register(marker) == "77,",
              "resuming the input error must not skip the remaining setup checks");
      return;
    }
    require(calc.read_register(marker) == "99,", "accepted inputs must finish setup");
    int total = 99 + std::stoi(words[1]);
    for (const auto& word : words)
      total += std::stoi(word);
    require(calc.load_program(game).diagnostics.empty(), "the main probe must fit ROM memory");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(2000, 6).stopped &&
                calc.display_text() == std::to_string(total) + ",",
            "all four verified input words and the shared Y alias must reach the main program");
  };
  run({"0", "-2", "11", "23"}, true);
  run({"4", "7", "11", "23"}, true);
  run({"2", "7", "11", "23"}, false);
  run({"0", "0", "11", "23"}, false);
  run({"4", "7", "11.1", "23"}, false);
  run({"4", "7", "11", "22"}, false);

  const auto x2 = compile_source(R"(
program HiddenSetupChoice {
  state { hidden: packed = stack.X2 in {
      0
    }
    marker: packed = 99
  }
  halt(hidden + marker)
}
)", options);
  require(x2.implemented && x2.diagnostics.empty() && x2.setup_program,
          "the same declaration must work for stack.X2");
  emulator::MK61 hidden_calc;
  require(hidden_calc.load_program(step_opcodes(x2.setup_program->steps)).diagnostics.empty(),
          "the X2 setup must fit ROM memory");
  hidden_calc.press_sequence({"В/О", "С/П"});
  require(hidden_calc.run_until_stable(2000, 6).stopped &&
              hidden_calc.read_register(x2.registers.at("marker")) == "99,",
          "a captured zero X2 word must pass its domain check");

  for (const std::string declaration : {
           "input_x: packed = stack.X in {}",
           "input_x: packed = stack.X in {1, 1}",
           "input_x: packed = stack.X in {1,}",
           "input_x: packed = stack.X in {1.5}",
           "input_x: packed = stack.X in {100000000}",
           "input_x: packed = stack.R0 in {1}",
           "input_x: packed = stack.X in {1}\n    other_x: packed = stack.X in {2}",
           "setup_input stack.X in {1}\n    input_x: packed = stack.X",
       }) {
    const auto invalid = compile_source(
        "program BadSetupChoice {\n  state {\n    " + declaration +
            "\n  }\n  halt(input_x)\n}\n",
        options);
    require(!invalid.implemented && !invalid.diagnostics.empty(),
            "malformed or unused setup input contract must be rejected: " + declaration);
  }
  const auto incompatible = compile_source(R"(
program ConflictingSetupRange {
  state {
    field: counter 0..3 = stack.Y in {0, 4}
  }
  halt(field)
}
)", options);
  require(!incompatible.implemented && !incompatible.diagnostics.empty(),
          "the setup domain cannot contradict the destination field's declared range");
}

} // namespace mkpro::tests
