#include "mkpro/core/flow_sensitive_call_domains.hpp"
#include "mkpro/core/parser.hpp"

#include "control_flow_test_support.hpp"

namespace mkpro::tests {
using control_flow::check_display;
using control_flow::compile_probe;

void parser_loop_control() {
  const auto ast = parse_program(R"mkpro(
program Ranges {
  for i in 1..n { total += i }
  for j in (n - 1)..0 step -2 {
    if j == 3 { continue }
    break
  }
}
)mkpro");
  const auto& statements = ast.v2->body;
  require(statements.size() == 4 && statements[0].target == "i" && statements[0].expr == "1",
          "range initialization must precede the loop");
  const auto& simple = statements[1];
  require(simple.kind == "v2_while" && simple.predicate->op == "<=" &&
              simple.predicate->right == "n" && simple.body.back().op == "+=" &&
              simple.body.back().expr == "1",
          "an ordinary for must use the existing counted-while optimizations");
  const auto& controlled = statements[3];
  require(controlled.kind == "v2_control_loop" && controlled.body.at(0).predicate->op == ">=" &&
              controlled.then_body.at(0).then_body.at(0).kind == "v2_continue" &&
              controlled.then_body.at(1).kind == "v2_break" &&
              controlled.else_body.at(0).op == "-=" && controlled.else_body.at(0).expr == "2",
          "continue needs a separate descending step");
  for (const std::string bad :
       {"break", "if x { continue }", "match x { 1 => break }", "fn bad() { continue }",
        "for i in 1..3 step 0 { }", "for i in 1..3 step -00 { }", "for i in 1..3 step 0.5 { }",
        "for i in 1..3 step n { }", "for i in 1.. { }", "for i = 1..2 { }", "for a[1] in 1..2 { }",
        "loop { break() }", "loop { continue(2) }"}) {
    try {
      (void)parse_program("program Bad {\n " + bad + "\n}");
    } catch (const ParseError& e) {
      require(e.line() == 2, "loop diagnostic must refer to the source line");
      continue;
    }
    throw std::runtime_error("invalid loop accepted: " + bad);
  }
}

void emulator_for_ranges() {
  const auto range = compile_probe(R"mkpro(
program Sum {
  state {
    low: packed
    high: packed
    total: packed = 0
  }
  for i in low..high { total += i }
  halt(total)
}
)mkpro");
  check_display(range, {{"low", 1}, {"high", 4}}, 10, "both endpoints are included");
  check_display(range, {{"low", 3}, {"high", 3}}, 3, "one iteration");
  check_display(range, {{"low", 4}, {"high", 2}}, 0, "empty ascending range");
  check_display(range, {{"low", -2}, {"high", 3}}, 3, "range crossing zero");

  const auto exit_value = compile_probe(R"mkpro(
program CountDown {
  state {
    total: packed = 0
    i: counter 0..5
  }
  for i in 5..1 step -1 { total += i }
  halt(total * 10 + i)
}
)mkpro");
  check_display(exit_value, {}, 150, "a completed countdown leaves 0 even after F L");

  const auto changed_counter = compile_probe(R"mkpro(
program Mutable {
  state {
    total: packed = 0
    i: packed
  }
  for i in 6..1 step -1 {
    total += i
    i--
  }
  halt(total * 10 + i)
}
)mkpro");
  check_display(changed_counter, {}, 120, "step acts on the counter as left by the body");

  const auto down = compile_probe(R"mkpro(
program Down {
  state { total: packed = 0 }
  for i in 6..1 step -2 {
    if i == 4 { continue }
    total = total * 10 + i
  }
  halt(total)
}
)mkpro");
  check_display(down, {}, 62, "descending non-unit step and continue");

  const auto stride = compile_probe(R"mkpro(
program Stride {
  state { total: packed = 0 }
  for n in 1..8 step 2 {
    if n == 3 { continue }
    if n >= 7 { break }
    total += n
  }
  halt(total * 10 + n)
}
)mkpro");
  require(stride.registers.size() == 2, "loop transfers must not allocate a flag");
  check_display(stride, {}, 67, "break must leave the counter at the current value");

  const auto bound = compile_probe(R"mkpro(
program Limit {
  state { calls: packed = 0 }
  fn limit() {
    calls++
    return 3
  }
  for i in 1..limit() {
    if i == 2 { continue }
  }
  halt(calls)
}
)mkpro");
  check_display(bound, {}, 4, "continue must return to the bound evaluation after one step");

  const auto endpoints = compile_probe(R"mkpro(
program Endpoints {
  state {
    calls: packed = 0
    i: packed
  }
  fn first() {
    calls += 10
    return 2
  }
  fn last() {
    calls++
    return 6
  }
  for i in first()..last() step +2 { }
  halt(calls * 10 + i)
}
)mkpro");
  check_display(endpoints, {}, 148, "evaluate first once and last at each test including exit");
}

void emulator_loop_transfers() {
  const auto guarded = compile_probe(R"mkpro(
program Guarded {
  state {
    i: packed
    total: packed = 0
  }
  for i in 1..5 {
    unless i == 2 || i == 4 { continue }
    total += i
  }
  halt(total)
}
)mkpro");
  check_display(guarded, {}, 6, "a negated short-circuit condition may branch to a step");

  const auto nested = compile_probe(R"mkpro(
program Nested {
  state { total: packed = 0 }
  for x in 1..4 {
    if x == 2 { continue }
    for y in 1..3 {
      if y == 2 { break }
      total += x
    }
    if x == 3 { break }
  }
  halt(total)
}
)mkpro");
  check_display(nested, {}, 4, "inner break and outer continue use their own targets");

  const auto choices = compile_probe(R"mkpro(
program Choices {
  state {
    n: packed = 0
    total: packed = 0
  }
  loop {
    n++
    match n {
      1, 3 => continue
      4 => { break }
      otherwise => total += n
    }
    total += 10
  }
  halt(total)
}
)mkpro");
  check_display(choices, {}, 12, "match arms transfer to the enclosing loop");

  const auto remaining = compile_probe(R"mkpro(
program Remaining {
  state { left: counter 0..99 = 3 }
  loop {
    left--
    if left <= 0 { break }
    continue
  }
  halt(left)
}
)mkpro");
  check_display(remaining, {}, 0, "a decrement tested in X must survive the next iteration");

  const auto hit = compile_probe(R"mkpro(
program Hits {
  ocean: board(0..9, 0..9)
  state {
    ships: cells(ocean)
    shot: coord(ocean) = 2
    hits: packed = 0
    i: packed
  }
  ships += shot
  for i in 1..2 {
    if shot in ships {
      ships -= shot
      hits++
      continue
    }
    break
  }
  halt(hits)
}
)mkpro");
  check_display(hit, {}, 1, "the next iteration must miss a cell removed before continue");

  const auto effects = compile_probe(R"mkpro(
program Effects {
  state {
    calls: packed = 0
    total: packed = 0
  }
  fn visit() {
    calls++
    return calls
  }
  while total < 10 && visit() <= 5 {
    if calls == 2 { continue }
    if calls == 4 { break }
    total += calls
  }
  halt(calls * 10 + total)
}
)mkpro");
  check_display(effects, {}, 44, "while rechecks calls on continue, skips them on break");

  const auto live = compile_probe(R"mkpro(
program Live {
  state {
    flag_in: flag
    value: packed
  }
  fn pick() {
    loop {
      value = 7
      if flag_in { break }
      value = 9
      break
    }
    return value
  }
  halt(pick())
}
)mkpro");
  check_display(live, {{"flag_in", 1}}, 7, "the store before the early break must stay live");
  check_display(live, {{"flag_in", 0}}, 9, "break inside a function reaches the following return");

  const auto search = compile_probe(R"mkpro(
program Find {
  state { i: packed }
  fn search() {
    for i in 1..5 {
      if i == 2 { continue }
      if i >= 2 { return i }
    }
    return -1
  }
  halt(search())
}
)mkpro");
  check_display(search, {}, 3, "return inside a loop exits the enclosing function");
}

void loop_transfer_call_domains() {
  const auto ast = parse_program(R"mkpro(
program Domains {
  state {
    x: packed = 1
    result: packed
  }
  fn save(n) { result = n }
  loop {
    x++
    if x < 4 { continue }
    break
  }
  save(x)
  halt(result)
}
)mkpro");
  const auto domain = core::prove_flow_sensitive_call_domains(*ast.v2, {"save"}).at("save");
  require(domain.valid && domain.domain.minimum == 4 && domain.domain.maximum == 4,
          "only break paths reach the code after loop");
}
} // namespace mkpro::tests
