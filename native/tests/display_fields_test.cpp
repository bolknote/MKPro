#include "control_flow_test_support.hpp"

#include <algorithm>

namespace mkpro::tests {
namespace {

std::string screen(const std::string& body) {
  return "program Screen {\nstate {\na: counter 0..9 = 1\nb: counter 0..99 = 20\n}\n" + body +
         "\n}";
}

void initialize(emulator::MK61& calc, const CompileResult& program, const std::string& body) {
  if (program.setup_program)
    control_flow::run_listing(calc, program.setup_program->steps, body + " setup");
  else
    for (const auto& preload : program.preloads)
      calc.set_register(preload.register_name, preload.value);
}

void check_screen(const std::string& body, const std::string& expected, int b = 20,
                  bool resume = false, int a = 1) {
  const auto program = control_flow::compile_probe(screen(body));
  emulator::MK61 calc;
  initialize(calc, program, body);
  if (program.registers.contains("a"))
    calc.set_register(program.registers.at("a"), std::to_string(a));
  if (program.registers.contains("b"))
    calc.set_register(program.registers.at("b"), std::to_string(b));
  control_flow::run_listing(calc, program.steps, body);
  require(calc.display_text() == expected,
          body + " expected '" + expected + "' got '" + calc.display_text() + "'");
  if (resume) {
    calc.press("С/П");
    require(calc.run_until_stable(1000, 6).stopped && calc.display_text() == "7,",
            body + " must resume");
  }
}

bool stack_frame(const CompileResult& program) {
  return std::any_of(program.optimizations.begin(), program.optimizations.end(),
                     [](const auto& opt) { return opt.name == "running-frame-stack-pair"; });
}

void check_stack_frames() {
  const auto compile = [](const std::string& order, const std::string& layers,
                          bool defer = false, const std::string& background = "LLLLLLLL") {
    const std::string source = R"mkpro(
program Lights {
  state {
    left: counter 0..8 = 2
    right: counter 0..8 = 6
    ticks: counter 1..99 = 20
  }
  preview(frame(")mkpro" + background + R"mkpro(", )mkpro" + order + ", " + layers + R"mkpro())
  pause()
  halt(7)
}
)mkpro";
    CompileOptions options;
    options.disable_candidate_search = true;
    options.defer_temporary_registers = defer;
    const auto result = compile_source(source, options);
    require(result.implemented && result.diagnostics.empty(), "stack frame must compile");
    return result;
  };
  const auto pair = compile("ticks", R"(at(left, "8"), at(right, "L"))");
  const auto deferred = compile("ticks", R"(at(left, "8"), at(right, "L"))", true);
  require(stack_frame(deferred) && deferred.registers.size() + 2U <= pair.registers.size(),
          "a stack-only body and leader must not reserve registers");
  const auto clear = compile("0", R"(at(left, "8"))");
  const auto lead = compile("20", R"(at(1, "7"))");
  require(stack_frame(pair) && stack_frame(clear) && stack_frame(lead),
          "literal masks should be stack scheduled with or without a loop");
  for (const auto& [a, b] : std::vector<std::pair<int, int>>{
           {0, 0}, {1, 0}, {0, 1}, {1, 1}, {2, 1}, {1, 8}, {2, 2}, {7, 3}, {8, 8}}) {
    std::string cells = "LLLLLLLL";
    if (a)
      cells.at(static_cast<std::size_t>(a - 1)) = '8';
    if (b)
      cells.at(static_cast<std::size_t>(b - 1)) = 'L';
    cells.insert(1, ",");
    for (const auto* emitted : {&pair, &deferred}) {
      emulator::MK61 calc;
      initialize(calc, *emitted, "stack pair");
      calc.set_register(emitted->registers.at("left"), std::to_string(a));
      calc.set_register(emitted->registers.at("right"), std::to_string(b));
      calc.set_register(emitted->registers.at("ticks"), "37");
      control_flow::run_listing(calc, emitted->steps, "stack pair");
      require(calc.display_text() == cells + " 37", "ordered frame: " + calc.display_text());
      calc.press("С/П");
      require(calc.run_until_stable(1000, 6).stopped && calc.display_text() == "7,",
              "stack frame must finish number entry");
    }
  }
  emulator::MK61 calc;
  initialize(calc, clear, "stack AND");
  calc.set_register(clear.registers.at("left"), "8");
  control_flow::run_listing(calc, clear.steps, "stack AND");
  require(calc.display_text() == "L,LLLLLL8", "AND must retain the leading L");
  emulator::MK61 single;
  initialize(single, lead, "stack leader");
  control_flow::run_listing(single, lead.steps, "stack leader");
  require(single.display_text() == "7,LLLLLLL 20", "leader-only frame must preserve the body");
  // A carry into the leading digit can be harmless (6 OR 2 == 6),
  // but no anchor is neutral for both clipped positions on the second row.
  for (const char digit : {'6', '8'}) {
    const std::string base(8, digit);
    const auto overlay = compile("20", R"(at(left, "E"))", true, base);
    const bool folded = std::any_of(overlay.optimizations.begin(), overlay.optimizations.end(),
        [](const auto& opt) { return opt.name == "neutral-frame-mask-anchor"; });
    require(stack_frame(overlay) && folded == (digit == '6'),
            "mask spill proof must include the first body cell");
    for (int position = 0; position <= 8; ++position) {
      emulator::MK61 screen;
      initialize(screen, overlay, "mask spill");
      screen.set_register(overlay.registers.at("left"), std::to_string(position));
      control_flow::run_listing(screen, overlay.steps, "mask spill");
      std::string expected;
      for (int cell = 1; cell <= 8; ++cell) {
        expected += position == cell ? "Е" : std::string(1, digit);
        if (cell == 1)
          expected += ",";
      }
      require(screen.display_text() == expected + " 20",
              "mask spill at " + std::to_string(position) + ": " + screen.display_text());
    }
  }

  const auto incompatible = compile("20", R"(at(left, "8"), at(right, "5"))");
  require(!stack_frame(incompatible), "a non-nested nibble set needs both clear and paint");
  const auto fallback = compile("20", R"(at(left, "8"), at(right, "5"))", true);
  require(!stack_frame(fallback), "defer must not force a stack schedule");
  emulator::MK61 materialized;
  initialize(materialized, fallback, "late frame scratch");
  control_flow::run_listing(materialized, fallback.steps, "late frame scratch");
  require(materialized.display_text() == "L,8LLL5LL 20",
          "materialized frame: " + materialized.display_text());
  materialized.press("С/П");
  require(materialized.run_until_stable(1000, 6).stopped && materialized.display_text() == "7,",
          "materialized frame must resume");
}

void check_frame_planes() {
  const auto compile = [](const std::string& layers, bool defer = false) {
    const std::string source = R"mkpro(
program Signal {
  state {
    mode: counter 0..4 = 1
    marker: counter 0..10 = 0
    count: counter -2..45 = 20
  }
  preview(frame("--------", count, )mkpro" + layers + R"mkpro())
  pause()
  halt(7)
}
)mkpro";
    CompileOptions options;
    options.disable_candidate_search = true;
    options.defer_temporary_registers = defer;
    const auto result = compile_source(source, options);
    require(result.implemented && result.diagnostics.empty(), "frame fixture should compile");
    return result;
  };
  const auto selected = [](const CompileResult& result) {
    return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                       [](const auto& entry) { return entry.name == "running-frame-plane-selection"; });
  };
  const auto screen_at = [](const CompileResult& program, int mode, int marker,
                            const std::string& expected) {
    emulator::MK61 calc;
    initialize(calc, program, "running frame");
    calc.set_register(program.registers.at("mode"), std::to_string(mode));
    calc.set_register(program.registers.at("marker"), std::to_string(marker));
    control_flow::run_listing(calc, program.steps, "running frame");
    require(calc.display_text() == expected,
            "frame expected '" + expected + "', got '" + calc.display_text() + "'");
  };
  // The new glyph must cover either old body, including a cell which
  // sometimes has fewer bits set than the initial background.
  const auto moving = compile(R"(at(3 + 2 * sign(mode), "8"), at(1, mode), at(marker, "E"))");
  require(selected(moving), "finite correlated layers must select a precomputed plane");
  screen_at(moving, 1, 1, "Е,---8--- 20");
  screen_at(moving, 4, 5, "4,---Е--- 20");
  screen_at(moving, 2, 2, "2,Е--8--- 20");
  screen_at(moving, 3, 8, "3,---8--Е 20");
  screen_at(moving, 4, 9, "4,---8--- 20");

  const auto conditional = compile(
      R"(at(4 * (1 - sign(mode)), "8"), at(sign(mode), mode), at(marker, "E"))");
  require(selected(conditional), "both clipped layers should be evaluated on the same input");
  screen_at(conditional, 0, 0, "-,--8---- 20");
  screen_at(conditional, 0, 3, "-,-Е8---- 20");
  screen_at(conditional, 4, 10, "4,------- 20");
  const auto folded = compile(
      R"(at(4 * (1 - sign(mode)), "8"), at(sign(mode), mode), at(marker, "E"))", true);
  require(selected(folded), "deferred allocation should rank both computed planes");
  screen_at(folded, 0, 3, "-,-Е8---- 20");
  screen_at(folded, 4, 10, "4,------- 20");

  const auto independent = compile("at(marker, mode)");
  require(!selected(independent) && !stack_frame(independent),
          "independent numeric glyph and position are both live");
  screen_at(independent, 4, 5, "-,---4--- 20");
  const auto effect = compile(R"(at(3 + 2 * sign(random()), "8"))");
  require(!selected(effect) && std::any_of(effect.steps.begin(), effect.steps.end(),
                                          [](const auto& step) { return step.opcode == 0x3b; }),
          "finite sign range must not eliminate a random sample");
}

} // namespace

void emulator_display_formats() {
  check_stack_frames();
  check_frame_planes();
  for (const auto& [fields, expected] :
       std::map<std::string, std::string>{{"a,b", "120,"},
                                          {"a,(b)", "120,"},
                                          {"a,b+0", "120,"},
                                          {"a,b+0:02", "120,"},
                                          {"a,\"-\",b+0:02", "1-20,"},
                                          {"\"L\",a:02,\"-\",b:02", "L01-20,"},
                                          {"\"L\",a:02,\".\",b:02", "L01,20"},
                                          {"a,\".\",b+0:02", "1,20"},
                                          {"\"002\"", "002,"},
                                          {"\"020\"", "020,"},
                                          {"\"0\",b:02", "020,"},
                                          {"a,b:3", "1 20,"},
                                          {"a,b:03", "1020,"}}) {
    check_screen("halt(" + fields + ")", expected);
    check_screen("pause(" + fields + ")\nhalt(7)", expected, 20, true);
  }
  for (const std::string field : {"b/1", "abs(b)", "int(b)", "min(b,99)", "b%1000", "b%1000:02",
                                  "100/5", "-(-b)", "b^1", "(b>0)*20", "sum(b,0)", "b/2*2",
                                  "2*(b/2)", "int(b+0.5)", "int(0.5+b)", "int(random(20,21))"}) {
    check_screen("halt(a," + field + ")", "120,");
  }
  for (const std::string field : {"b+b", "sum(b,b)", "sum(b,b,0)", "sum(b,b):03", "b/0.5"}) {
    check_screen("pause(a," + field + ")\nhalt(7)", "1040,", 20, true);
    check_screen("halt(a," + field + ")", "1198,", 99);
  }
  check_screen("preview(a,sum(b,b))\npause()\nhalt(7)", "1004,", 2, true);
  check_screen("halt(a,b/2*2)", "199,", 99);
  check_screen("halt(a,int(b+0.5))", "199,", 99);
  check_screen("halt(sqrt(0.25))", "5,       -01");
  check_screen("pause(a,b/1)\nhalt(7)", "102,", 2, true);
  check_screen("preview(a,abs(b))\npause()\nhalt(7)", "120,", 20, true);
  check_screen("halt(a,b-b+3:01)", "13,");
  for (const std::string field : {"b^2", "b*b", "pow(b,2)", "sqr(b)"})
    check_screen("halt(a," + field + ")", "10400,");
  for (const std::string field :
       {"b*2/2", "(b+b)/2", "b*10/10", "min0(b,99)", "max0(10,b)", "sign(b)*20", "random(20..20)"})
    check_screen("pause(a," + field + ")\nhalt(7)", "120,", 20, true);
  for (const std::string field : {"int(b/2)", "int(b*0.5)", "int(0.5*b)"})
    check_screen("halt(a," + field + ")", "110,");
  check_screen("preview(a,sqr(b))\npause()\nhalt(7)", "10004,", 2, true);
  check_screen("halt(a,sqr(b))", "19801,", 99);
  check_screen("halt(a,int(b*0.5))", "149,", 99);
  check_screen("halt(a,max0(b,10))", "100,", 0);
  check_screen("halt(a,min0(b,0))", "10,", 99);
  check_screen("halt(-1)", "-1,");
  check_screen("halt(2.5)", "2,5");
  check_screen("halt(a,b:3)", "1  2,", 2);
  check_screen("halt(a,b:3)", "1  0,", 0);
  check_screen("halt(a,\"-\",b:3)", "1-  2,", 2);
  check_screen("halt(a,\".\",b:02)", "1,00", 0);
  check_screen("halt(\"L\",a:02,\"-\",b:03)", "L01-002,", 2);
  check_screen("halt(a : 02, b:03)", "01002,", 2);
  check_screen("pause(a,b:3)\nhalt(7)", "2,", 2, true, 0);
  check_screen("pause(a,\".\",b:02)\nhalt(7)", "0,02", 2, true, 0);
  check_screen("pause(a,\".\",b:02)\nhalt(7)", "0,", 0, true, 0);
  check_screen("halt(a,b:2)", "120,", 20);
  check_screen("halt(a,b+0:3)", "1  2,", 2);
  check_screen("halt(2:03)", "002,");
  check_screen("pause(\"BEEr \", b:2)\nhalt(7)", "8,ЕЕГ  2", 2, true);
  check_screen("halt(\"8E \", b:2)", "8,Е  2", 2);
  check_screen("halt(b:3,\"-\",a)", "20-1,");
  check_screen("halt(a,b:2,a:2)", "1 2 1,", 2);
  check_screen("pause(a,b:2,b:2)\nhalt(7)", "2 2,", 2, true, 0);
  check_screen("pause(a,\" \",b,\" \",b)\nhalt(7)", "2 02,", 2, true, 0);
  check_screen("pause(a,b:3)\nhalt(7)", "0,", 0, true, 0);
  check_screen("halt(\"012\")", "012,");
  check_screen("pause(\"1.20\")\nhalt(7)", "1,20", 20, true);
  check_screen("halt(a,\".\",\"20\")", "1,20");
  check_screen("halt(a,\".\",b)", "1,2");
  check_screen("halt(a,\".\",(b))", "1,2");
  check_screen("halt(a,\".\",b+0)", "1,2");
  check_screen("pause(b,\".\",a:02)\nhalt(7)", "12,03", 12, true, 3);
  check_screen("halt(\"L\", b + 0:03)", "L020,");
  check_screen("halt(\"0.02\")", "0,02");
  check_screen("pause(a,b:7)\nhalt(7)", "1     20,", 20, true);
  check_screen("preview(a,b:3)\npause()\nhalt(7)", "1 20,", 20, true);
  check_screen("preview(a,\"-\",b+0:02)\npause()\nhalt(7)", "1-20,", 20, true);
  check_screen("preview(\"002\")\npause()\nhalt(7)", "002,", 20, true);
}

void compiler_display_contract() {
  const auto full_width = [](const std::string& spec) {
    return control_flow::compile_probe("program Full {\nstate {\na: counter 1..9 = 1\n"
                                       "b: counter 10..99 = 20\n}\npause(a,b" + spec +
                                       ")\nhalt(7)\n}");
  };
  const auto compact = full_width("");
  for (const auto& pad : {":2", ":02"}) {
    const auto padded = full_width(pad);
    require(padded.registers == compact.registers && compact.steps.size() <= 8 &&
                std::equal(compact.steps.begin(), compact.steps.end(), padded.steps.begin(),
                           padded.steps.end(),
                           [](const auto& a, const auto& b) { return a.opcode == b.opcode; }),
            "a full-width counter needs no space masks or scratch registers");
    control_flow::check_display(padded, {{"b", 10}}, 110, pad);
    control_flow::check_display(padded, {{"b", 99}}, 199, pad);
  }
  const auto compile = [](const std::string& body) {
    return compile_source(screen(body), CompileOptions{.strict = true});
  };
  for (const auto& preview : {"preview(a:03)", "preview(a,b)", "preview(a,\"-\",b:02)",
                              "preview(\"002\")", "preview(frame(\"--------\",0,at(1,\"8\")))"}) {
    const auto test = compile(std::string(preview) + "\nhalt(7)");
    require(test.implemented && test.diagnostics.empty(), std::string(preview) + " must compile");
    emulator::MK61 calc;
    initialize(calc, test, preview);
    control_flow::run_listing(calc, test.steps, preview);
    require(calc.display_text() == "7,", std::string(preview) +
                                             " must allow the next digit to be entered, got " +
                                             calc.display_text());
    require(std::count_if(test.steps.begin(), test.steps.end(),
                          [](const auto& step) { return step.opcode == 0x50; }) == 1,
            std::string(preview) + " must not stop");
  }
  for (const auto& body : {"halt(a,b:01)",
                           "pause(a:04,b:05)",
                           "pause(b:003)",
                           "halt(a:0)",
                           "halt(b:)",
                           "pause(a:02,\"-\",b:02)",
                           "halt(a:02,\".\",b:02)",
                           "preview(\"ЕГГОГ\")",
                           "halt(a,b:09)",
                           "pause(a,-1)",
                           "halt(a,2.5)",
                           "halt(a,1/3)",
                           "pause(a,1/3:02)",
                           "preview(a,sqrt(0.25))",
                           "halt(a,sum(b,b):02)",
                           "halt(a,b/2*2:01)",
                           "pause(a,b/0.5:02)",
                           "halt(a,int(b+0.5):01)",
                           "preview(a,int(random(20,21)):01)",
                           "preview(a,-b)",
                           "pause(a,random(20..20):01)",
                           "pause(a,random(10..99):01)",
                           "pause(a,sqr(b):02)",
                           "halt(a,b^2:02)",
                           "preview(a,b*b:02)",
                           "pause(\"01-02\")",
                           "preview(123:02)",
                           "halt(at(1,2))",
                           "preview(frame(\"--------\",0,at(1)))"}) {
    const auto test = compile(body);
    require(!test.implemented && !test.diagnostics.empty(),
            std::string(body) + " must be rejected");
  }
}

} // namespace mkpro::tests
