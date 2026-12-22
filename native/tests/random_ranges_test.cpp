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

void check_single_draw(const std::vector<int>& codes) {
  require(std::count(codes.begin(), codes.end(), 0x3b) == 1, "one К СЧ per integer draw");
  require(std::count(codes.begin(), codes.end(), 0x34) == 0,
          "К [x] can trap the MK-61 generator in a short cycle");
  const std::vector<int> workaround{0x0e, 0x35, 0x11};
  require(std::search(codes.begin(), codes.end(), workaround.begin(), workaround.end()) !=
              codes.end(),
          "integer draws must truncate with x - frac(x)");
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

void emulator_random_ranges() {
  const auto compare = [](const std::string& range, const std::string& expanded) {
    const auto codes = opcodes(formula(range).steps);
    check_single_draw(codes);
    require(codes == opcodes(formula(expanded).steps), range + " must keep the compact listing");
  };
  compare("random(0..9)", "int(random(0, 10))");
  compare("random(1..6)", "int(random(6)) + 1");
  compare("random(-5..-1)", "int(random(5)) - 5");
  compare("random(4..4)", "int(random()) + 4");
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
  check_single_draw(opcodes(shadow.steps));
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
  check_single_draw(installer);
  emulator::MK61 init;
  require(init.load_program(installer).diagnostics.empty(), "installer must fit");
  init.press_sequence({"В/О", "С/П"});
  require(init.run_until_stable(300, 6).stopped &&
              init.read_register(setup.registers.at("value")) == "7,",
          "the setup draw must preserve its left operand and apply the signed offset");
}

} // namespace mkpro::tests
