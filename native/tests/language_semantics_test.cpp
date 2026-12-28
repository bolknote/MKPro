#include "mkpro/core/parser.hpp"

#include "control_flow_test_support.hpp"

#include <algorithm>
#include <initializer_list>

namespace mkpro::tests {
using control_flow::check_display;
using control_flow::check_display_text;
using control_flow::compile_probe;
using control_flow::run_listing;

void emulator_indexed_operand_order() {
  for (const std::string initial : {"0", "[0, 0, 0]", "[-4, 8, 1]"}) {
    const auto test =
        compile_probe("program Init {\nstate {\ni: packed\nslots: packed[1..3] = " + initial +
                      "\n}\nslots[2] = 7\nslots[3] = 3\nhalt(slots[i])\n}");
    require(test.steps.size() == 2, "literal stores belong in the bank preload for " + initial);
    check_display(test, {{"i", 1}}, initial.starts_with("[-") ? -4 : 0, "untouched slot");
    check_display(test, {{"i", 2}}, 7, "first literal store");
    check_display(test, {{"i", 3}}, 3, "second literal store");
  }
  for (const bool group : {false, true}) {
    const std::string declaration = group ? "slots: group(1..3) {\nvalue: packed = -4\n}"
                                          : "slots: packed[1..3] = -4";
    const std::string suffix = group ? ".value" : "";
    const auto test = compile_probe("program Init {\nstate {\ni: packed\n" + declaration +
                                    "\n}\nslots[2]" + suffix + " = 7\nhalt(slots[i]" + suffix + ")\n}");
    for (int i : {1, 2, 3})
      check_display(test, {{"i", i}}, i == 2 ? 7 : -4, "uniform bank initializer");
    require(std::ranges::any_of(test.optimizations, [](const auto& item) {
              return item.name == "bank-entry-preloads";
            }), "literal bank assignments at entry should reuse the preload");
    const auto alias = compile_probe("program Alias {\nstate {\ni: packed\nsaved: packed\n" +
                                     declaration + "\n}\nsaved = slots[2]" + suffix +
                                     "\nslots[2]" + suffix + " = -1\nslots[3]" + suffix +
                                     " = -1\nhalt(slots[i]" + suffix + " - saved)\n}");
    for (int i : {1, 2, 3})
      check_display(alias, {{"i", i}}, i == 1 ? 0 : 3, "indexed read after equal stores");
  }
  const auto bank = [](const std::string& expression) {
    return compile_probe("program Bank {\nstate {\nslots: packed[0..1] = [3,4]\n"
                         "i: packed\nx: packed\n}\nhalt(" +
                         expression + ")\n}");
  };
  const auto check = [&](const std::string& expr, int first, int second) {
    const auto test = bank(expr);
    check_display(test, {{"i", 0}, {"x", 12}}, first, expr + " with index zero");
    check_display(test, {{"i", 1}, {"x", 12}}, second, expr + " with index one");
  };
  check("x + slots[i]", 15, 16);
  check("slots[i] + x", 15, 16);
  check("x - slots[i]", 9, 8);
  check("x * slots[i]", 36, 48);
  check("x / slots[i]", 4, 3);
  check("x + (slots[i] * 2)", 18, 20);
  check("x + slots[1 - i]", 16, 15);
  check("x + slots[i] + slots[1 - i]", 19, 19);
  check_display(bank("10 + slots[i]"), {{"i", 1}}, 14, "a selector must not replace 10");
  check_display(bank("slots[i] - slots[1 - i]"), {{"i", 0}}, -1, "two different selectors");
  check_display(bank("i + slots[i]"), {{"i", 1}}, 5, "index is also a value");
}

void emulator_one_dimensional_cells() {
  for (const bool vertical : {false, true}) {
    const auto test = compile_probe(
        std::string("program Positions {\nboard field(") +
        (vertical ? "0..0, 1..7" : "0..6, 0..0") +
        ")\nstate {\nmarks: cells(field) = 0\nmark: coord(field)\nprobe: coord(field)\n}\n"
        "marks += mark\nhalt(probe in marks)\n}");
    const int first = vertical ? 1 : 0;
    for (int mark = first; mark < first + 7; ++mark)
      for (int probe = first; probe < first + 7; ++probe)
        check_display(test, {{"mark", mark}, {"probe", probe}}, mark == probe,
                      "each position must have a distinct bit in the mantissa");
  }
  const auto clear = compile_probe(R"mkpro(
program Clear {
  board field(0..6, 0..0)
  state { marks: cells(field) = 0 }
  marks += 0
  marks += 6
  marks += 6
  marks -= 0
  if 0 in marks { halt(2) }
  if 6 in marks { marks -= 6 }
  else { halt(3) }
  halt(6 in marks)
}
)mkpro");
  check_display(clear, {}, 0,
                "clearing one cell preserves the other and a second insert is harmless");
  const auto reused = compile_probe(R"mkpro(
program Reuse {
  board field(1..7, 0..0)
  state {
    a: cells(field) = 0
    b: cells(field) = 0
    pos: coord(field)
  }
  a += pos
  b += pos
  unless 1 in a { b += 1 }
  if pos in a && pos in b && 1 in b { halt(1) }
  halt(0)
}
)mkpro");
  for (int cell = 1; cell <= 7; ++cell)
    check_display(reused, {{"pos", cell}}, 1, "shared masks for adjacent inserts and membership");

  const auto shifted = compile_probe(R"mkpro(
program Shifted {
  board left(0..6, 0..0)
  board right(1..7, 0..0)
  state {
    a: cells(left) = 0
    b: cells(right) = 0
    pos: packed
  }
  a += pos
  b += pos
  match 1 {
    pos in b => halt(pos in a)
    otherwise => halt(0)
  }
}
)mkpro");
  for (int cell = 1; cell <= 6; ++cell)
    check_display(shifted, {{"pos", cell}}, 1, "different origins require different masks");

  const auto longer = compile_probe(R"mkpro(
program LongLine {
  board field(2..9, 0..0)
  state {
    marks: cells(field) = 0
    pos: coord(field)
  }
  marks += pos
  halt(9 in marks)
}
)mkpro");
  for (int cell = 2; cell <= 9; ++cell)
    check_display(longer, {{"pos", cell}}, cell == 9, "a longer line uses a relative bit index");
}

void emulator_expression_effects() {
  for (const bool search : {true, false}) {
    const auto compile = [search](const std::string& body) {
      CompileOptions options;
      options.strict = true;
      options.disable_candidate_search = !search;
      const auto result = compile_source("program Call {\n" + body + "\n}", options);
      require(result.implemented && result.diagnostics.empty(), "compile " + body);
      return result;
    };
    for (const auto& [expr, expected] : std::map<std::string, int>{
             {"get() == 1", 1}, {"get() == 3", 0}, {"1 == get()", 1}, {"get() != 1", 0}}) {
      const std::string fn = "fn get() { return 1 }\n";
      const auto constant = compile(fn + "halt(" + expr + ")");
      require(constant.steps.size() == 2, "fold a call returning a literal in " + expr);
      check_display(constant, {}, expected, expr);
      for (const std::string type : {"packed", "flag"})
        check_display(compile("state { ok: " + type + " }\n" + fn + "ok = " + expr + "\nhalt(ok)"),
                      {}, expected, type + " assignment of " + expr);
      const std::string dynamic = "state {\nn: packed = 1\nok: flag\n}\nfn get() { return n }\n";
      check_display(compile(dynamic + "halt(" + expr + ")"), {}, expected, "live " + expr);
      check_display(compile(dynamic + "ok = " + expr + "\nhalt(ok)"), {}, expected,
                    "assign a live comparison " + expr);
    }
    const std::string prefix = "state { n: packed = 2 }\nfn tick() {\nn++\nreturn n\n}\n"
                               "fn first(a,b) { return a }\n";
    const auto first = compile(prefix + "halt(first(n + 1, tick()))");
    check_display(compile(prefix + "halt(3 - -(tick() - tick()))"), {}, 2,
                  "absorbing a sign must not reverse the calls");
    const auto sum = compile(prefix + "halt(first(n + 1, tick()) + n)");
    check_display(first, {}, 3, "return first argument");
    check_display(sum, {}, 6, "use updated n");
    check_display(compile(prefix + "halt(first(tick(), tick()) * 10 + n)"), {}, 34,
                  "keep both argument calls even after forwarding the first");
    check_display(compile(prefix + "halt(first(n * 2, tick()) + n)"), {}, 7,
                  "the saved first argument can differ from the second");
    const auto program = compile(prefix + "pause(first(n + 1, tick()))\nhalt(n)");
    if (search)
      require(first.steps.size() <= 6 && sum.steps.size() <= 9 && program.steps.size() <= 9,
              "argument preservation must fit the original listings");
    emulator::MK61 calc;
    for (const auto& preload : program.preloads)
      calc.set_register(preload.register_name, preload.value);
    run_listing(calc, program.steps, "preserve a computed first argument across a call");
    require(calc.display_text() == "3,", "restoring the first argument must not use stale X2");
    calc.press("С/П");
    require(calc.run_until_stable(1000, 6).stopped && calc.display_text() == "3,",
            "the unused second argument must still run once");
  }
  const auto calls = [](const std::string& action) {
    return compile_probe("program Calls {\nstate { n: packed = 0 }\n"
                         "fn tick() {\nn++\nreturn n\n}\n" +
                         action + "\n}");
  };
  check_display(calls("halt(tick() + tick())"), {}, 3, "add two successive results");
  check_display(calls("halt(10 * tick() + tick())"), {}, 12, "evaluate calls left to right");
  check_display(calls("halt(tick() - tick())"), {}, -1, "subtraction cannot cancel two calls");
  check_display(calls("halt(tick() == tick())"), {}, 0, "compare two successive results");
  check_display(calls("ok = tick() == tick()\nhalt(n*10 + ok)"), {}, 20,
                "comparison assignment must consume both call results");
  for (const auto& [expr, count] : std::map<std::string, int>{{"tick() && 0", 1},
                                                              {"tick() || 1", 1},
                                                              {"tick() == 0 || tick() == 0", 2},
                                                              {"tick() == 1 || tick() == 1", 1},
                                                              {"max(tick(),tick())", 2},
                                                              {"min(tick(),tick())", 2}})
    check_display(calls("ok = " + expr + "\nhalt(n)"), {}, count, expr);
  check_display(calls("a = tick()\nb = tick()\nhalt(a == b)"), {}, 0,
                "repeated assignments must call the function twice");
  check_display(calls("halt(10 * n + tick())"), {}, 1, "read state before a call changes it");
  check_display(calls("halt(10 * n + (tick() != 0))"), {}, 1, "read before comparison");
  {
    const auto input = compile_probe("program Input {\nstate { a: packed }\n"
                                     "a = read()\nhalt(max(a, a - 1))\n}");
    emulator::MK61 calc;
    for (const auto& preload : input.preloads)
      calc.set_register(preload.register_name, preload.value);
    run_listing(calc, input.steps, "read a shared operand");
    calc.press("6");
    calc.press("С/П");
    require(calc.run_until_stable(1000, 6).stopped && calc.display_text() == "6,",
            "max must preserve a shared operand after read()");
  }
  // The left operand is the same value that tick() is about to store.
  // Sharing the arithmetic may not discard either the value or the store.
  for (const auto& [op, result] :
       std::map<std::string, int>{{"+", 6}, {"-", 0}, {"*", 9}, {"/", 1}, {"%", 0}, {"==", 1}}) {
    const auto source = "program Effect {\nstate { n: packed = 2 }\n"
                        "fn tick() {\nn++\nreturn n\n}\npause((n + 1) " +
                        op + " tick())\nhalt(n)\n}";
    for (const bool search : {true, false}) {
      CompileOptions options;
      options.strict = true;
      options.disable_candidate_search = !search;
      options.stack_resident_temps = !search;
      const auto program = compile_source(source, options);
      require(program.implemented && program.diagnostics.empty(), "compile tick with " + op);
      emulator::MK61 calc;
      for (const auto& preload : program.preloads)
        calc.set_register(preload.register_name, preload.value);
      run_listing(calc, program.steps, "effectful operand " + op);
      require(calc.display_text() == std::to_string(result) + ",",
              "left operand and return value must both survive " + op);
      calc.press("С/П");
      require(calc.run_until_stable(1000, 6).stopped && calc.display_text() == "3,",
              "the caller must see the increment after " + op);
    }
  }
  for (const auto& [action, expected] : std::map<std::string, int>{
           {"= 5", 5}, {"= 1 < 2", 1}, {"++", 5}, {"+= 1", 5}, {"%= 3", 1}}) {
    const auto write = compile_probe("program Write {\nstate {\nslots: packed[0..1] = [3,4]\n"
                                     "calls: packed = 0\n}\nfn index() {\ncalls++\nreturn 1\n}\n"
                                     "slots[index()] " +
                                     action + "\nhalt(10 * slots[1] + calls)\n}");
    check_display(write, {}, 10 * expected + 1,
                  "write the cell and evaluate the index once for " + action);
  }
  for (const std::string name : {"abs", "sign", "sqr", "pow10", "frac", "int"}) {
    const auto test =
        compile_probe("program Shadow {\nstate { a: packed = -3 }\nfn " + name +
                      "(x) { return 7 }\nhalt(" + name + "(-3) + " + name + "(a))\n}");
    check_display(test, {}, 14, "user definition shadows " + name + " for both argument kinds");
  }
  const auto rounded = [](const std::string& formula) {
    return compile_probe("program Round {\nstate {\na: packed = 1\nb: packed = 1E12\n"
                         "c: packed = 1E12\n}\nhalt(" +
                         formula + ")\n}");
  };
  check_display(rounded("a + (b - c)"), {}, 1, "parentheses protect the subtraction");
  for (const std::string formula : {"a - -(b - c)", "a + -(b - c)"}) {
    const auto test = rounded(formula);
    check_display(test, {}, 1, "a unary minus must preserve grouping in " + formula);
    require(test.steps.size() <= 6, "absorb the minus without flattening " + formula);
  }
  check_display(rounded("a - -(b - c) + 1"), {}, 2, "preserve a nested signed group");
  check_display(rounded("a + (b - c) + 1"), {}, 2, "outer sum must preserve parentheses");
  check_display(rounded("a + b - c"), {}, 0, "left associative rounding");
  check_display(rounded("a + b - b"), {}, 0, "equal registers still round at the addition");
  check_display(rounded("a + 1E12 - 1E12"), {}, 0, "large literals still round at the addition");
  check_display(rounded("(1 + 1E12) - 1E12"), {}, 0, "constant folding respects precision");
  check_display(rounded("a + (b - b)"), {}, 1, "an exact inner difference may cancel");
  check_display(compile_probe("program Precision {\nconst C = 1 + 1E12 - 1E12\nhalt(C)\n}"),
                {}, 0, "an integer-valued const also observes the intermediate precision");
  check_display_text(rounded("1 / 7 * 7"), {}, "9,9999998-01",
                     "a repeating quotient cannot cancel its divisor");
  const auto truncated = rounded("int(5 / 6)");
  check_display(truncated, {}, 0, "a small non-integral quotient truncates safely");
  require(truncated.steps.size() == 2, "truncating 5/6 needs only zero and stop");
  check_display(rounded("int(-8 / 3)"), {}, -2, "truncate signed quotients toward zero");

  const auto opening = compile_probe(R"mkpro(program Opening {
    state {
      y: packed = stack.X in {0, 4}
      bank: packed = 44444.4 + 250 * y
    }
    pause(y)
    halt(bank)
  })mkpro");
  require(opening.setup_program &&
              std::ranges::none_of(opening.setup_program->steps,
                                   [](const auto& step) { return step.opcode == 0x0e; }),
          "commuting the constant and intact product avoids a digit separator in setup");
  for (const int first : {0, 4}) {
    emulator::MK61 calc;
    calc.input_number(std::to_string(first), true);
    run_listing(calc, opening.setup_program->steps, "opening installer");
    run_listing(calc, opening.steps, "opening input");
    require(calc.display_text() == std::to_string(first) + ",", "preserve setup input");
    calc.press("С/П");
    require(calc.run_until_stable(1000, 6).stopped &&
                calc.display_text() == (first == 0 ? "44444,4" : "45444,4"),
            "opening keeps the product intact");
  }

  // No packed-word pattern here. Keep both operands live when entering a
  // literal after В↑ and reuse the saved subtrahend in the second term.
  for (const std::string half : {"int(d / 2)", "int(d * 0.5)"}) {
    // A literal initializer can specialize the entire expression. Keep
    // the fixed case, and leave the register open for the parameter sweep.
    const auto digit_program = [&](const std::string& initial) {
      return compile_probe(
          "program Digit {\nstate {\na: packed" + initial + "\nd: counter 0..7 = 0\n"
          "h: counter 0..3 = 0\nt: counter 0..21 = 0\n}\nd = int(a)\nh = " +
          half + "\nt += d - h - int(h/2)\nhalt(t)\n}");
    };
    check_display(digit_program(" = 7.7"), {}, 3, "fixed digit in " + half);
    const auto bits = digit_program("");
    for (int digit = 0; digit < 8; ++digit)
      check_display(bits, {{"a", digit}}, digit - digit / 2 - digit / 4,
                    "stack-resident shared operand in " + half);
  }

  for (const std::string declaration : {"", "fn sign(x) { return 2 }", "fn frac(x) { return 0 }"}) {
    const std::string source = R"mkpro(program Clamp {
      state {
        index: counter 2..4 = 3
        stride: counter -1..1 = 1
        offset: counter -2..2 = 0
        proposed: counter 0..6 = 0
      }
)mkpro" + declaration + R"mkpro(
      proposed = 1 + index
      if 4 < proposed { proposed = 4 }
      if proposed < 2 { proposed = 2 }
      offset = proposed - index
      halt(proposed * 10 + offset)
    })mkpro";
    for (const bool fixed : {true, false}) {
      auto text = source;
      if (!fixed)
        text.replace(text.find("1 + index"), 1, "stride");
      const auto clamped = compile_probe(text);
      check_display(clamped, {}, 41, "generated sign/frac calls retain builtin meaning");
      require(std::ranges::any_of(clamped.optimizations, [](const auto& opt) {
                return opt.name == "bounded-unit-step";
              }), "an unused declaration should not prevent step folding");
      if (fixed)
        require(clamped.steps.size() <= 12, "one known direction needs only one endpoint");
    }
  }
}

void compiler_compact_conditional_values() {
  const auto program = [](const std::string& body) {
    return compile_probe("program Points {\nstate {\na: packed\nb: packed\nscore: packed\n}\n" +
                         body + "\n}");
  };
  const auto check = [&](const std::string& body, const std::string& reference, bool update,
                         int yes, int no) {
    const auto compiled = program(body);
    const auto other = program(reference);
    require(compiled.steps.size() <= other.steps.size() &&
                compiled.registers.size() <= other.registers.size(),
            "conditional formula must fit the explicit branch: " + body);
    std::map<std::string, int> inputs{{"a", 3}, {"b", 2}};
    if (update)
      inputs.emplace("score", 10);
    check_display(compiled, inputs, yes, body);
    inputs["a"] = 0;
    check_display(compiled, inputs, no, body);
  };
  check("score = score + (a > b) * 8\nhalt(score)", "score += (a > b) * 8\nhalt(score)", true, 18,
        10);
  check("score += (a > b) * -8\nhalt(score)", "score -= (a > b) * 8\nhalt(score)", true, 2, 10);
  check("halt((a > b) * 8)", "if a > b { halt(8) }\nelse { halt(0) }", false, 8, 0);
  check("halt(8 * (a != 0 && a > b))", "if a != 0 && a > b { halt(8) }\nelse { halt(0) }", false, 8,
        0);
}

void emulator_scientific_constants() {
  const std::string cancellation = "program Cancel {\nconst K = 1 + 1E12 - 1E12\n";
  const auto uses = compile_probe(cancellation + R"mkpro(
    state {
      a: packed = 3
      bank: packed[0..1] = [3, 7]
    }
    pause(K)
    pause(bank[K])
    pause(K / a)
    halt(a ^ K)
  })mkpro");
  {
    emulator::MK61 calc;
    for (const auto& preload : uses.preloads)
      calc.set_register(preload.register_name, preload.value);
    run_listing(calc, uses.steps, "rounded constant");
    require(calc.display_text() == "0,", "K rounds to zero before substitution");
    for (const std::string expected : {"3,", "0,", "1,"}) {
      calc.press("С/П");
      require(calc.run_until_stable(1000, 6).stopped && calc.display_text() == expected,
              "index, dividend and exponent must use the same K, expected " + expected);
    }
  }
  check_display(compile_probe(cancellation + "match 1 {\n0..K => halt(7)\n"
                                             "otherwise => halt(3)\n}\n}"),
                {}, 3, "match uses the same rounded bound as halt");
  const auto threshold = [](int score, const std::string& arms) {
    return compile_probe("program Threshold {\nstate { score: counter 0..999 = " +
                         std::to_string(score) + " }\nif score " + arms + "\n}");
  };
  for (const int score : {0, 99, 100, 101, 999}) {
    const auto test = threshold(score, ">= 100 { halt(1) }\nelse { halt(0) }");
    require(test.setup_program && test.steps.size() <= 9, "install the compact threshold selector");
    emulator::MK61 calc;
    run_listing(calc, test.setup_program->steps, "negative-zero installer");
    run_listing(calc, test.steps, "threshold selector");
    require(calc.display_text() == (score >= 100 ? "1," : "0,"), "installed threshold result");
    check_display_text(threshold(score, ">= 100 { halt(0) }\nelse { halt(1E-13) }"), {},
                       score >= 100 ? "0," : "1,       -13", "small branch is distinct from zero");
    check_display_text(threshold(score, "< 100 { halt(1) }\nelse { halt(4E-13) }"), {},
                       score < 100 ? "1," : "4,       -13", "inverted threshold and small offset");
  }
  for (const auto& [expr, expected] :
       std::map<std::string, std::string>{{"1/3", "3,3333333-01"},
                                          {"inv(3)", "3,3333333-01"},
                                          {"1/11", "9,090909 -02"},
                                          {"2/3", "6,6666666-01"},
                                          {"-(1/3)", "-3,3333333-01"}}) {
    for (const auto& body : {"halt(" + expr + ")", "const C = " + expr + "\nhalt(C)"}) {
      const auto test = compile_probe("program Fraction {\n" + body + "\n}");
      check_display_text(test, {}, expected, body);
      const std::size_t limit = expr == "2/3" ? 5 : expr == "1/11" || expr == "-(1/3)" ? 4 : 3;
      require(test.steps.size() <= limit, "evaluate a repeating fraction in calculator precision");
    }
  }
  const std::string third = "program Third {\nstate { a: packed = 1 }\n";
  check_display(compile_probe(third + "halt(a/3 - 1/3)\n}"), {}, 0, "same quotient precision");
  check_display(compile_probe(third + "halt(a/3 == 1/3)\n}"), {}, 1, "same quotient value");
  {
    const auto test = compile_probe("program Third {\nconst THIRD = 1 / 3\n"
                                    "state { a: packed = 1 }\npause(a / 3 - THIRD)\n"
                                    "halt(a / 3 == THIRD)\n}");
    emulator::MK61 calc;
    for (const auto& preload : test.preloads)
      calc.set_register(preload.register_name, preload.value);
    run_listing(calc, test.steps, "quotient difference");
    require(calc.display_text() == "0,", "a named third must retain calculator precision");
    calc.press("С/П");
    require(calc.run_until_stable(1000, 6).stopped && calc.display_text() == "1,",
            "a register reused for a literal after pause must survive the second operand");
  }
  for (const auto& [expr, expected] :
       std::map<std::string, std::string>{{"1.2 / 1E10", "1,2      -10"},
                                          {"1.2 / 1E20", "1,2      -20"},
                                          {"1E-13 * 2", "2,       -13"},
                                          {"1E-13 / 2", "5,       -14"},
                                          {"1.2 * 1E10", "1,2       10"},
                                          {"1.2 * 1E20", "1,2       20"}}) {
    for (const auto& body : {"halt(" + expr + ")", "const C = " + expr + "\nhalt(C)"})
      check_display_text(compile_probe("program Tiny {\n" + body + "\n}"), {}, expected, body);
  }
  check_display(compile_probe("program Tiny { halt(1E-13 != 0) }"), {}, 1, "tiny value");
  check_display_text(compile_probe("program Tiny {\nstate { x: packed }\nhalt(1E-13*x)\n}"),
                     {{"x", 2}}, "2,       -13", "tiny nonzero coefficient");
  const auto installed = compile_probe("program Large {\nstate {\nexpected_mode_only(\"grd\")\n"
                                       "code: packed = 8.1020088E14\n}\nhalt(code)\n}");
  require(installed.setup_program.has_value(), "large constant needs the setup listing");
  emulator::MK61 calc({.angle_mode = "grad"});
  run_listing(calc, installed.setup_program->steps, "large constant installer");
  run_listing(calc, installed.steps, "large constant main");
  require(calc.display_text() == "8,1020088 14",
          "installer must enter the exponent after 8 digits");
}

void parser_named_ranges_and_match_cases() {
  const auto program = parse_program(R"mkpro(
program Ranges {
  const LOW = 1
  const HIGH = LOW + 2
  const STEP = -2
  board field(LOW..HIGH, -HIGH..HIGH)
  state {
    count: counter -HIGH..HIGH = 0
    slots: packed[LOW..HIGH] = 0
    pair: group(LOW..HIGH) {
      value: packed = 0
    }
    points: coord_list(field, HIGH)
  }
  for count in HIGH..LOW step STEP { slots[count]++ }
  match count {
    -HIGH..LOW => halt(1)
    otherwise => halt(0)
  }
}
)mkpro");
  const auto& p = *program.v2;
  require(p.boards.front().width == 3 && p.boards.front().height == 7 && p.state[0].min == -3 &&
              p.state[0].max == 3 && p.state[1].bank->max == 3 && p.state[2].bank->min == 1 &&
              p.state[3].count == 3 && p.body.at(1).predicate->op == ">=" &&
              p.body.at(1).body.back().expr == "2" &&
              p.body.back().cases[0].ranges.at(0).min == -3 &&
              p.body.back().cases[0].ranges.at(0).max == 1,
          "all static integer bounds must share constant resolution");
  const auto rejected = [](const std::string& body, int line, const std::string& fragment) {
    try {
      (void)parse_program("program Bad {\nconst N = 3\n" + body + "\n}");
    } catch (const ParseError& e) {
      require(e.line() == line && std::string(e.what()).find(fragment) != std::string::npos,
              "wrong range or match diagnostic: " + std::string(e.what()));
      return;
    }
    throw std::runtime_error("invalid bound or duplicate case was accepted: " + body);
  };
  rejected("state { x: counter 0..unknown }", 3, "unknown");
  rejected("for i in 99999999..99999999 { pause(i) }", 3, "cannot advance");
  rejected("for i in -99999999..-99999999 step -1 { pause(i) }", 3, "cannot advance");
  rejected("halt(bit_mask(28))", 3, "0..27");
  rejected("halt(bit_clear(8, -1))", 3, "0..27");
  rejected("state { a: packed[1..2] }\na[sin(0)] = 8", 4, "1..2");
  // A transfer can end the loop before the rounded step is reached.
  (void)parse_program("program Once {\nfor i in 99999999..99999999 { break }\nhalt(i)\n}");
  rejected("const F = 0.5\nboard field(0..F, 0..N)", 4, "integer");
  rejected("const Z = 0\nfor i in 1..3 step Z { halt(i) }", 4, "zero");
  rejected("const K = 1 + 1E12 - 1E12\nfor i in 1..3 step K { halt(i) }", 4, "zero");
  rejected("match x {\n1..3 => halt(1)\n3 => halt(2)\n}", 5, "Duplicate");
  rejected("match x {\n1..N => halt(1)\nN..5 => halt(2)\n}", 5, "Duplicate");
  rejected("match x {\nN, 3 => halt(1)\n}", 4, "Duplicate");
  rejected("match x {\n0..255 => halt(1)\n100 => halt(2)\n}", 5, "first used on line 4");
  rejected("match x {\nN => halt(1)\n-99999..99999 => halt(2)\n}", 5, "Duplicate");
  rejected("match x {\n-3..10, 0..255 => halt(2)\n}", 4, "Duplicate");
  rejected("match x {\n2,,3 => halt(2)\n}", 4, "Empty item");
  rejected("match x {\n3 => halt(1)\n2 + 1 => halt(2)\n}", 5, "Duplicate");
  rejected("const K = sqrt(4)\nmatch x {\nK => halt(1)\nK => halt(2)\n}", 6, "first used on line 5");
  rejected("match x {\n1..3 => halt(1)\nsqrt(4) => halt(2)\n}", 5, "Duplicate");
  rejected("const K = 1 / 3\nmatch x {\nK, inv(3) => halt(1)\n}", 5, "Duplicate");
  rejected("match x {\n1 / 3, 0.33333333 => halt(2)\n}", 4, "Duplicate");
  rejected("const K = sqrt(2)\nmatch x {\nK, 1.4142135 => halt(2)\n}", 5, "Duplicate");
  rejected("match x {\nint(sqrt(2)), 1 => halt(2)\n}", 4, "Duplicate");
  rejected("match x {\n1 / 1E12, 1E-12 => halt(2)\n}", 4, "Duplicate");
  rejected("const K = pow(2, 0.5)\nmatch x {\nK, pow(2, 0.5) => halt(2)\n}", 5, "Duplicate");
  rejected("fn abs(x) { return 7 }\nconst X = abs(-3)", 4, "user function");
  rejected("fn abs(x) { return 7 }\nstate { y: packed = abs(-3) }", 4, "user function");
  const auto strict = compile_source("program Add {\nfn f(x) { return x + 1 }\nhalt(f(3))\n}",
                                     CompileOptions{.strict = true});
  require(strict.implemented && strict.diagnostics.empty(), "function parameters are explicit");
  check_display(strict, {}, 4, "strict function parameter");
  const auto param_read =
      compile_source("program Read {\nfn f(x) {\nx = read()\nreturn x\n}\nhalt(f(2))\n}",
                     CompileOptions{.strict = true});
  require(param_read.implemented && param_read.diagnostics.empty(), "read into declared parameter");
  const auto global = compile_source("program Bad {\nfn f(x) { return x }\nx = 3\nhalt(f(x))\n}",
                                     CompileOptions{.strict = true});
  require(!global.implemented, "a parameter cannot declare a global with the same name");
}

void emulator_assignment_consumers() {
  const auto branch = [](const std::string& assignment, const std::string& test) {
    return compile_probe("program Compare {\nstate { x: packed = 0 }\n" + assignment + "\nif " +
                         test + " { halt(1) }\nhalt(0)\n}");
  };
  for (const std::string assign : {"x = 5", "x += 5"}) {
    for (const auto& [test, expected] : std::map<std::string, int>{{"x > 3", 1},
                                                                   {"3 < x", 1},
                                                                   {"x <= 3", 0},
                                                                   {"3 >= x", 0},
                                                                   {"x > 5", 0},
                                                                   {"x <= 5", 1},
                                                                   {"x > 0", 1},
                                                                   {"x <= 0", 0}}) {
      check_display(branch(assign, test), {}, expected, assign + " before " + test);
    }
  }

  const auto bank = [](const std::string& lines) {
    return compile_probe("program Write {\nstate {\nslots: packed[0..1] = [3,4]\ni:packed=0\n"
                         "x:packed=0\n}\nfn get() { return 7 }\n" +
                         lines + "\nhalt(slots[0])\n}");
  };
  for (const std::string lines :
       {"x = 8\nslots[i] = x", "x += 8\nslots[i] = x", "x = 7\nslots[i] = x + 1",
        "slots[i] = get() + 1", "slots[i] = 1 + get()", "slots[0] = get() + 1"}) {
    check_display(bank(lines), {}, 8, lines);
  }
}

void emulator_update_evaluation_order() {
  const auto update = [](const std::string& statement, const std::string& value = "n") {
    return compile_probe("program Update {\nstate { n: packed = 2 }\n"
                         "fn tick() {\nn++\nreturn n\n}\n" +
                         statement + "\nhalt(" + value + ")\n}");
  };
  for (const auto& [op, expected] :
       std::map<std::string, int>{{"+", 5}, {"-", -1}, {"*", 6}, {"%", 2}}) {
    check_display(update("n " + op + "= tick()"), {}, expected, "compound " + op);
    check_display(update("n = n " + op + " tick()"), {}, expected, "expanded " + op);
  }
  // The MK-61 computes a variable power approximately (2^3 displays 7.9999993).
  for (const std::string op : {"^=", "**=", "= n ^"})
    check_display(update("n " + op + " tick()", "n > 7.99 && n < 8.01"), {}, 1, op);
  for (const std::string op : {"/=", "= n /"})
    check_display(update("n " + op + " tick()", "n > 0.66 && n < 0.67"), {}, 1, op);
  for (const std::string value : {"n != 0", "(n != 0) * 1", "n == 1", "n > 0 && n < 2"}) {
    const auto index =
        compile_probe("program Index {\nstate {\nslots: packed[0..1] = [3,4]\nn: packed = 0\n}\n"
                      "fn bump() {\nn++\nreturn 1\n}\nslots[bump()] = " +
                      value + "\nhalt(10 * slots[1] + n)\n}");
    check_display(index, {}, 11, "compute target before " + value);
  }
  const auto changed =
      compile_probe("program Index {\nstate {\nslots: packed[0..1] = [3,4]\ni: packed = 0\n}\n"
                    "fn bump() {\ni++\nslots[0] = 4\nreturn 2\n}\nslots[i] += bump()\n"
                    "halt(10 * slots[0] + slots[1])\n}");
  check_display(changed, {}, 54, "preserve both index and old value across a call");
}

void compiler_declaration_scopes() {
  const auto strict = [](const std::string& body) {
    return compile_source("program Scope {\n" + body + "\n}", CompileOptions{.strict = true});
  };
  for (const std::string param : {"x", "y"}) {
    const auto local = strict("state { x: packed = 9 }\nfn f(" + param + ") {\n" + param +
                              "++\nreturn " + param + "\n}\nhalt(f(2) + x)");
    require(local.implemented && local.diagnostics.empty(), "local parameter " + param);
    check_display(local, {}, 12, "parameter must not overwrite state");
  }
  const auto nested = strict("fn g(x) {\n x++\n return x\n}\nfn f(x) { return g(2)+x }\n"
                             "halt(f(8))");
  require(nested.implemented && nested.diagnostics.empty(), "nested parameters");
  check_display(nested, {}, 11, "callee cannot change its caller's parameter");
  for (const std::string use :
       {"halt(socre)", "halt(socre + 1)", "if socre { halt(1) }", "score = socre", "pause(socre)",
        "state { a: packed[0..1] }\nhalt(a[socre])", "fn f(x) { return x }\nhalt(f(socre))",
        "if 1 { halt(0) }\nelse { halt(socre) }", "fn f(x) { return x }\nhalt(socre)",
        "fn f(socre) { return socre }\nhalt(socre)"}) {
    const auto typed = strict("state { score: packed = 2 }\n" + use);
    require(!typed.implemented && std::any_of(typed.diagnostics.begin(), typed.diagnostics.end(),
                                              [](const auto& d) {
                                                return d.code == "strict-allocation" &&
                                                       d.message.find("socre") != std::string::npos;
                                              }),
            "strict must reject " + use);
  }
  for (const std::string body :
       {"state {\nx: packed = 1\nx: packed = 2\n}",
        "state { x: packed = 1 }\nstate { x: packed = 2 }", "fn f(x,x) { return x }",
        "fn f() { return 1 }\nfn f() { return 2 }", "board f(0..1,0..1)\nboard f(0..2,0..2)",
        "state {\ng: group(1..2) { x: packed }\ng: group(1..2) { y: packed }\n}"}) {
    try {
      (void)parse_program("program Bad {\n" + body + "\nhalt(0)\n}");
    } catch (const ParseError& e) {
      require(e.line() >= 2 && std::string(e.what()).find("Duplicate") != std::string::npos,
              "duplicate declaration diagnostic: " + std::string(e.what()));
      continue;
    }
    throw std::runtime_error("duplicate declaration accepted: " + body);
  }
}

void compiler_source_validation() {
  const auto compile = [](const std::string& body, bool strict = true) {
    return compile_source("program Validate {\n" + body + "\n}", CompileOptions{.strict = strict});
  };
  const auto rejected = [&](const std::string& body, const std::string& message,
                            bool strict = true) {
    const auto test = compile(body, strict);
    require(!test.implemented && std::any_of(test.diagnostics.begin(), test.diagnostics.end(),
                                             [&](const auto& d) {
                                               return d.severity == DiagnosticSeverity::Error &&
                                                      d.message.find(message) != std::string::npos;
                                             }),
            "expected " + message + " for " + body);
  };
  const std::string bank = "state {\na: packed[1..3] = [4,5,6]\nb: packed = 7\n}\n";
  require(compile("state { a: packed[1..3] = [stack.Y, 4, 0] }\nhalt(a[2])").implemented,
          "stack slots are valid initializers inside an array");
  for (const std::string index : {"0.9", "1.5", "-0.1", "3 / 2", "1 + 3", "0", "1E20", "BAD",
                                  "1 / 3", "inv(7)", "sqrt(16)", "1 + 1 / 3", "sum(1,-2)",
                                  "grid_norm(0)", "digit_at(54,1)", "digit_set(0,1,7)",
                                  "pi()", "e()", "bit_mask(0)", "grid_norm(1E9)",
                                  "sum(99999999,2)", "1 + sum(99999999,2)",
                                  "abs(sum(99999999,2))", "int(sum(1 / 7 * 7, 8))"}) {
    const auto source = bank + "const BAD = 1 / 3\n";
    rejected(source + "halt(a[" + index + "])", "integer in 1..3");
    rejected(source + "a[" + index + "] = 8\nhalt(b)", "integer in 1..3", false);
  }
  rejected("state { g: group(1..2) { x: packed } }\ng[0.5].x++\nhalt(0)", "integer in 1..2");
  rejected("state { g: group(0..1) { x: packed } }\ng[1 / 3].x++\nhalt(0)", "integer in 0..1");
  rejected(bank + "state { v: packed = a[1.5] }\nhalt(v)", "integer in 1..3");
  const std::string wrapped = "fn id(v) { return v }\nfn pass(t) { return id(t) }\n";
  rejected(bank + wrapped + "halt(a[pass(0)])", "integer in 1..3");
  rejected(bank + wrapped + "halt(a[grid_wrap(pass(-1E8))])", "integer in 1..3");
  rejected("state { f: flag }\n" + wrapped + "f = pass(2)\nhalt(f)", "integer in 0..1");
  rejected(wrapped + "halt(bit_mask(pass(28)))", "integer in 0..27");
  rejected("state {\nk: packed = 2\nx: packed = bit_mask(k + 26)\n}\nhalt(x)", "integer in 0..27");
  rejected("state {\nk: packed = 2\nx: packed = digit_at(73, k - 0.5)\n}\nhalt(x)",
           "must be an integer");
  for (const std::string decl : {"packed = 2", "counter 0..3 = 2", "counter 2..4"}) {
    const auto fields = "state {\na: packed[0..1] = [1, 2]\nk: " + decl + "\n}\n";
    rejected(fields + "a[k] = 9\nhalt(k)", "integer in 0..1");
    rejected(fields + "halt(a[k])", "integer in 0..1");
  }
  rejected(wrapped + "halt(digit_at(42, pass(1.5)))", "must be an integer");
  rejected(wrapped + "match 0 {\n0 => halt(1)\npass(0) => halt(2)\notherwise => halt(3)\n}",
           "Duplicate match value");
  rejected(bank + "halt(a_1)", "Undeclared variable 'a_1'");
  rejected(bank + "if 0 { __typo++ }\nhalt(b)", "Undeclared variable '__typo'");
  rejected("halt(__mkpro_call_1)", "Undeclared variable '__mkpro_call_1'");
  rejected("halt(__typo)", "Undeclared variable '__typo'");
  rejected("__typo = read()\nhalt(__typo)", "Undeclared variable '__typo'");
  const auto good = [&](const std::string& body, int expected) {
    const auto result = compile(body);
    require(result.implemented && result.diagnostics.empty(), "clean compilation of " + body);
    check_display(result, {}, expected, body);
  };
  for (const std::string expr : {"sum(1,1)", "grid_norm(2)", "grid_wrap(-2)", "digit_at(42,1)",
                                 "digit_add(0,1,2)", "digit_set(9,1,2)", "eq_any(3,1,2)",
                                 "near_any(2,2,2,4)"}) {
    rejected("state { f: flag }\nf = " + expr + "\nhalt(f)", "integer in 0..1");
    rejected("match 2 {\n" + expr + " => halt(1)\n2 => halt(0)\notherwise => halt(3)\n}",
             "Duplicate match value");
  }
  good("const K = sum(grid_wrap(-5.9),-1)\n" + bank + "halt(a[K])", 5);
  rejected("state { f: flag }\nf = sum(1 / 7 * 7, 1)\nhalt(f)", "integer in 0..1");
  good("fn sum(x,y) { return x }\nstate { f: flag }\nf = sum(1,1)\nhalt(f)", 1);
  good("fn eq_any(x,y) { return 1 }\nstate { f: flag }\nf = eq_any(1,4)\nhalt(f)", 1);
  for (const auto& use : {"halt(typo(1))", "bogus()", "halt(abs(1,2))", "halt(pow(3))",
                          "halt(bit_set(1))", "halt(random(1,2,3,4))", "halt(entered(1))"}) {
    rejected("if 0 { " + std::string(use) + " }\nhalt(1)", "at line 2");
  }
  rejected("fn unused() { return typo(1) }\nhalt(0)", "Unknown function 'typo'");
  rejected("state { n: packed = 0 }\nfn preview(x) { n += x }\npreview(2)\nhalt(n)",
           "Function name 'preview' is reserved");
  good("state { n: packed = 0 }\nfn preview_value(x) { n += x }\npreview_value(2)\nhalt(n)", 2);
  good("fn abs(a,b) { return a+b }\nhalt(abs(1,2))", 3);
  good("fn empty() { return 2 }\nhalt(empty())", 2);
  good(bank + "fn f(a) { return a + 1 }\nhalt(f(3))", 4);
  good("state { __x: packed = 7 }\nhalt(__x)", 7);
  good(bank + "halt(a[1.0] + a[1+2])", 10);
  good(bank + "const K = sqrt(4)\nhalt(a[K])", 5);
  good(bank + "const K = int(sqrt(2))\nhalt(a[K])", 4);
  good("fn __mkpro_fractional_residue(x) { return x + 1 }\nhalt(__mkpro_fractional_residue(8))", 9);
  good("state { a: packed[0..1] = [3,7] }\nconst K = int(1 / 7 * 7)\nhalt(a[K])", 3);
  const std::string both = bank + "state { a_1: packed = 7 }\n";
  good(both + "halt(a[1])", 4);
  good(both + "a_1 = 8\nhalt(10*a_1 + a[1])", 84);
  good(both + "a[1] = 8\nhalt(10*a_1 + a[1])", 78);
  good(both + "state { i: packed = 1 }\na[i] = 9\nhalt(10*a_1 + a[i])", 79);
  good(bank + "fn f(a_1) { return a[1] + a_1 }\nhalt(f(7))", 11);
  good("state {\ng: group(1..2) { x: packed = [4,5] }\ng_x_1: packed = 7\n}\n"
       "halt(g[1].x + g_x_1)",
       11);
  for (const bool strict : {false, true}) {
    const std::string f = "fn f(a,b) { return a+b }\n";
    rejected(f + "state { x: packed }\nx=f(3,4)\nhalt(f(2))", "got 1 at line 5", strict);
    rejected("if 0 { halt(f()) }\n" + f, "got 0", strict);
    rejected(f + "f(1,2,3)", "got 3", strict);
    for (const auto& use :
         {"halt(a)", "a = 9", "a++", "a = read()", "pause(a:02)", "if 0 { halt(a) }"})
      rejected(bank + use, "requires an index", strict);
    rejected("state { g: group(1..2) { x: packed } }\ng = 3\nhalt(g)", "requires an index", strict);
    rejected(bank + "if 0 { halt(b[1]) }", "Unknown indexed state", strict);
    for (const auto& args : {"1,,2", ",1,2", "1,2,"}) {
      rejected(f + "f(" + args + ")", "Empty item", strict);
      rejected("state { a: packed[1..2] = [" + std::string(args) + "] }\nhalt(a[1])", "Empty item",
               strict);
    }
    rejected("fn finish(a,b) { halt(a+b) }\nfinish(1)", "got 1", strict);
    rejected("fn finish() { halt(1) }\nhalt(finish())", "has no return value", strict);
    rejected("fn int(x) { return x }\nhalt(int(1,2))", "Function 'int' expects 1 argument, got 2",
             strict);
    rejected("fn f(a) { return f() }\nhalt(f(2))", "got 0", strict);
  }
}

void emulator_disjoint_ranges() {
  const auto select = [](const std::string& type, const std::string& labels) {
    return compile_probe("program Ranges {\nstate { x: " + type + " }\nmatch x {\n" + labels +
                         " => halt(1)\notherwise => halt(0)\n}\n}");
  };
  for (const std::string type : {"counter 0..99", "packed"}) {
    const auto single = select(type, "1..9, 11..15");
    const auto split = select(type, "1..9 => halt(1)\n11..15");
    require(single.steps.size() <= split.steps.size(), "combining intervals must not cost cells");
    for (const int n : {0, 1, 7, 9, 10, 11, 15, 16})
      check_display(single, {{"x", n}}, (1 <= n && n <= 15 && n != 10), type);
    const auto separate = select(type, "20..24, 2, 6..10");
    for (const int n : {1, 2, 3, 5, 6, 10, 11, 19, 20, 24, 25})
      check_display(separate, {{"x", n}}, n == 2 || (6 <= n && n <= 10) || (20 <= n && n <= 24),
                    type);
  }
  const auto wide = select("packed", "0..255");
  const auto split = select("packed", "0..99,100..199,200..255");
  require(wide.steps.size() <= split.steps.size() &&
              select("packed", "0..99999999").steps.size() <= wide.steps.size(),
          "wide intervals must not enumerate labels");
  for (int n : {-1, 0, 100, 255, 256})
    check_display(wide, {{"x", n}}, n >= 0 && n <= 255, "byte range");
  check_display(select("packed = 5.5", "0..255"), {}, 0, "integer interval excludes fractions");
  check_display(select("packed = 5.5", "0..255,5.5"), {}, 1, "explicit fractional label");
  check_display(select("packed = 5.5", "5.5 => halt(2)\n0..255"), {}, 2, "mixed labels");

  const auto dispatch = [](const std::string& prefix, const std::string& selector) {
    return compile_probe("program Once {\nstate {\nx: packed\ny: packed\n}\n" + prefix + "match " +
                         selector + " {\n1..9,11..15 => halt(1)\notherwise => halt(0)\n}\n}");
  };
  require(dispatch("", "(x)").steps.size() == dispatch("", "x").steps.size(),
          "parentheses must not inhibit compact intervals");
  const auto computed = dispatch("", "x + 1");
  require(computed.steps.size() <= dispatch("y=x+1\n", "y").steps.size(),
          "a computed selector must be as compact as a manual temporary");
  for (int n : {0, 9, 10, 14, 15})
    check_display(computed, {{"x", n}}, n != 9 && n < 15, "computed range with one hole");
  for (const std::string x : {"-2.5", "1.5", "6.5", "10.5"})
    check_display(select("packed = " + x, "-4..-1, 1..3, 6..9, 11..15"), {}, 0, x);
}

void compiler_compact_score_and_ranges() {
  const auto formula = [](const std::string& body) {
    return compile_probe("program Points {\nstate {\na: packed\nb: packed\nscore: packed\n}\n" +
                         body + "\n}");
  };
  const auto compare = [&](const std::string& body, const std::string& expanded, int yes, int no) {
    const auto test = formula(body);
    const auto reference = formula(expanded);
    require(test.steps.size() <= reference.steps.size() &&
                test.registers.size() <= reference.registers.size(),
            body + " must be as compact as " + expanded);
    std::map<std::string, int> inputs{{"a", 3}, {"b", 2}};
    if (test.registers.contains("score"))
      inputs["score"] = 10;
    check_display(test, inputs, yes, body);
    inputs["a"] = 2;
    check_display(test, inputs, no, body);
  };
  compare("score = (a>b)*8 + score\nhalt(score)", "score += (a>b)*8\nhalt(score)", 18, 10);
  compare("score = (a>b)*8\nhalt(score)", "if a>b { score=8 }\nelse { score=0 }\nhalt(score)", 8,
          0);
  compare("score = (a>b)*8-7\nhalt(score)", "if a>b { score=1 }\nelse { score=-7 }\nhalt(score)", 1,
          -7);
  compare("halt(score + (a>b)*8)", "if a>b { halt(score + 8) }\nelse { halt(score) }", 18, 10);
  compare("score += (a>b)*8-1\nhalt(score)", "if a>b { score += 8 }\nscore--\nhalt(score)", 17, 9);

  const auto range = [](const std::string& type, const std::string& body) {
    return compile_probe("program Range {\nstate { x: " + type + " }\n" + body + "\n}");
  };
  const std::string cases = "match x {\n1..9 => halt(1)\notherwise => halt(0)\n}";
  const auto test = range("counter 0..99", cases);
  const auto reference = range("counter 0..99", "if x >= 1 && x <= 9 { halt(1) }\nhalt(0)");
  require(test.steps.size() <= reference.steps.size(), "integer interval must use bounds");
  for (int n : {0, 1, 2, 8, 9, 10, 99})
    check_display(test, {{"x", n}}, n >= 1 && n <= 9, "inclusive integer range");
  check_display(range("packed = 1.5", cases), {}, 0, "a fractional selector is not a range member");
  const auto packed = range("packed", cases);
  const auto guarded = range("packed", "if x >= 1 && x <= 9 && x % 1 == 0 { halt(1) }\nhalt(0)");
  require(packed.steps.size() <= guarded.steps.size(), "packed interval must use bounds and frac");
  for (int n : {-1, 0, 1, 5, 9, 10})
    check_display(packed, {{"x", n}}, n >= 1 && n <= 9, "packed integer range");
  const std::string negative = "match x {\n-3..1 => halt(1)\notherwise => halt(0)\n}";
  check_display(range("packed = -1.5", negative), {}, 0, "exclude negative fractions");
  check_display(range("packed = -2", negative), {}, 1, "include negative integers");
  const auto multiple = range("counter 0..99", "match x {\n1..9 => halt(5)\n11..22 => halt(6)\n"
                                               "25 => halt(7)\notherwise => halt(8)\n}");
  for (const auto& [n, expected] : std::map<int, int>{{1, 5}, {10, 8}, {22, 6}, {25, 7}})
    check_display(multiple, {{"x", n}}, expected, "several match intervals");
  const auto call =
      compile_probe("program Once {\nstate { n: packed = 0 }\nfn tick() {\nn++\nreturn n\n}\n"
                    "match tick() {\n2..5 => halt(1)\notherwise => halt(n+10)\n}\n}");
  check_display(call, {}, 11, "evaluate a match selector once");
  const auto label =
      compile_probe("program Label {\nstate { x: packed = 2 }\n"
                    "fn next() {\nx=9\nreturn 6\n}\nmatch x {\nnext(), 1..3 => halt(x)\n"
                    "otherwise => halt(0)\n}\n}");
  check_display(label, {}, 9, "save the selector before an effectful label");
  const auto indexed = compile_probe("program Index {\nstate { a: packed[1..3] = [1,6,9] }\n"
                                     "match a[2] {\n1..9 => halt(1)\notherwise => halt(0)\n}\n}");
  require(indexed.steps.size() <= packed.steps.size(), "a static indexed read needs no temporary");
  check_display(indexed, {}, 1, "indexed range selector");
}

void emulator_observable_calls() {
  const auto check = [](const std::string& action, int expected) {
    const auto program =
        compile_probe("program Calls {\nstate {\ni: packed = 1\nn: packed = 0\ntmp: packed\n}\n"
                      "fn bound() {\nn++\nreturn 3\n}\n" +
                      action + "\n}");
    check_display(program, {}, expected, action);
  };
  check("tmp = bound()\nhalt(n)", 1);
  check("tmp = bound() + 10\ntmp = 5\nhalt(n)", 1);
  check("i += bound()\nhalt(10*n+i)", 14);
  check("i = bound() != 0\nhalt(10*n+i)", 11);
  check("if bound() { i++ }\nhalt(10*n+i)", 12);
  check("match bound() {\n1 => i++\notherwise => i--\n}\nhalt(10*n+i)", 10);
  check("match bound() {\n1 => i++\n2 => i--\notherwise => i = 9\n}\nhalt(10*n+i)", 19);
  check("if bound() { tmp = 1 }\nelse { tmp = 2 }\nhalt(n)", 1);
  check("while i <= bound() { i++ }\nhalt(n)", 4);
  check("while i <= bound() {\ni++\ncontinue\n}\nhalt(n)", 4);
  check("if i == 0 && bound() { i++ }\nhalt(n)", 0);
}

void emulator_statement_parameters() {
  const auto check = [](const std::string& body, int expected) {
    check_display(compile_probe("program Params {\n" + body + "\n}"), {}, expected, body);
  };
  check("fn sum(a,b) { halt(a+b) }\nsum(2,3)", 5);
  check("fn square(a) { halt(a*a) }\nsquare(3)", 9);
  check("fn ignore(a) { halt(1) }\nignore(3)", 1);
  check("state { n: packed = 1 }\nfn later(a) {\nn++\nhalt(n+a)\n}\nlater(7)", 9);
  for (const auto& [args, expected] : std::map<std::string, int>{{"n, inc() > 0 && n > 0", 11},
                                                                 {"inc(), inc() > 0 && n > 0", 21},
                                                                 {"inc(), inc() + inc()", 27}}) {
    check("state { n: packed = 1 }\nfn inc() {\nn++\nreturn n\n}\n"
          "fn pair(a,b) { halt(10*a+b) }\npair(" +
              args + ")",
          expected);
  }
  check("state { n: packed = 0 }\nfn add(a,b) { n += a+b }\nadd(2,3)\nhalt(n)", 5);
  check("state { n: packed = 0 }\nfn tick() {\nn++\nreturn 3\n}\n"
        "fn show_n(a) { halt(n) }\nshow_n(tick())",
        1);
}

void emulator_display_field_order() {
  const auto fields = [](const std::string& body) {
    return compile_probe("program Fields {\nstate {\na: packed = 1\nb: packed = 2\n}\n" + body +
                         "\n}");
  };
  check_display(fields("halt(a,b:02)"), {}, 102, "scale packed prefix");
  const auto padded = [](const CompileResult& program, int value, const std::string& expected,
                         bool resume = false) {
    emulator::MK61 calc;
    require(program.setup_program.has_value(), "install the display mask on the calculator");
    run_listing(calc, program.setup_program->steps, "decimal display installer");
    if (program.registers.contains("a"))
      calc.set_register(program.registers.at("a"), std::to_string(value));
    run_listing(calc, program.steps, "decimal display");
    require(calc.display_text() == expected,
            "expected " + expected + " got " + calc.display_text());
    if (resume) {
      calc.press("С/П");
      require(calc.run_until_stable(1000, 6).stopped && calc.display_text() == "7,",
              "resume after a zero-padded pause");
    }
  };
  padded(fields("pause(a:02,b:02)\nhalt(7)"), 1, "0102,", true);
  padded(fields("halt(a:03,b)"), 2, "0022,");
  padded(fields("halt(a + 1:03)"), 1, "002,");
  padded(fields("halt(a:08)"), 2, "00000002,");
  for (const auto& body : {"halt(a:03)", "pause(a:03)\nhalt(7)"}) {
    const auto display = fields(body);
    for (const auto& [n, expected] : std::map<int, std::string>{{0, "000,"},
                                                                {2, "002,"},
                                                                {99, "099,"},
                                                                {100, "100,"},
                                                                {600, "600,"},
                                                                {999, "999,"},
                                                                {1234, "1234,"},
                                                                {-2, "-2,"}})
      padded(display, n, expected, std::string(body).starts_with("pause"));
  }
  const auto bounded = compile_probe("program Count {\nstate { a: counter 0..59 }\nhalt(a:02)\n}");
  require(bounded.steps.size() <= 4, "a bounded field needs only a mask recall and addition");
  padded(bounded, 9, "09,");
  padded(bounded, 59, "59,");
  padded(fields("halt(a:01,a:01)"), 1, "11,");
  padded(fields("halt(a:01,b:02)"), 0, "002,");
  padded(fields("halt(a:01,b:02,a:02)"), 1, "10201,");
  check_display(compile_probe("program Changed {\nstate {\na: packed = 0\nb: packed = 2\n}\n"
                              "a++\nhalt(a,b:02)\n}"),
                {}, 102, "a zero initializer is not proof of a zero prefix");
  const auto check = [](const std::string& display, int expected) {
    const auto program = compile_probe(
        "program Order {\nstate { a: counter 0..99 = 1 }\nfn inc() {\na++\nreturn a\n}\n"
        "fn next() { return inc() }\n" +
        display + "\n}");
    check_display(program, {}, expected, display);
  };
  check("halt(a,inc())", 12);
  check("pause(a,inc())\nhalt(0)", 12);
  padded(compile_probe("program Order {\nstate { a: counter 0..99 = 1 }\n"
                       "fn next() {\na++\nreturn a\n}\nhalt(a:02,next():02)\n}"),
         1, "0102,");
  check("halt(inc(),a)", 202);
  check("halt(inc(),inc())", 23);
  check("halt(inc(),a,inc())", 2023);
  check("halt(a,inc() != 0 && a == 2)", 11);

  const auto needs_zero_check = [](const std::string& action) {
    const auto test = compile_probe(
        "program Rolls {\nstate {\ndie: counter 1..6 = 1\nscore: counter 0..99 = 0\n"
        "total: counter 0..999 = 0\nroll: counter 0..99 = 0\n}\n"
        "fn advance() { roll++ }\n" +
        action + "\npause(die, \".-\", score:02, \"-\", total:03, \"-\", roll:02)\nhalt(0)\n}");
    require(test.listing.find("display template exponent loop") != std::string::npos,
            "expected a dynamic exponent");
    return test.listing.find("display template zero exponent") != std::string::npos;
  };
  require(!needs_zero_check("advance()"), "a guaranteed increment excludes zero");
  require(needs_zero_check("if die > 1 { advance() }"), "a skipped increment permits zero");
  require(needs_zero_check("advance()\nroll = 0"), "a reset after the increment permits zero");
}

void compiler_bounded_values() {
  const auto formula = [](const std::string& expr) {
    // check_display supplies a different register value on each run.
    return compile_probe("program Range {\nstate { a: counter 0..99 }\nhalt(" + expr + ")\n}");
  };
  const auto same_codes = [&](const std::string& expected,
                              std::initializer_list<std::string> expressions) {
    const auto compact = formula(expected);
    for (const auto& expr : expressions) {
      const auto test = formula(expr);
      require(test.steps.size() == 2 && test.steps.size() == compact.steps.size() &&
                  std::equal(test.steps.begin(), test.steps.end(), compact.steps.begin(),
                             [](const auto& x, const auto& y) { return x.opcode == y.opcode; }),
              "expected the same codes for " + expr + " and " + expected);
    }
  };
  same_codes("a", {"min(a,99)", "max(a,0)", "min(99,a)", "max(0,a)", "int(a)", "abs(a)", "max(a,a)",
                   "min(a,a)", "a + (a > 99)"});
  same_codes("0", {"frac(a)", "a % 1", "a != a", "a > 99", "0 > a", "99 < a", "a && 0"});
  same_codes("1", {"a == a", "a <= 99", "a >= 0", "a || 1"});
  require(formula("min(a+1, 100)").steps.size() == formula("a+1").steps.size(),
          "the shifted counter stays in range");
  const auto branch = [](const std::string& test) {
    return compile_probe("program Range {\nstate { a: counter 0..99 }\nif " + test +
                         " { halt(1) }\nhalt(0)\n}");
  };
  for (const std::string test : {"a <= 99", "a > 99", "a == a"}) {
    const auto program = branch(test);
    require(program.steps.size() == 2, "statically determined branch " + test);
    check_display(program, {}, test == "a > 99" ? 0 : 1, test);
  }
  for (const std::string test : {"a == 6 || a == 6", "a == 6 && a == 6"}) {
    const auto value = formula(test);
    const auto condition = branch(test);
    require(value.steps.size() <= formula("a == 6").steps.size() &&
                condition.steps.size() <= branch("a == 6").steps.size(),
            "a repeated pure test should be evaluated once");
    for (const int input : {0, 6, 99}) {
      check_display(value, {{"a", input}}, input == 6, test);
      check_display(condition, {{"a", input}}, input == 6, test);
    }
  }
  check_display(compile_probe("program Wrap {\nstate { a: counter 0..9 = 9 }\na++\n"
                              "if a > 9 { a = 0 }\nhalt(a)\n}"),
                {}, 0, "retain a rollover guard after an update");
  const auto below = formula("a < 99");
  const auto clamp = formula("min(a, 98)");
  for (const int input : {0, 98, 99}) {
    check_display(below, {{"a", input}}, input < 99, "strict comparison at the upper bound");
    check_display(clamp, {{"a", input}}, std::min(input, 98), "partial clamp");
  }
  for (const std::string dividend : {"a", "int(a)"}) {
    const auto wrapped = compile_probe("program Wrap {\nstate { a: counter 0..9 }\n"
                                       "a = frac(" +
                                       dividend +
                                       " / 4) * 4\n"
                                       "if a <= 0 { a += 4 }\nhalt(a)\n}");
    require(std::none_of(wrapped.steps.begin(), wrapped.steps.end(),
                         [](const auto& step) { return step.opcode == 0x34; }),
            "wrapping a counter must not reintroduce an integer conversion");
    for (int input = 0; input <= 9; ++input)
      check_display(wrapped, {{"a", input}}, (input + 3) % 4 + 1, "one-based counter");
  }
  check_display(compile_probe("program Shadow {\nstate { a: counter 0..99 = 1 }\n"
                              "fn f(a) { return max(a, 0) }\nhalt(f(-4))\n}"),
                {}, 0, "a parameter does not inherit the shadowed counter range");
  for (const std::string body :
       {"state { x: counter 0..9 = 1.5 }", "state { x: counter 0..4 = 9 }",
        "state { x: counter -2..2 = -3 }", "state { x: flag = 2 }",
        "const BAD = 5\nstate { x: counter 0..4 = BAD }", "state { x: counter 0..9 }\nx = 3/2",
        "state { x: flag }\nif 1 { x = -1 }", "state { x: flag[0..1] = [1,2] }",
        "state { x: flag[0..1] }\nx[1] = 2",
        "state { x: flag = sqrt(4) }", "state { x: flag = 1 / 3 }",
        "state { x: flag = sqrt(2) }", "state { x: counter 0..1 = 0 }\nx = sqrt(4)",
        "const K = inv(3)\nstate { x: flag[0..1] = [0,K] }",
        "state { g: group(1..2) { x: counter 0..4 } }\ng[1].x = 5"}) {
    try {
      (void)parse_program("program Bad {\n" + body + "\nhalt(0)\n}");
    } catch (const ParseError& e) {
      const std::string message = e.what();
      require(e.line() >= 2 && message.find("integer in") != std::string::npos &&
                  message.find("x") != std::string::npos,
              "bounded value diagnostic for " + body + " got " + message);
      continue;
    }
    throw std::runtime_error("invalid constant accepted in " + body);
  }
  (void)parse_program("program Bounds {\nstate {\nx: counter -2..2 = -2\nok: flag = 1\n"
                      "y: counter 0..9 = stack.X\n}\nx = 2\nok = x == y\nx++\nhalt(x)\n}");
  (void)parse_program("program Exact {\nconst K = sqrt(4)\nstate { x: counter 0..2 = K }\n"
                      "x = int(1 / 7 * 7)\nhalt(x)\n}");
}

namespace {

auto startup_screens(const CompileOptions& options) {
  return [options](const std::string& body, std::initializer_list<std::string> expected,
                   std::initializer_list<std::string> inputs = {}) {
    const auto result = compile_source("program Startup {\n" + body + "\n}", options);
    require(result.implemented && result.diagnostics.empty(), "compile " + body);
    emulator::MK61 calc;
    if (result.setup_program)
      run_listing(calc, result.setup_program->steps, "installer for " + body);
    else
      for (const auto& preload : result.preloads)
        calc.set_register(preload.register_name, preload.value);
    run_listing(calc, result.steps, body);
    for (const auto& input : inputs) {
      calc.input_number(input, true);
      calc.press("С/П");
      require(calc.run_until_stable(2000, 6).stopped, "input for " + body);
    }
    for (auto it = expected.begin(); it != expected.end(); ++it) {
      if (it != expected.begin()) {
        calc.press("С/П");
        require(calc.run_until_stable(2000, 6).stopped, "resume " + body);
      }
      require(calc.display_text() == *it, body + " expected " + *it + " got " + calc.display_text());
    }
    return result;
  };
}

} // namespace

void emulator_expression_and_board_composition() {
  for (const bool no_search : {false, true}) {
    CompileOptions options;
    options.strict = true;
    options.disable_candidate_search = no_search;
    const auto screens = startup_screens(options);
    screens("state {\na: packed = 0\nb: packed = 2\nn: packed = 2\n}\n"
            "fn first(x, y) { return x }\npause(int(first(b, sum(a, (3 || b))) / 7) + a)\n"
            "halt(n)", {"0,", "2,"});
    const std::string bank = "state {\na: packed[1..2] = [3, 4]\ni: packed = 1\n}\n";
    screens(bank + "fn touch() {\na[2] = 7\nreturn 2\n}\na[i] = touch()\n"
            "pause(a[1])\nhalt(a[2])", {"2,", "7,"});
    const std::string copy = "state {\nn: packed\na: packed\n}\nloop {\nn = read()\na = n\n";
    screens(copy + "pause(a > 1)\n}", {"1,"}, {"4"});
    screens(copy + "pause(a % 10)\n}", {"4,"}, {"4"});
    const std::string read = "state { x: packed }\nx = read()\n";
    // input_number replays key presses. Enter each sign after its digits.
    screens(bank + "halt(read() ^ a[i])", {"-8,"}, {"2-"});
    screens(read + "halt(sign(-(x / 1E50)))", {"-1,"}, {"1E50-"});
    screens(read + "halt(sign(min(sqr(x), 2)))", {"1,"}, {"1E50-"});
    screens(read + "halt(min(2, x * x))", {"2,"}, {"3-"});
    screens(read + "halt(min(x, 10) - x)", {"0,"}, {"2"});
    screens(read + "halt(max(10, x) - x)", {"8,"}, {"2"});
    screens(bank + "halt(read() ^ a[1])", {"-8,"}, {"2-"});
    screens("state { a: packed[1..2] = [stack.Y, 3] }\nhalt(read() ^ a[2])",
            {"-8,"}, {"2-"});
    // A runtime exponent uses F x^y, which can round 3^2 just below 9.
    // The test distinguishes the updated square from the initial cube.
    screens(bank + "a[i] = 2\nhalt(read() ^ a[1] < 10)", {"1,"}, {"3"});
    screens("fn f() { return -3 }\nhalt(read() ^ f())", {"-1,25     -01"}, {"2-"});

    const auto grid = screens("board f(0..2, 0..2)\nhalt(random(f))", {"10,"});
    require(std::ranges::count_if(grid.steps, [](const auto& step) {
      return step.opcode == 0x3b;
    }) == 1, "one draw per board coordinate");
    screens("board f(1..2, 1..2)\nhalt(random(f))", {"12,"});
    screens("board f(0..2, 0..2)\nhalt(3 + random(f))", {"13,"});
    screens("board f(0..2, 0..2)\nhalt(read() + random(f))", {"13,"}, {"3"});
    const std::string cells = "\nstate { m: cells(f) = 0 }\n";
    for (const std::string axes : {"0..0, 0..6", "0..6, 0..0"}) {
      const auto line = "board f(" + axes + ")" + cells;
      screens(line + "m += 6\nhalt(line_count(m, 0))", {"1,"});
      screens(line + "m += 0\nhalt(line_count(m, 0))", {"1,"});
    }
    screens("board f(0..0, 2..8)" + cells + "m += 8\nm += 3\nhalt(line_count(m, 7))", {"2,"});
    screens("board f(4..5, 5..6)" + cells + "m += 54\nm += 55\nhalt(line_count(m, 54))", {"2,"});
    screens("board f(2..3, 0..1)" + cells + "m += 2\nm += 3\nhalt(line_count(m, 2))", {"2,"});
    screens("board f(0..1, 1..2)" + cells + "m += 10\nm += 11\nhalt(line_count(m, 10))", {"2,"});
    screens("board f(0..1, 0..1)" + cells + "m += 1\nm += 10\nhalt(line_count(m, 0))", {"1,"});
    screens("board f(1..2, 1..2)" + cells + "m += 11\nm += 12\nhalt(line_count(m, 11))", {"2,"});

    screens("state { a: packed }\nfn f() { return read() + 1 }\npause(42)\na = f()\n"
            "pause(43)\nhalt(10 * a + f())", {"46,"}, {"3", "5"});
    screens("state { a: packed }\nfn f() { return read() + 1 }\npause(42)\na = f()\n"
            "halt(10 * a + f())", {"46,"}, {"3", "5"});
    const std::string ask = "state { n: packed }\nfn ask() {\nmatch n {\n1 => pause(41)\n"
                            "2 => pause(42)\notherwise => pause(43)\n}\n}\nn = read()\n"
                            "ask()\nhalt(read() + 1)";
    for (const std::string branch : {"1", "2", "7"})
      screens(ask, {"4,"}, {branch, "3"});
    const std::string negation = "fn f() { return !read() }\npause(42)\nhalt(f())";
    screens(negation, {"0,"}, {"3"});
    screens(negation, {"1,"}, {"0"});

    const std::string roll = "state { n: packed }\nloop {\nn = random(1..9)\npause(";
    screens(roll + "grid_norm(n, 2))\n}", {"2,", "2,", "1,", "1,", "2,", "1,", "2,", "2,"});
    screens(roll + "n % 2 != 1)\n}", {"1,", "1,", "0,", "0,", "1,", "0,", "1,", "1,"});
    screens(roll + "1 == n % 2)\n}", {"0,", "0,", "1,", "1,", "0,", "1,", "0,", "0,"});
    screens(roll + "abs(n % 2))\n}", {"0,", "0,", "1,", "1,", "0,", "1,", "0,", "0,"});
    screens(roll + "int(n / 2))\n}", {"2,", "3,", "4,", "0,", "4,", "4,", "2,", "3,"});

    const std::string pair = "state {\ni: counter 1..9\nj: counter 1..9\n}\n"
                             "i = read()\nj = read()\n";
    const std::string single = "state { i: counter 1..9 }\ni = read()\n";
    const auto compact = [&](const std::string& expr, const std::string& expected,
                             std::size_t limit, bool two = false) {
      const auto body = (two ? pair : single) + "halt(" + expr + ")";
      const auto code = two ? screens(body, {expected}, {"5", "2"})
                            : screens(body, {expected}, {"5"});
      require(code.steps.size() <= limit, "compact lowering for " + expr);
    };
    compact("min(i, max(i, j))", "5,", 5, true);
    compact("max(min(j, i), i)", "5,", 5, true);
    compact("digit_set(10*i + j, 1, digit_at(10*i + j, 1))", "52,", 8, true);
    compact("digit_set(10*i + j, 2, digit_at(10*i + j, 2))", "52,", 8, true);
    compact("grid_norm(i + 9, 9)", "5,", 2);
    compact("near_any(i, 1, 4, 5, 6) >= 0", "1,", 13);
    compact("int(i / 2) * 2 + i % 2", "5,", 2);
    screens(single + "halt(near_any(i, 1, 2, 8) >= 0)", {"0,"}, {"5"});
    screens(single + "halt(grid_norm(i + 8, 9))", {"9,"}, {"1"});
    screens(single + "halt(int(i / 2) * 2 + i % 3)", {"6,"}, {"5"});
    screens(single + "halt(min(i, max(i, read())))", {"5,"}, {"5", "7"});
  }
}

void emulator_operand_preservation() {
  for (const bool no_search : {false, true}) {
    CompileOptions options;
    options.strict = true;
    options.disable_candidate_search = no_search;
    const auto screens = startup_screens(options);
    const std::string input = "state { x: packed }\nx = read()\n";
    screens(input + "if x > 0 { x += 2 }\nhalt(x)", {"9,"}, {"7"});
    screens(input + "if x > 0 { x += 2 }\nhalt(x)", {"-7,"}, {"7-"});
    screens(input + "pause(!x)\nhalt(x)", {"0,", "7,"}, {"7"});
    screens(input + "if x < 0 { halt(0) }\nhalt(x)", {"7,"}, {"7"});
    screens("state { x: packed }\nx = 7\nif x { pause(1) }\nhalt(x)", {"1,", "7,"});
    const std::string bank = "state {\na: packed[1..2] = [3, 4]\ni: packed = 1\n}\n";
    screens(bank + "a[i] += a[i] + i\nhalt(a[1])", {"7,"});
    screens(bank + "a[i] += a[i] * a[i]\nhalt(a[1])", {"12,"});
    screens(bank + "halt(read() ^ a[1 + 0])", {"-8,"}, {"2-"});
    screens(bank + "fn cube() { return a[1] }\nhalt(read() ^ cube())", {"-8,"}, {"2-"});
    screens("const N = 3\nstate { a: packed[1..2] = [N, 4] }\nhalt(read() ^ a[1])",
            {"-8,"}, {"2-"});
    screens(bank + "a[i] = 2\nhalt(read() ^ a[1 + 0] < 10)", {"1,"}, {"3"});
    const std::string ask = input + "if x == 1 { pause(42) } else { pause(43) }\nhalt(read()+1)";
    screens(ask, {"4,"}, {"1", "3"});
    screens(ask, {"6,"}, {"2", "5"});
    screens(input + "if x == 1 { pause(42) } else { pause(43) }\nhalt(!read())",
            {"0,"}, {"1", "3"});
    screens(input + "match x {\n1 => pause(42)\notherwise => pause(43)\n}\nhalt(!read())",
            {"1,"}, {"2", "0"});
    screens(input + "if x == 1 { pause(42) }\nhalt(read()+1)", {"6,"}, {"2", "5"});
    screens("halt(int(1 + 2 * random(1, 1.5)))", {"3,"});
    screens("state { x: packed = 9 - int(random(2, 3)) }\nhalt(x)", {"7,"});
    for (const std::string draw : {"n = random(1..9)", "a = random(1..9)\nn = a"}) {
      for (const std::string parity : {"n % 2", "n % 2 > 0", "1 <= n % 2"}) {
        screens("state {\na: packed\nn: packed\n}\nloop {\n" + draw + "\npause(" + parity +
                    ")\npause(n)\n}",
                {"0,", "4,", "0,", "6,", "1,", "9,", "1,", "1,", "0,", "2,", "1,", "3,"});
      }
    }
    screens("halt(2 < bit_mask(1))", {"1,"});
    screens("halt(9 - bit_has(bit_mask(0), 0))", {"8,"});
    screens("state { b: packed = 9 - bit_mask(0) }\nhalt(b)", {"9,       -01"});
    screens("state { b: packed = bit_or(bit_mask(0), bit_mask(1)) }\nhalt(b)", {"8,3"});
    screens("halt(bit_mask(27))", {"8,0000008"});
    for (const std::string count : {"line_count", "neighbor_count"})
      screens("board f(0..1, 0..1)\nstate { m: cells(f) = 0 }\nm += 0\nhalt(9 - " +
                  count + "(m, 1))", {"8,"});
    const std::string field = "state { x: counter 0..99 }\nfn next(t) { return t + 1 }\nx = read()\n";
    screens(field + "halt(1, next(x))", {"1043,"}, {"42"});
    screens(field + "halt(1, next(x))", {"1100,"}, {"99"});

    const std::string pair = "state {\ni: counter 1..9\nj: counter 1..9\n}\ni = read()\nj = read()\n";
    const std::string single = "state { i: counter 1..9 }\ni = read()\n";
    const auto compact = [&](const std::string& expr, const std::string& result, std::size_t limit,
                             bool two = false) {
      const auto body = (two ? pair : single) + "halt(" + expr + ")";
      const auto code = two ? screens(body, {result}, {"5", "2"}) : screens(body, {result}, {"5"});
      require(code.steps.size() <= limit, "compact lowering for " + expr);
    };
    compact("min(i,j) == max(j,i)", "0,", 12, true);
    compact("i^2 + j^2 - 2*i*j", "9,", 8, true);
    compact("i % 4 % 2", "1,", 10);
    compact("digit_at(digit_set(12,1,i),1)", "5,", 2);
    compact("eq_any(i,3,4,5,6,7) == 0", "1,", 13);
    screens(single + "halt(i % 3 % 2)", {"0,"}, {"5"});
    screens(single + "halt(eq_any(i,3,4,6,7) == 0)", {"0,"}, {"5"});
    screens(single + "halt(digit_at(digit_set(12,1,i),2))", {"1,"}, {"5"});
  }
}

void emulator_indexed_setup_and_display_interactions() {
  for (const bool no_search : {false, true}) {
    CompileOptions options;
    options.strict = true;
    options.disable_candidate_search = no_search;
    const auto screens = startup_screens(options);
    const std::string bank = "state {\na: packed[1..3] = [4, 5, 6]\ni: packed = 1\n}\n";
    const std::string observe = "\npause(a[1])\nhalt(a[2])";
    screens(bank + "a[i] += a[i+1]" + observe, {"9,", "5,"});
    screens(bank + "a[i+1] = a[i+1] - a[abs(i)]" + observe, {"4,", "1,"});
    screens(bank + "a[i+1] += a[i+1] * 2" + observe, {"4,", "15,"});
    screens("state {\na: packed[1..2] = [23,45]\ni: packed = 1\n}\n"
            "halt(digit_set(a[i], 1, 7))", {"27,"});
    const auto list = screens("state { a: packed[1..3] = [1, random(3..3) > 0, 2] }\n"
                              "halt(a[2])", {"1,"});
    const auto draw = [](const auto& step) { return step.opcode == 0x3b; };
    require(list.setup_program && std::ranges::count_if(list.setup_program->steps, draw) == 1,
            "a comparison in a list initializer draws exactly once");
    const auto setup = [&](const std::string& expr, const std::string& expected) {
      screens("state {\nx: packed = random(3..3)\ny: packed = " + expr + "\n}\nhalt(y)",
              {expected});
    };
    setup("1 + (!x)", "1,");
    setup("1 + 2 * (3 + (!x))", "7,");
    setup("1 + 2 * (3 + int(x))", "13,");
    screens("state {\nx: packed = random(234..234)\ni: packed = 2\np: packed = 7\n"
            "y: packed = 9 - digit_add(x, i, p)\n}\nhalt(y)", {"-295,"});
    screens("state { k: packed = 3 }\nhalt(read() ^ k)", {"-27,"}, {"3-"});
    const std::string match = "const K = 0.99999999\nstate { x: packed }\nx = read()\n"
                              "match x {\nK => halt(1)\notherwise => halt(9)\n}";
    screens(match, {"9,"}, {"1"});
    screens(match, {"1,"}, {"99999999E-8"});

    const std::string board = "board f(1..2, 1..2)\nstate { m: cells(f) = 0 }\nm += 11\n";
    const auto adjacent = screens(board + "halt(neighbor_count(m, random(12..12)))", {"1,"});
    require(std::ranges::count_if(adjacent.steps, draw) == 1, "one coordinate, one draw");
    for (const std::string cell : {"12", "21", "22"})
      screens(board + "halt(line_count(m, " + cell + "))", {"1,"});
    screens("board f(1..2, 1..2)\nstate { m: cells(f) = 0 }\nhalt(line_count(m, 12))", {"0,"});
    screens("state { x: packed = 2 }\nfn ask() {\nif x { pause(42) } else { pause(43) }\n}\n"
            "ask()\nhalt(read() > 2)", {"1,"}, {"3"});
    screens("fn f() { return read() + 1 }\npause(42)\nhalt(f())", {"4,"}, {"3"});
    screens("state { x: packed }\nfn f() { return read() + 1 }\npause(42)\nx = read()\n"
            "halt(f())", {"4,"}, {"5", "3"});
    const std::string roll = "state { n: packed }\nloop {\nn = random(1..9)\npause(n % ";
    screens(roll + "10)\n}", {"4,", "6,", "9,", "1,", "8,", "9,", "4,", "6,"});
    screens(roll + "2)\n}", {"0,", "0,", "1,", "1,", "0,", "1,", "0,", "0,"});
    screens(roll + "2 == 0)\n}", {"1,", "1,", "0,", "0,", "1,", "0,", "1,", "1,"});
    screens(roll + "3 != 0)\n}", {"1,", "0,", "0,", "1,", "1,", "0,", "1,", "0,"});
    screens("loop { pause(1 + (random(1..9) % 2)) }",
            {"1,", "1,", "2,", "2,", "1,", "2,", "1,", "1,"});
    const auto flag = screens(
        "state {\na: packed = 0\nb: packed = 2\nn: packed = 4\nresult: packed\n}\n"
        "fn tick() {\nn++\nreturn n\n}\nfn pair(x, y) { return x * 10 + y }\n"
        "if abs(((min(pair(tick(), b), n) % 6 && a) % 9)) { result = 1 }\n"
        "else { result = 0 }\npause(result)\nhalt(n)", {"0,", "5,"});
    require(flag.steps.size() <= (no_search ? 44U : 39U),
            "a redundant remainder must not force a temporary for a logical value");
    const std::string digit = "state { i: counter 0..9 }\ni = read()\n";
    screens(digit + "halt(1, digit_add(i, 2, 7))", {"175,"}, {"5"});
    screens(digit + "halt(1, grid_norm(i, 10))", {"110,"}, {"0"});

    const auto compact = [&](const std::string& expr, const std::string& result, std::size_t cells) {
      const auto listing = screens("state {\ni: counter 1..9\nj: counter 1..9\n}\n"
                                   "i = read()\nj = read()\nhalt(" + expr + ")", {result}, {"5", "2"});
      require(listing.steps.size() <= cells, "compact lowering for " + expr);
    };
    compact("max(i, j) - min(i, j)", "3,", 8);
    compact("digit_set(digit_set(12, 1, i), 1, j)", "12,", 5);
    compact("eq_any(i, 1, 2, 3) == 0", "0,", 12);
    compact("i > j || i < j", "1,", 9);
  }
}

void emulator_decimal_operands_and_neighbors() {
  for (const bool no_search : {false, true}) {
    CompileOptions options;
    options.strict = true;
    options.disable_candidate_search = no_search;
    const auto screens = startup_screens(options);
    const std::string read_fn = "fn f() { return read() }\n";
    require(screens(read_fn + "halt(f() + 1)", {"6,"}, {"5"}).steps.size() <= 5,
            "separate a keyboard answer from an immediately following digit");
    require(screens("state { i: packed = 3 }\n" + read_fn + "halt(f() + i)", {"8,"}, {"5"})
                .steps.size() <= 4, "a register recall already separates number entries");
    screens("state { k: packed = 2 }\nhalt(read() ^ k)", {"25,"}, {"5"});
    for (const std::string expr : {"read() ^ k", "read() ** k", "pow(read(), k)"}) {
      const auto code = "state { k: packed }\nk = read()\nhalt(" + expr + " > 28)";
      screens(code, {"0,"}, {"2", "5"});
      screens(code, {"1,"}, {"5", "2"});
    }

    const std::initializer_list<std::string> draws = {"4,", "6,", "9,", "1,", "8,", "9,", "4,"};
    for (const std::string expr : {"abs(random(1..9))", "grid_norm(random(1..9), 10)"})
      screens("loop { pause(" + expr + ") }", draws);
    screens("state { n: packed }\nloop {\nn = random(1..9)\npause(int(n))\n}", draws);
    screens("halt(9 - digit_add(5, read(), 3))", {"-26,"}, {"2"});
    const auto digit = screens("state { x: packed = 9 - digit_at(random(234..234), 2) }\n"
                               "halt(x)", {"6,"});
    require(digit.setup_program &&
                std::ranges::count_if(digit.setup_program->steps, [](const auto& step) {
                  return step.opcode == 0x3b;
                }) == 1, "capturing a macro argument must keep exactly one setup draw");
    screens("halt(1 + 2 * (3 + grid_norm(read())))", {"13,"}, {"3"});
    screens("state {\nx: packed = random(3..3)\ny: packed = 9 - (7 - grid_norm(x))\n}\nhalt(y)",
            {"5,"});
    screens("halt(0E2)", {"0,"});
    screens("state {\na: packed = 000000009E0\nb: packed = random(1..1)\n}\npause(a)\nhalt(b)",
            {"9,", "1,"});
    screens("state {\na: packed = 01E99\nb: packed = random(1..1)\n}\npause(a)\nhalt(b)",
            {"1,        99", "1,"});
    screens("state {\na: packed = 0.99999999E0\nb: packed = 0.000000009E0\n"
            "c: packed = 0.12345678E-98\nd: packed = random(1..1)\n}\n"
            "pause(a)\npause(b)\npause(c)\nhalt(d)",
            {"9,9999999-01", "9,       -09", "1,2345678-99", "1,"});
    for (const auto& literal : std::vector<std::string>{
             "10E99", "0.1E-99", "1E100", "0." + std::string(99, '0') + "1",
             "1" + std::string(100, '0')}) {
      const auto bad = compile_source("program Order {\nhalt(" + literal + ")\n}", options);
      require(!bad.implemented && std::ranges::any_of(bad.diagnostics, [&](const auto& diag) {
        return diag.code == "parse-error" && diag.message.find(literal) != std::string::npos;
      }), "reject normalized exponent in " + literal);
    }

    const std::string select = "state { a: packed }\na = read()\nmatch a {\n";
    for (const std::string labels : {"1 => halt(1)\n0.99999999 => halt(2)",
                                     "0.99999999 => halt(2)\n1 => halt(1)"}) {
      const auto test = select + labels + "\notherwise => halt(3)\n}";
      screens(test, {"2,"}, {"99999999E-8"});
      screens(test, {"1,"}, {"1"});
      screens(test, {"3,"}, {"99999998E-8"});
    }
    const auto wide = select + "0..99999999 => halt(1)\notherwise => halt(0)\n}";
    screens(wide, {"0,"}, {"1E8"});
    screens(wide, {"1,"}, {"99999999"});

    const auto fixed = screens("state { x: packed = 1 }\nmatch x {\n"
                               "0.99999999 => halt(1)\n1 => halt(2)\notherwise => halt(3)\n}",
                               {"2,"});
    require(fixed.steps.size() == 2, "resolve an immutable selector before comparing labels");
    screens("state {\nx: packed = 1\nn: packed = 0\n}\nfn tick() {\nn++\nreturn n\n}\n"
            "match x {\ntick() => halt(n)\n1 => halt(2)\notherwise => halt(3)\n}", {"1,"});

    screens("halt(packed_digit(234, 2))", {"3,4      -01"});
    screens("state { center: packed = 0.3 }\nhalt(packed_score(234, 2, center))", {"1,6      -03"});
    screens("const K = packed_score(234, 2, 0.3)\nhalt(K)", {"1,6      -03"});
    screens("state {\nx: packed = random(234..234)\ny: packed = packed_score(x, 2, 0.3)\n}\nhalt(y)",
            {"1,6      -03"});

    const auto board = [](const std::string& bounds, int mark, const std::string& cell) {
      return "board f(" + bounds + ")\nstate { m: cells(f) = 0 }\nm += " +
             std::to_string(mark) + "\nhalt(neighbor_count(m, " + cell + "))";
    };
    screens(board("0..1, 0..1", 0, "0"), {"0,"});
    screens(board("1..2, 1..2", 12, "11"), {"1,"});
    screens(board("0..0, 0..5", 1, "0"), {"1,"});
    screens(board("0..5, 0..0", 1, "0"), {"1,"});
    const auto dynamic = [](const std::string& bounds, int mark) {
      return "board f(" + bounds + ")\nstate {\nm: cells(f) = 0\nx: coord(f)\n}\nm += " +
             std::to_string(mark) + "\nx = read()\nhalt(neighbor_count(m, x))";
    };
    screens(dynamic("0..1, 0..1", 0), {"0,"}, {"0"});
    screens(dynamic("0..1, 0..1", 0), {"1,"}, {"11"});
    screens(dynamic("1..2, 1..2", 12), {"1,"}, {"11"});
    screens(dynamic("0..9, 0..1", 9), {"0,"}, {"10"});
    screens(dynamic("0..0, 0..5", 1), {"1,"}, {"0"});

    const std::string ask = "fn ask() { pause(42) }\nask()\n";
    screens(ask + "if read() > 2 { halt(1) }\nhalt(0)", {"1,"}, {"3"});
    screens(ask + "halt(!read())", {"0,"}, {"3"});
    screens(ask + "halt(!read())", {"1,"}, {"0"});
    screens("if (read() == 3) + read() { halt(1) }\nhalt(0)", {"1,"}, {"3", "0"});
    screens("state { b: counter 0..99 }\nb = read()\nhalt(1, digit_set(b, 1, 0))",
            {"140,"}, {"42"});
  }
}

void emulator_initial_values_and_alignment() {
  for (const bool no_search : {false, true}) {
    CompileOptions options;
    options.strict = true;
    options.disable_candidate_search = no_search;
    const auto compile = [&](const std::string& body) {
      return compile_source("program Startup {\n" + body + "\n}", options);
    };
    const auto screens = startup_screens(options);
    screens("loop { pause(int(random(1..9))) }", {"4,", "6,", "9,", "1,", "8,", "9,", "4,"});
    const auto singleton = screens("halt(9 - (3 == random(3..3)))", {"8,"});
    require(singleton.steps.size() == 3 && singleton.steps[0].opcode == 0x3b &&
                singleton.steps[1].opcode == 8 && singleton.steps[2].opcode == 0x50,
            "fold the singleton result but retain its draw");
    // The following draw depends on Y as well as the number of draws.
    screens("pause(9 - (3 == random(3..3)))\nhalt(random(1..9))", {"8,", "1,"});
    screens("pause(random(3..3))\nhalt(random(1..9))", {"3,", "8,"});
    screens("if 0 && random(3..3) { halt(4) }\nhalt(random(1..9))", {"4,"});
    screens("state { x: packed = 9 - (3 == random(3..3)) }\nhalt(x)", {"8,"});
    screens("if read() + 2 * read() > 3 { halt(1) }\nhalt(0)", {"1,"}, {"2", "1"});
    screens("state { a: counter[1..2] 0..9 = 9 }\na[1]++\nhalt(a[1] % 10)", {"0,"});
    screens("halt(3 - digit_set(read(), read(), read()))", {"-271,"}, {"234", "2", "7"});
    screens("state {\nx: packed = 9.9999995\ny: packed = 10\n}\n"
            "pause(max(x, y))\nhalt(min(x, y))", {"10,", "9,9999995"});
    screens("state { x: packed = 0.99999999 }\nmatch x {\n0..1 => halt(1)\n"
            "0.99999999 => halt(2)\notherwise => halt(3)\n}", {"2,"});
    screens("state { x: packed }\nx = read()\nmatch x {\n0..1 => halt(1)\n"
            "0.99999999 => halt(2)\notherwise => halt(3)\n}", {"2,"}, {"99999999E-8"});
    for (const std::string expr : {"b * max(3, a)", "min(a, 3) + 1"}) {
      const auto fixed = screens("state {\na: packed = -4\nb: packed = -1\n}\nhalt(" + expr + ")",
                                 {"-3,"});
      require(fixed.steps.size() == 2, "fold the complete constant expression " + expr);
    }
    const auto decimal_inputs = "state {\nx: packed\ny: packed\n}\nx = read()\ny = read()\n"
                                "pause(max(x,y))\nhalt(min(x,y))";
    screens(decimal_inputs, {"10,", "9,9999995"}, {"9.9999995", "10"});
    screens(decimal_inputs, {"4,", "0,"}, {"0", "4"});
    screens("const Q = !(1 / 3)\nhalt(Q)", {"0,"});
    screens("const Q = (1 / 3) || 0\nhalt(Q)", {"1,"});
    screens("const Q = (1 / 3) && 0\nhalt(Q)", {"0,"});
    screens("state {\nx: packed = random(3..3)\ny: packed = 100 - (x > 1 && x < 5)\n}\nhalt(y)",
            {"99,"});
    screens("state { x: packed = (-1E-8) ^ 1 }\nhalt(x)", {"-1,       -08"});
    screens("state {\nx: packed = 999999990.0\ny: packed = random(1..1)\n}\npause(x)\nhalt(y)",
            {"9,9999999 08", "1,"});
    for (const std::string exp : {"-100", "100", "-99999999999999999"})
      require(!compile("state { x: packed = 1E" + exp + " }\nhalt(x + 1)").implemented,
              "reject an unenterable exponent " + exp);
    screens("halt(1E21)", {"1,        21"});
    screens("state { x: packed = 1E+21 }\nhalt(x)", {"1,        21"});
    screens("state { x: packed = inv(-1.2E-10) }\nhalt(x)", {"-8,3333333 09"});
    screens("state {\na: packed[1..2] = [random(1..9), 0]\ny: packed = random(1..9)\n}\n"
            "pause(a[1])\nhalt(y)", {"4,", "6,"});
    const auto raw = [](const std::string& takes, const std::string& code) {
      return "raw {\ntakes " + takes + "\nreturns X -> a\nclobbers X, Y, Z, T, X1\ncode {\n" +
             code + "\n}\n}\n";
    };
    const std::string raw_fields = "state {\nn: packed = 7\na: packed\n}\n";
    screens(raw_fields + raw("Y = n, X = n", "-") + "halt(a)", {"0,"});
    require(screens(raw_fields + raw("Z = n, Y = n, X = 2", "-\n*") + "halt(a)",
                    {"35,"}).steps.size() <= 6, "preserve a repeated input before a raw literal");
    const std::string four_inputs = "T = 1, Z = 2, Y = 3, X = n - 3";
    const auto four = screens(raw_fields + raw(four_inputs, "+\n+\n+") + "halt(a)", {"10,"});
    require(four.steps.size() <= 12, "load four raw slots without a spill");
    screens(raw_fields + raw(four_inputs, "/\n+\n-") + "halt(a)", {"-1,75"});
    screens(raw_fields + raw("X = n", "БП done\n9\ndone:\n0D\n1") + "pause(a)\n" +
                raw("X = n", "БП done\n9\ndone:\n0D\n2") + "halt(a)", {"1,", "2,"});
    screens(raw_fields + raw("X = n", "F x^{2}") + "halt(a)", {"49,"});
    const std::string digits = "state {\ni: counter 1..9\nj: counter 0..9\n}\ni = read()\nj = read()\n";
    require(screens(digits + "halt(digit_set(i, 1, j))", {"2,"}, {"3", "2"}).steps.size() <= 3,
            "a one-digit replacement keeps both input stops and returns the second input");
    require(screens(digits + "halt(digit_set(i * 10 + j, 2, j))", {"22,"}, {"5", "2"})
                .steps.size() <= 5, "replace the tens digit without dropping either input");
    screens("state {\ni: counter 0..10\nj: counter 1..9\n}\ni = read()\nj = read()\n"
            "halt(digit_set(i * 10 + j, 2, j))", {"122,"}, {"10", "2"});
    require(screens(digits + "halt(max(i, j) * min(j, i))", {"10,"}, {"5", "2"})
                .steps.size() <= 6, "pair opposite extrema of stable digits");
    require(screens(digits + "halt(max(i, j) + min(i, j))", {"5,"}, {"3", "2"}).steps.size() <= 6,
            "a pair of extrema of stable digits adds up to their sum");
    screens("state { i: counter 0..9 = 9 }\ni++\npause(i)\npause(i > 9)\n"
            "pause(min(i, 9))\nif i > 9 { halt(1) }\nhalt(0)", {"10,", "1,", "9,", "1,"});
    screens("state { i: counter 0..9 = 9 }\ni++\npause(i % 10)\nhalt(i % 10 == 0)", {"0,", "1,"});
    screens("state { i: counter 0..9 = 9 }\ni++\ni %= 10\nhalt(i)", {"0,"});
    screens("state { i: counter 0..9 = 9 }\nfn inc() { i++ }\ninc()\nhalt((i + 1) % 11)",
            {"0,"});
    for (const std::string writes : {"i = 7", "i = random(1..9)", "i++\ni = 7"}) {
      const auto prefix = "state { i: counter 0..9 = 9 }\n" + writes + "\n";
      const auto size = [&](const std::string& expr) {
        const auto result = compile(prefix + "halt(" + expr + ")");
        require(result.implemented && !result.steps.empty(), "compile " + expr);
        return result.steps.size();
      };
      require(size("10 - (10 - i)") == size("i"), "recover assigned bounds for cancellation");
      require(size("sum(i, 12, 12)") == size("i + 24"), "recover assigned bounds for sum");
    }
    screens("state { i: counter 0..9 = 0 }\nfn dec() { i-- }\ndec()\n"
            "pause(abs(i))\nhalt(max(i, 0))", {"1,", "0,"});
    screens("state { i: counter 0..9 = 1 }\ni += 0.5\nhalt(frac(i))", {"5,       -01"});
    screens("state { i: counter 1..9 = 1 }\ni--\nhalt(max(i, 1))", {"1,"});
    screens("state { i: counter 1..9 = 9 }\ni += 4\nhalt(min(max(i, 1), 9))", {"9,"});
    screens("state { i: counter 1..9 = 1 }\ni = i - 1\nhalt(max(i, 9))", {"9,"});
    screens("state {\ni: counter 1..9 = 1\nj: counter 1..9 = 2\n}\n"
            "i--\nj = i\nhalt(max(j, 1))", {"1,"});
    const std::string effect = "state { n: packed = 2 }\nfn tick() {\nn++\nreturn n\n}\n";
    const auto flag = screens(effect + "pause(n && tick())\nhalt(n)", {"1,", "3,"});
    for (const std::string expr : {"abs(n && tick())", "max(0, n && tick())"}) {
      const auto wrapped = screens(effect + "pause(" + expr + ")\nhalt(n)", {"1,", "3,"});
      require(wrapped.steps.size() <= flag.steps.size(), "keep the temporary flag range in " + expr);
    }
    screens("state { x: packed = 9.9999999 }\npause(x == 10)\npause(9.9999999 == 10)\n"
            "pause(x - 10)\nhalt(9.9999999 - 10)", {"1,", "1,", "0,", "0,"});
    screens("const C = 9.9999995 - 10\npause(C)\npause(10 - 9.9999995)\n"
            "pause(-9.9999995 + 10)\nhalt(9.9999995 + -10)",
            {"0,", "1,       -06", "1,       -06", "0,"});
    screens("if 9.9999999 == 10 { halt(1) }\nhalt(0)", {"1,"});
    const std::string edge = "state { x: packed = 9.9999995 }\n";
    screens(edge + "pause(10 > x)\nif 10 > x { halt(1) }\nhalt(0)", {"1,", "1,"});
    screens(edge + "pause(10 <= x)\nif 10 <= x { halt(1) }\nhalt(0)", {"0,", "0,"});
    const auto fixed = screens(edge + "halt(10 > x)", {"1,"});
    require(fixed.steps.size() == compile("halt(1)").steps.size(),
            "a fixed comparison folds in its original operand order");
    screens(edge + "if x == 10 { halt(1) }\nhalt(0)", {"1,"});
    screens("if read() > 3 { halt(1) }\nhalt(0)", {"1,"}, {"5"});
    screens("if read() + 2 > 3 { halt(1) }\nhalt(0)", {"1,"}, {"2"});
    screens("if read() * 2 <= 3 { halt(1) }\nhalt(0)", {"0,"}, {"2"});
    screens("state { x: packed }\nx = read()\nif x <= 3 { halt(1) }\nhalt(0)", {"0,"}, {"5"});
    screens("if read() < read() { halt(1) }\nhalt(0)", {"1,"}, {"3", "5"});
    screens("if 10 > read() { halt(1) }\nhalt(0)", {"1,"}, {"9.9999995"});
    screens("if 10 == read() { halt(1) }\nhalt(0)", {"0,"}, {"9.9999995"});
    screens("if read() > read() { halt(1) }\nhalt(0)", {"1,"}, {"10", "9.9999995"});
    screens("halt(read() == read())", {"1,"}, {"9.9999995", "10"});
    const auto reused = screens(
        "state {\nb: packed = -1\nn: packed = 5\n}\nfn tick() {\nn++\nreturn n\n}\n"
        "fn last(x, y) { return y }\npause(last(tick(), b) || b)\nhalt(n)", {"1,", "6,"});
    require(reused.steps.size() <= 16, "reuse the result in X before testing a fixed field");
    for (const std::string body : {"pause(4)\nhalt(4)", "pause(2 + 2)\nhalt(4)",
                                   "state { x: packed = 4 }\npause(x)\nhalt(4)"}) {
      const auto result = screens(body, {"4,", "4,"});
      require(std::ranges::count(result.steps, 0x50, &ResolvedStep::opcode) == 2,
              "both stops must occur before the PC wraps");
    }
    screens("pause(0.12345678)\nhalt(0.00000001)", {"1,2345678-01", "1,       -08"});
    const auto direct = screens("state {\nx: packed = 1234\ny: packed = x + 1\n"
                                "z: packed = digit_at(y, 1)\n}\nhalt(z)", {"5,"});
    require(direct.steps.size() == 2, "known startup values need no main arithmetic");
    const auto draw = screens("state {\nx: packed = random(3..3)\ny: packed = x + 1\n"
                              "z: packed = sum(y, 1)\n}\nhalt(z)", {"5,"});
    require(draw.setup_program &&
                std::ranges::count(draw.setup_program->steps, 0x3b, &ResolvedStep::opcode) == 1,
            "a dependency chain consumes just one draw");
    screens("state {\nx: packed = random(34..34)\ny: packed = digit_at(x, 1)\n"
            "z: packed = x % 10\n}\npause(y)\nhalt(z)", {"4,", "4,"});
    screens("state {\nx: packed = 7\ny: packed = x\n}\nx = 3\nhalt(x + y)", {"10,"});
    for (const auto& [expr, value] : std::map<std::string, std::string>{
             {"digit_at(random(23..23), 1)", "3,"}, {"digit_set(random(23..23), 1, 4)", "24,"},
             {"eq_any(random(3..3), 2, 3)", "0,"}, {"near_any(random(3..3), 1, 2, 7)", "0,"}}) {
      const auto result = screens("state { x: packed = " + expr + " }\nhalt(x)", {value});
      require(result.setup_program &&
                  std::ranges::count(result.setup_program->steps, 0x3b, &ResolvedStep::opcode) == 1,
              "draw once in " + expr);
    }
    screens("state {\na: packed[1..3] = [2,3,4]\ny: packed = a[1+1]\n}\nhalt(y)", {"3,"});
    screens("state {\na: packed[1..3] = [2,random(3..3),4]\ny: packed = a[2] + 1\n}\n"
            "a[2] = 7\npause(y)\nhalt(a[2])", {"4,", "7,"});
    screens("state {\na: packed[1..3] = 8\ny: packed = a[2]\n}\nhalt(y)", {"8,"});
    screens("state {\na_2: packed = 2\na: packed[1..3] = [1,random(3..3),2]\n"
            "y: packed = a[2] + a_2\n}\nhalt(y)", {"5,"});
    screens("state {\na: packed[-2..1] = [1,random(3..3),2,1]\n"
            "y: packed = a[-1] + 1\n}\nhalt(y)", {"4,"});
    screens("state {\ng: group(1..2) {\na: packed = [1, random(3..3)]\nb: packed = 2\n}\n"
            "y: packed = g[2].a + g[1].b\n}\nhalt(y)", {"5,"});
    const auto nested = screens(
        "state { x: packed = digit_at(digit_set(random(23..23), 1, random(4..4)), 1) }\n"
        "halt(x)", {"4,"});
    require(nested.setup_program &&
                std::ranges::count(nested.setup_program->steps, 0x3b, &ResolvedStep::opcode) == 2,
            "nested macros evaluate both draws exactly once");
    for (const std::string fields : {"x: packed = x", "x: packed = y\ny: packed = 1",
                                     "x: packed = a[1]\na: packed[1..2] = 1",
                                     "a: packed[1..2]\nx: packed = a[2]",
                                     "a: packed[1..2] = 0\nx: packed = a[3]",
                                     "a: packed[1..2] = 0\nx: packed = a[random(1..2)]",
                                     "x: packed\ny: packed = x", "x: packed = 9\ny: flag = x"})
      require(!compile("state {\n" + fields + "\n}\nhalt(0)").implemented,
              "reject invalid initializer " + fields);
    require(!compile("state { a: packed[0..1] = 0 }\nhalt(a[SUM(99999999,2)])").implemented,
            "case cannot bypass static index checks");
  }
}

void emulator_repeated_literals() {
  for (const bool no_search : {false, true}) {
    CompileOptions options;
    options.strict = true;
    options.disable_candidate_search = no_search;
    const auto test = [&](const std::string& type, const std::string& expr) {
      auto result = compile_source("program Repeat {\nconst K = 1234\nstate { i: " + type +
                                       " }\nhalt(" + expr + ")\n}", options);
      require(result.implemented && result.diagnostics.empty(), "compile " + expr);
      return result;
    };
    for (const auto& [expr, expected] : std::map<std::string, int>{
             {"10 - (10 - i)", 1}, {"12 + (12 + i)", 25}, {"K == K - i", 0},
             {"K != K - i", 1}, {"K - K / i", 0}, {"digit_set(1234,i,7)", 1237},
             {"K * (K - i)", 1521522}, {"K - int(K / i)", 0}, {"K - abs(K - i)", 1},
             {"sum(K, K, i)", 2469}}) {
      const auto fixed = test("packed = 1", expr);
      require(fixed.steps.size() == 2, "constant result plus stop for " + expr);
      check_display(fixed, {}, expected, expr);
      // Exercise the stack path independently of compile-time folding.
      check_display(test("packed", expr), {{"i", 1}}, expected, "dynamic " + expr);
    }
    const auto cancel = test("counter 0..9", "10 - (10 - i)");
    require(cancel.steps.size() == 2, "exact cancellation should cost a single recall");
    check_display(cancel, {{"i", 8}}, 8, "exact cancellation");
    const auto sum = test("counter 0..9", "12 + (12 + i)");
    require(sum.steps.size() == 4, "combine both exact offsets into one addition");
    check_display(sum, {{"i", 8}}, 32, "exact offsets");
    for (const std::string expr : {"sum(i, 12, 12)", "sum(12, i, 12)", "sum(12, 12, i)"}) {
      const auto added = test("counter 0..9", expr);
      require(added.steps.size() <= sum.steps.size(), "combine exact offsets in " + expr);
      check_display(added, {{"i", 8}}, 32, expr);
    }
    check_display_text(test("packed", "sum(i, 12, 12)"), {{"i", 99999991}}, "1,0000001 08",
                       "sum must retain both rounding points without exact integer bounds");
    check_display(test("packed = 1E-10", "10 - (10 - i)"), {}, 0, "inner subtraction rounds");
    check_display(test("packed = 1E-10", "K == K - i"), {}, 1, "rounded equality");
    check_display_text(test("packed", "12 + (12 + i)"), {{"i", 99999991}}, "1,0000001 08",
                       "regrouping the offsets would give 100000020");
  }
}

void emulator_input_operands_and_stops() {
  for (const bool no_search : {false, true}) {
    CompileOptions options;
    options.strict = true;
    options.disable_candidate_search = no_search;
    const auto check = [&](const std::string& body, std::initializer_list<int> inputs,
                           std::initializer_list<int> screens, bool clear = true) {
      const auto result = compile_source("program Inputs {\n" + body + "\n}", options);
      require(result.implemented && result.diagnostics.empty(), "compile " + body);
      emulator::MK61 calc;
      if (result.setup_program)
        run_listing(calc, result.setup_program->steps, body + " setup");
      else
        for (const auto& preload : result.preloads)
          calc.set_register(preload.register_name, preload.value);
      run_listing(calc, result.steps, body);
      const auto resume = [&] {
        calc.press("С/П");
        require(calc.run_until_stable(2000, 6).stopped, "resume " + body);
      };
      for (const int input : inputs) {
        // input_number replays keystrokes. Change the sign after entering
        // the digits, just as the reference interpreter does.
        auto keys = std::to_string(input);
        if (input < 0)
          std::rotate(keys.begin(), keys.begin() + 1, keys.end());
        calc.input_number(keys, clear);
        resume();
      }
      bool first = true;
      for (const int expected : screens) {
        if (!first)
          resume();
        first = false;
        require(calc.display_text() == std::to_string(expected) + ",",
                body + " expected " + std::to_string(expected) + " got " + calc.display_text());
      }
      return result;
    };
    for (const bool clear : {false, true}) {
      check("halt(read() - read())", {3, 2}, {1}, clear);
      check("halt(READ() - ReAd())", {3, 2}, {1}, clear);
      check("state { a: packed = 5 }\na += read()\nhalt(a)", {3}, {8}, clear);
    }
    check("halt(10 + read())", {3}, {13});
    check("state { n: counter 0..8 }\nn = read()\npause(n + 1, n + 1)\nhalt(n + 1, (n + 1):02)",
          {1}, {22, 202});
    check("state { n: counter -9..9 }\nn = read()\nhalt(1, digit_add(n, 2, 1))",
          {-7}, {103});
    check("state { n: counter 0..99 }\nn = read()\npause(1, 2 * n - n)\nhalt(1, sum(n, n, -n))",
          {2}, {102, 102});
    check("state { x: packed = 0 }\nfn pair(u, v) { return 10 * u + v }\n"
          "pause(7)\nhalt(pair(!x, read()))", {3}, {13});
    check("fn power(t) { return 2 }\nhalt(read() ^ power(1))", {-2}, {4});
    check("state { x: packed }\nx = bit_set(8.02, 7)\nloop { break }\n"
          "if 0 { x = 0 }\nhalt(x == 8.1)", {}, {0});
    check("state {\na: packed[0..1] = [1, 2]\nk: packed = 2\n}\n"
          "k = read()\na[k] = 9\nhalt(a[1])", {1}, {9});
    check("state { n: packed = 1 }\nfn inc() {\nn++\nreturn n\n}\n"
          "fn pick(t) {\nif t { return inc() }\nreturn n\n}\nhalt(pick(read()))", {1}, {2});
    check("state { x: packed = 2 }\npause(42)\nhalt(x + !read())", {0}, {3});
    check("state { x: packed = 0 }\nfn id(n) { return n }\npause(7)\nhalt(id(!x) + read())",
          {3}, {4});
    check("state { x: packed = 0 }\nfn fill() { x = bit_set(8.02, 7) }\n"
          "fn equal(p, q) { return p == q }\nif read() { fill() } else { halt(3) }\n"
          "halt(equal(x, 8.1))", {1}, {0});
    check("state { x: packed = 0 }\nfn fill(m) { x = m }\n"
          "fn compare() { return x == 8.1 }\nfill(bit_set(8.02, 7))\nhalt(compare())",
          {}, {0});
    check("state { x: packed = 0 }\nfn finish() { halt(3) }\n"
          "if read() { x = bit_set(8.02, 7) } else { finish() }\nhalt(x == 8.1)", {1}, {0});
    check("state { x: packed = 0 }\nloop {\nx = bit_set(8.02, 7)\nbreak\n}\nhalt(x == 8.1)",
          {}, {0});
    check("state { x: packed }\npause(3)\nx = !1\nx += 0\npause(x)\nhalt(x)", {}, {3, 0, 0});
    check("state {\nx: packed = 1\ny: packed\n}\ny = read()\nx += y\nx -= 0\npause(x)\nhalt(x)",
          {3}, {4, 4});
    check("state { x: packed }\nfn ask() { return read() }\nx = read()\n"
          "if x { pause(1) } else { pause(2) }\nhalt(ask())", {0, 3}, {3});
    check("state {\na: packed\nn: packed\n}\nfn roll() { return random(1..9) }\n"
          "loop {\na = roll()\nn = a\npause(int(n / 2))\n}", {}, {2, 3, 4, 0, 4, 4, 2, 3});
    check("fn ABS(v) { return 7 }\nhalt(ABS(-3) + abs(-2))", {}, {9});
    check("fn f(v) { return v * v }\nhalt(f(READ()) + f(read()))", {3, 4}, {25});
    check("halt(read() == read())", {3, 3}, {1});
    check("if 1234 == 1234 - read() { halt(7) }\nhalt(0)", {0}, {7});
    check("state { i: counter 0..9 }\ni = read()\nif 1234 - i == 1234 { halt(7) }\nhalt(0)",
          {0}, {7});
    check("state { f: flag }\nf = sum(read(),1)\nhalt(f)", {0}, {1});
    check("halt(read() && read())", {0}, {0});
    check("halt(read() && read())", {1, 2}, {1});
    check("halt(9 + (read() && read()))", {0}, {9});
    check("fn ask() { return read() }\nhalt(ask() - ask())", {3, 2}, {1});
    check("state { a: packed[0..1] = [8, 9] }\na[read()] += read()\nhalt(a[1])", {1, 2}, {11});
    check("state { i: packed = 1 }\nwhile read() > 0 { i++ }\nhalt(i)", {2, 0}, {2});
    check("fn sub(x) { return 9 - x }\nhalt(sub(read()))", {3}, {6});
    for (const std::string expr : {"eq_any(read(),1,2)", "near_any(read(),0,1,2)",
                                   "digit_set(read(),1,0)"}) {
      const auto input = check("halt(" + expr + ")", {2}, {0});
      require(std::ranges::count(input.steps, 0x50, &ResolvedStep::opcode) == 2,
              "one input and one stop for " + expr);
    }
    check("halt(digit_set(1234,read(),7))", {2}, {1274});
    check("halt(digit_set(read(),read(),read()))", {1234, 2, 7}, {1274});
    for (const std::string expr : {"DIGIT_SET(RaNdOm(1..9),1,0)", "EQ_ANY(RANDOM(1..2),1,2)",
                                   "digit_set(random(1..9),1,0)", "eq_any(random(1..2),1,2)",
                                   "near_any(random(1..2),0,1,2)"}) {
      const auto draw = check("halt(" + expr + ")", {}, {0});
      require(std::ranges::count(draw.steps, 0x3b, &ResolvedStep::opcode) == 1,
              "one random draw for " + expr);
    }
    for (const std::string write : {"x = 7", "x += 7", "fn set() { x = 7 }\nset()"})
      check("state { x: packed = 0 }\n" + write + "\npause(x)\nhalt(0)", {}, {7, 0});
    check("state { x: packed = 0 }\nx = read()\npause(x)\nhalt(0)", {7}, {7, 0});
    check("state { n: packed = 0 }\nfn tick() {\nn++\nreturn n\n}\n"
          "pause(tick())\nhalt(tick())", {}, {1, 2});
  }
}

void emulator_scalar_returns_and_numeric_labels() {
  for (const bool no_search : {false, true}) {
    CompileOptions options;
    options.strict = true;
    options.disable_candidate_search = no_search;
    const auto check = [&](const std::string& body, int expected) {
      const auto result = compile_source("program Probe {\n" + body + "\n}", options);
      require(result.implemented && result.diagnostics.empty(), "compile " + body);
      require(std::ranges::any_of(result.steps, [](const auto& step) { return step.opcode == 0x50; }),
              "incomplete listing for " + body);
      check_display(result, {}, expected, body);
      return result;
    };
    for (const bool keep_calls : {false, true}) {
      options.disable_interprocedural_opts = keep_calls;
      check("fn f(x) { return x > 4 }\nhalt(f(2))", 0);
      check("fn f(x) { return x == 4 }\nhalt(f(4))", 1);
      check("fn f(x) { return x % 3 }\nhalt(f(7))", 1);
      check("fn f(x) { return (x < 4) + 1 }\nhalt(f(2))", 2);
    }
    options.disable_interprocedural_opts = false;
    const auto inlined = check("fn f(x) { return (x + 7) % 4 }\nhalt(f(2))", 1);
    require(!inlined.registers.contains("x") &&
                std::ranges::any_of(inlined.optimizations, [](const auto& opt) {
                  return opt.name == "scalar-return-inline";
                }), "substitute a single-use formula before allocating parameter storage");
    check("state { n: packed = 0 }\nfn tick() {\nn++\nreturn n\n}\n"
          "fn f(x) { return x + 7 }\nhalt(f(tick()) + n)", 9);
    check("fn id(x) { return x }\nfn f(y) { return y + 7 }\nhalt(id(f(1)))", 8);
    for (const auto& [expr, cells] : std::map<std::string, std::size_t>{
             {"v", 4}, {"-v", 6}, {"abs(v)", 6}, {"sqr(v)", 6}, {"v + 1", 8},
             {"v ^ 2", 6}, {"v ** 2", 6}, {"pow(v, 2)", 6}, {"v * v", 6}}) {
      const auto result = compile_source("program Tiny {\nstate {\na: packed\nb: packed\n}\n"
                                         "fn f(v) { return " + expr + " }\npause(f(a))\nhalt(f(b))\n}",
                                         options);
      require(result.implemented && result.steps.size() <= cells && !result.registers.contains("v"),
              "multiple calls should cost no more than the direct formula " + expr);
    }
    std::string fields, total;
    for (int i = 0; i < 15; ++i) {
      const auto name = "n" + std::to_string(i);
      fields += name + ": packed\n";
      if (i >= 2)
        total += (i == 2 ? "" : " + ") + name;
    }
    const auto full = compile_source("program Full {\nstate {\n" + fields +
                                     "}\nfn f(v) { return v }\npause(f(n0))\npause(f(n1))\nhalt(" +
                                     total + ")\n}", options);
    require(full.implemented && !full.registers.contains("v") && full.steps.size() <= 30U,
            "an identity helper must still fit with all 15 registers live");
    const auto dispatch = [&](const std::string& x, const std::string& first,
                              const std::string& second, int expected) {
      check("state { x: packed = " + x + " }\nmatch x {\n" + first + " => halt(7)\n" +
                second + " => halt(6)\notherwise => halt(3)\n}", expected);
    };
    dispatch("0", "-1E8", "1", 3);
    dispatch("0", "1E-13", "1", 3);
    dispatch("1E-13", "1E-13", "1", 7);
    dispatch("1E-10", "10", "2E-10", 3);
    dispatch("0.1", "1E8", "0.2", 3);
    dispatch("1", "-1E8", "1", 6);
    check("state { n: packed = 0 }\nfn tick() {\nn++\nreturn n\n}\n"
          "match tick() {\n-1E8 => halt(7)\n1 => halt(n)\notherwise => halt(3)\n}", 1);
  }
}

} // namespace mkpro::tests
