#include "mkpro/core/parser.hpp"

#include "control_flow_test_support.hpp"

#include <algorithm>
#include <set>

namespace mkpro::tests {
using control_flow::check_display;
using control_flow::compile_probe;

namespace {

std::vector<int> opcodes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> result;
  for (const auto& step : steps)
    result.push_back(step.opcode);
  return result;
}

void check_draw_effect(const std::vector<int>& codes) {
  require(std::count(codes.begin(), codes.end(), 0x3b) == 1, "one К СЧ per integer draw");
  require(std::count(codes.begin(), codes.end(), 0x34) == 0,
          "К [x] can trap the MK-61 generator in a short cycle");
}

void check_single_draw(const std::vector<int>& codes) {
  check_draw_effect(codes);
  const std::vector<int> workaround{0x0e, 0x35, 0x11};
  require(std::search(codes.begin(), codes.end(), workaround.begin(), workaround.end()) !=
              codes.end(),
          "integer draws must truncate with x - frac(x)");
}

// After a pause the same X, Y, Z, T and draw count can still conceal
// different generator states. On a private copy, keep the loop's return
// edge and stop immediately after the next К СЧ, before scaling the draw.
std::vector<std::string> next_random_samples(const CompileResult& result) {
  emulator::MK61 calc;
  auto codes = opcodes(result.steps);
  check_draw_effect(codes);
  require(!result.setup_program && calc.load_program(codes).diagnostics.empty(),
          "load a single-draw loop");
  for (const auto& preload : result.preloads)
    calc.set_register(preload.register_name, preload.value);
  const auto draw = std::find(codes.begin(), codes.end(), 0x3b);
  require(draw != codes.end() && draw + 1 != codes.end(), "draw has a successor");
  *(draw + 1) = 0x50;
  calc.press("В/О");
  std::vector<std::string> samples;
  for (int i = 1; i <= 4; ++i) {
    calc.press("С/П");
    require(calc.run_until_stable(2000, 6).stopped && calc.random_draws() == i,
            "original must advance by one draw");
    auto probe = calc.fork();
    require(probe.load_program(codes, false).diagnostics.empty(), "install sample stop");
    probe.press("С/П");
    require(probe.run_until_stable(2000, 6).stopped && probe.random_draws() == i + 1,
            "observe one more draw without changing the original");
    samples.push_back(probe.display_text());
  }
  return samples;
}

CompileResult formula(const std::string& expr) {
  return compile_probe("program Roll { halt(" + expr + ") }");
}

} // namespace

void parser_random_ranges() {
  const auto shifted = parse_expression("random( -2 .. 3 ) * 7");
  require(shifted.op == "*" && shifted.left->op == "-" && shifted.left->right->raw == "2" &&
              shifted.left->left->callee == "int" &&
              shifted.left->left->args.at(0).args.at(0).raw == "6",
          "integer range width includes the upper endpoint and the offset binds to the draw");
  const auto fractional = parse_expression("random(0.5, 2.5)");
  require(fractional.callee == "random" && fractional.args.size() == 2 &&
              fractional.args[0].raw == "0.5" && fractional.args[1].raw == "2.5",
          "commas and decimal points retain the fractional form");
  const auto loop =
      parse_program("program Test { for i in random(2..4)..random(0..1) step -1 { pause(i) } }");
  require(loop.v2->body.at(0).expr == "random(2..4)" &&
              loop.v2->body.at(1).body.at(0).predicate->right == "random(0..1)",
          "for must split only the outer range");
  for (const std::string bad : {"1.5", "100000000", "unknown"}) {
    try {
      (void)parse_program("program Test {\nconst HI = " + bad + "\nhalt(random(0..HI))\n}");
      throw std::runtime_error("invalid random bound accepted: " + bad);
    } catch (const ParseError& e) {
      require(e.line() == 3, "invalid named range bound must identify the draw");
    }
  }
  for (const std::string bad :
       {"random(2..1)", "random(0.5..2)", "random(0..2.5)", "random(0..n)", "random(random()..9)",
        "random(1..2, 3)", "random(1, 2..3)", "random(1..)", "random(..3)", "random(1...3)",
        "random(1..2..3)", "abs(1..2)", "random(0..9A)", "random(0..100000000)",
        "random(-90000000..90000000)"}) {
    try {
      (void)parse_expression(bad, 17);
    } catch (const ParseError& e) {
      require(e.line() == 17, "bad random range must report its source line");
      continue;
    }
    throw std::runtime_error("invalid range accepted: " + bad);
  }
}

void emulator_random_origins() {
  const auto compile = [](const std::string& body) {
    return compile_probe("program Rolls {\nstate {\nx: packed\ny: packed\n}\n" + body + "\n}");
  };
  const auto sequence = [](const CompileResult& result) {
    emulator::MK61 calc;
    require(calc.load_program(opcodes(result.steps)).diagnostics.empty(), "load roll loop");
    for (const auto& preload : result.preloads)
      calc.set_register(preload.register_name, preload.value);
    calc.press("В/О");
    std::vector<std::string> draws;
    for (int i = 0; i < 10; ++i) {
      calc.press("С/П");
      require(calc.run_until_stable(300, 6).stopped, "each roll must pause");
      draws.push_back(calc.display_text());
    }
    return draws;
  };
  const auto direct = compile("loop { pause(random(1..9)) }");
  const auto expected = sequence(direct);
  const auto samples = next_random_samples(direct);
  for (const std::string expr : {"sign(x - 4)", "min(x + 1, 5)", "int((x + 1) / 2)"}) {
    const auto transformed = compile("loop {\nx = random(1..9)\npause(" + expr + ")\n}");
    require(next_random_samples(transformed) == samples, "preserve raw draws after " + expr);
  }
  require(expected ==
              std::vector<std::string>{"4,", "6,", "9,", "1,", "8,", "9,", "4,", "6,", "4,", "1,"},
          "the sequence should advance from a cold start");
  for (const std::string body :
       {"loop {\nx=random(9)\npause(int(x)+1)\n}", "loop {\nx=random()\ny=x*9\npause(int(y)+1)\n}",
        "fn draw() { return random(9) }\nloop { pause(int(draw())+1) }",
        "fn roll(v) { return int(v)+1 }\nloop { pause(roll(random(9))) }",
        "fn draw() { x=random(9) }\nloop {\ndraw()\npause(int(x)+1)\n}"}) {
    const auto test = compile(body);
    check_single_draw(opcodes(test.steps));
    require(sequence(test) == expected, "preserve all ten rolls through " + body);
  }
  check_single_draw(opcodes(compile("loop {\nx=random(9)\npause(x % 3)\n}").steps));
  const auto overwritten = opcodes(compile("x=random()\npause(x)\nx=read()\nhalt(int(x))").steps);
  require(overwritten == std::vector<int>{0x3b, 0x50, 0x34, 0x50},
          "an unconditional read replaces the draw and saves two cells");
  const auto assigned = opcodes(compile("x=random()\npause(x)\nx=y+1\nhalt(int(x))").steps);
  require(std::count(assigned.begin(), assigned.end(), 0x34) == 1,
          "an independent assignment also replaces the draw");
  check_single_draw(opcodes(compile("x=random()\nif y { x=read() }\nhalt(int(x))").steps));
  check_single_draw(opcodes(compile("x=random()\ny=x\nx=read()\nhalt(int(y))").steps));
  check_single_draw(opcodes(compile("x=read()\nx=random()\nhalt(int(x))").steps));
  const auto independent = opcodes(compile("x=random(9)\nhalt(x + int(y))").steps);
  require(std::count(independent.begin(), independent.end(), 0x34) == 1,
          "ordinary int must stay one cell in a program with random draws");
  const std::string bank = "state {\na: packed[1..3]\ni: packed = 1\n}\n";
  check_single_draw(opcodes(compile(bank + "a[1]=random(9)\nhalt(int(a[i]))").steps));
  check_single_draw(opcodes(compile(bank + "a[i]=random(9)\nhalt(int(a[1]))").steps));
  const auto separate = opcodes(compile(bank + "a[1]=random(9)\nhalt(int(a[2]))").steps);
  require(std::count(separate.begin(), separate.end(), 0x34) == 1,
          "static indices in different slots do not alias");
  const auto setup = compile_probe("program Setup {\nstate {\nx: packed = random(9)\n"
                                   "y: packed = int(x)+1\n}\nhalt(y)\n}");
  require(setup.setup_program.has_value(), "stored draw in setup");
  check_single_draw(opcodes(setup.setup_program->steps));
  const auto feedback = compile_probe("program Feedback {\nstate { x: packed = 0.5 }\n"
                                      "loop {\nx=random(0,1,x)\npause(int(x*9)+1)\n}\n}");
  const auto rolls = sequence(feedback);
  require(std::set<std::string>(rolls.begin(), rolls.end()).size() >= 4,
          "feeding the previous fraction back through Y must keep the generator moving");
  const auto compact = opcodes(feedback.steps);
  require(std::count(compact.begin(), compact.end(), 0x34) == 1,
          "uninterrupted feedback needs only one cell to truncate the draw");
  const auto mixed = opcodes(compile("x=random(0,1,x)\ny=random(9)\nhalt(int(x*9))").steps);
  require(std::count(mixed.begin(), mixed.end(), 0x3b) == 2 &&
              std::count(mixed.begin(), mixed.end(), 0x34) == 0,
          "an unseeded draw breaks feedback");
  check_single_draw(opcodes(compile("x=random(0,1,x)\ny=x\nx=1\nhalt(int(y*9))").steps));
  check_single_draw(opcodes(compile("loop {\nx=random(0,9,1)\npause(int(x)+1)\n}").steps));
}

void emulator_random_ranges() {
  const auto compare = [](const std::string& range, const std::string& expanded) {
    const auto codes = opcodes(formula(range).steps);
    check_single_draw(codes);
    require(codes == opcodes(formula(expanded).steps), range + " must keep the compact listing");
  };
  compare("random(0..9)", "int(random(0, 10))");
  compare("random(1..6)", "int(random(6)) + 1");
  compare("random(-5..-1)", "int(random(5)) - 5");
  for (const std::string expr : {"random(4..4)", "int(random()) + 4"})
    require(opcodes(formula(expr).steps) == std::vector<int>{0x3b, 4, 0x50},
            "a known result still advances the generator exactly once");
  for (const std::string expr :
       {"a,random(20..20)", "a,int(random(20,21))", "min(random(20..20),0)", "random(20..20) == 20",
        "random(20..20) % 1", "random(20..20) && 0"}) {
    const auto test =
        compile_probe("program Draw {\nstate { a: counter 1..9 = 1 }\nhalt(" + expr + ")\n}");
    check_draw_effect(opcodes(test.steps));
  }
  const auto named = compile_probe("program Named {\nconst LO = 2\nconst HI = LO + 1\n"
                                   "halt(random(-LO..HI))\n}");
  check_single_draw(opcodes(named.steps));
  require(opcodes(named.steps) == opcodes(formula("random(-2..3)").steps),
          "named bounds must not cost any steps");
  const auto shadow = compile_probe(R"mkpro(
program Shadow {
  fn int(x) { return 12 }
  fn random() { return 7 }
  halt(random(3..3) + int(4) + random())
}
)mkpro");
  check_draw_effect(opcodes(shadow.steps));
  check_display(shadow, {}, 22, "range draws bypass user functions but explicit calls use them");
  check_display(formula("10 - random(4..4)"), {}, 6, "preserve X before the right draw");
  check_display(formula("random(2..2) * random(3..3)"), {}, 6, "two successive draws");
  check_display(formula("10 - (20 - (30 - random(3..3)))"), {}, 17,
                "a draw must not push the outer operand off the four-level stack");
  check_display(compile_probe(R"mkpro(
program Count {
  state { total: packed = 0 }
  for i in random(4..4)..random(1..1) step -1 { total += i }
  if total == random(10..10) { halt(42) }
  halt(0)
}
)mkpro"),
                {}, 42, "random bounds in descending loops and comparisons");
  check_display(compile_probe(R"mkpro(
program Bank {
  state { slots: packed[1..2] = 0 }
  slots[1] = 10
  slots[1] += random(3..3)
  halt(slots[1])
}
)mkpro"),
                {}, 13, "an indexed update must keep the original value");
  check_display(compile_probe(R"mkpro(
program Set {
  board field(1..7, 1..1)
  state { marks: cells(field) = 0 }
  marks += 1
  marks += random(2..2)
  if 1 in marks && 2 in marks { halt(1) }
  halt(0)
}
)mkpro"),
                {}, 1, "a random cell update retains previously marked cells");

  const auto rolling = compile_probe("program Roll { loop { pause(random(-2..2)) } }");
  const auto codes = opcodes(rolling.steps);
  check_single_draw(codes);
  emulator::MK61 calc;
  require(calc.load_program(codes).diagnostics.empty(), "roll loop must fit");
  for (const auto& preload : rolling.preloads)
    calc.set_register(preload.register_name, preload.value);
  calc.press_sequence({"В/О"});
  std::set<std::string> seen;
  for (int i = 0; i < 32; ++i) {
    calc.press_sequence({"С/П"});
    require(calc.run_until_stable(300, 6).stopped, "each roll must stop for display");
    seen.insert(calc.display_text());
  }
  require(seen == std::set<std::string>{"-2,", "-1,", "0,", "1,", "2,"},
          "the ROM sequence must advance and cover both ends of the signed range");

  const auto setup = compile_probe(R"mkpro(
program Draw {
  const LIMIT = 3
  state { value: packed = 10 + random(-LIMIT..-LIMIT) }
  halt(value)
}
)mkpro");
  require(setup.setup_program.has_value(), "random initializers must run in setup");
  const auto installer = opcodes(setup.setup_program->steps);
  check_draw_effect(installer);
  require(std::find(installer.begin(), installer.end(), 0x35) == installer.end(),
          "singleton setup needs no fractional-part extraction");
  emulator::MK61 init;
  require(init.load_program(installer).diagnostics.empty(), "installer must fit");
  init.press_sequence({"В/О", "С/П"});
  require(init.run_until_stable(300, 6).stopped &&
              init.read_register(setup.registers.at("value")) == "7,",
          "the setup draw must preserve its left operand and apply the signed offset");
}

} // namespace mkpro::tests
