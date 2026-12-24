#include "control_flow_test_support.hpp"
#include "mkpro/compiler.hpp"
#include "mkpro/core/bounded_updates.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/emulator/mk61.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace mkpro::tests {
namespace {

template <typename Result>
bool applied(const Result& program, const std::string& pass) {
  return std::any_of(program.optimizations.begin(), program.optimizations.end(),
                     [&](const auto& opt) { return opt.name == pass; });
}

auto compile_case(const std::string& source, bool defer = false) {
  CompileOptions options;
  options.analysis = true;
  options.budget = 999999;
  options.disable_candidate_search = true;
  options.defer_temporary_registers = defer;
  return compile_source(source, options);
}

// set_register writes a physical mantissa. A leading zero would consume
// the last of its eight positions for an eight-place fractional literal.
std::string preload_word(const std::string& text) {
  if (!text.starts_with("0.") || text.size() != 10 ||
      text.find_first_not_of("0123456789", 2) != std::string::npos)
    return text;
  const auto first = text.find_first_not_of('0', 2);
  if (first == std::string::npos)
    return "0";
  std::string digits = text.substr(first);
  if (digits.size() > 1)
    digits.insert(1, ".");
  return digits + "E-" + std::to_string(first - 1);
}

template <typename Result>
void expect_display(const Result& program, const std::string& mode, int expected) {
  emulator::MK61 calc({.angle_mode = mode});
  if (program.setup_program)
    control_flow::run_listing(calc, program.setup_program->steps, "bounded setup");
  else
    for (const auto& preload : program.preloads)
      calc.set_register(preload.register_name, preload_word(preload.value));
  control_flow::run_listing(calc, program.steps, "bounded result");
  const auto display = calc.display_text();
  require(display == std::to_string(expected) + ",",
          "bounded result " + display + ", expected " + std::to_string(expected));
}

std::string slide(int start, const std::string& amount) {
  return R"(program Shift {
  state {
    index: counter 2..5 = )" + std::to_string(start) + R"(
    offset: counter -2..2 = 0
    proposed: counter 0..6 = 0
  }
  loop {
    proposed = )" + amount + R"( + index
    if 4 < proposed { proposed = 4 }
    if proposed < 2 { proposed = 2 }
    offset = proposed - index
    halt(proposed * 10 + offset)
  }
})";
}

std::string threshold(const std::string& value, const std::string& limit) {
  return R"(program Threshold {
  state {
    bucket: counter 0..9 = 3
    shift: counter -1..1 = 0
    sample: packed = 0.125
  }
  loop {
    shift = sign(cos(100))
    bucket = 3 + shift
    sample = random(0, 3, sample)
    if shift == 0 {
      if bucket < 7 { decide()" + limit + R"() }
    } else { decide(0.625) }
    halt(9)
  }
  fn decide(cut) {
    if bucket < 3 || (bucket == 3 && )" + value + R"( < cut) { halt(7) }
  }
})";
}

} // namespace

void emulator_bounded_updates() {
  const auto compare = [](const std::string& value, const std::string& condition) {
    return compile_case(R"(program Compare {
  state { key: packed }
  loop {
    key = )" + value + R"(
    if )" + condition + R"( { halt(7) }
    halt(3)
  }
})", true);
  };
  const auto forward = compare("4 + sign(cos(100))", "key > 4");
  const auto swapped = compare("4 + sign(cos(100))", "4 >= key");
  require(applied(forward, "integer-successor-compare") &&
              applied(swapped, "integer-successor-compare"),
          "compare either orientation using the result still in X");
  for (const std::string mode : {"deg", "grad", "rad"}) {
    expect_display(forward, mode, mode == "rad" ? 7 : 3);
    expect_display(swapped, mode, mode == "rad" ? 3 : 7);
  }
  require(!applied(compare("4.5", "key > 4"), "integer-successor-compare") &&
              !applied(compare("sign(cos(100))", "key > 0"), "integer-successor-compare") &&
              !applied(compare("9 + sign(cos(100))", "key > 9"), "integer-successor-compare"),
          "fractions, signed zero and longer literals must not use a successor");
  expect_display(compare("4.5", "key > 4"), "grad", 7);

  const auto commit = [](const std::string& result) {
    return compile_case(R"(program Move {
  state {
    current: counter 2..4 = 3
    proposed: counter 1..5 = 3
    delta: counter -1..1 = 0
  }
  loop {
    proposed = current + sign(cos(100))
    if proposed < 2 { proposed = 2 }
    if proposed > 4 { proposed = 4 }
    delta = proposed - current
    current = proposed
    halt()" + result + R"()
  }
})", true);
  };
  const auto retired = commit("current * 10 + delta");
  require(applied(retired, "bounded-unit-step") && !retired.registers.contains("proposed"),
          "a dead proposal must release its register");
  expect_display(retired, "rad", 41);
  expect_display(retired, "deg", 19);
  const auto retained = commit("current * 10 + proposed + delta");
  expect_display(retained, "grad", 33);
  expect_display(retained, "rad", 45);
  expect_display(retained, "deg", 21);

  const auto offset = compile_case(threshold("0.375", "0.375"), true);
  require(applied(offset, "staged-threshold-offset"), "all literal cuts absorb the distance");
  expect_display(offset, "grad", 9);
  expect_display(offset, "rad", 9);
  expect_display(offset, "deg", 7);
  const auto below = compile_case(threshold("0.37499999", "0.375"), true);
  require(applied(below, "staged-threshold-offset"), "leave all eight residual digits untouched");
  expect_display(below, "grad", 7);
  const auto wide = compile_case(threshold("0.375", "0.37500001"), true);
  require(!applied(wide, "staged-threshold-offset"), "one unrepresentable cut blocks every shift");
  expect_display(wide, "grad", 7);
  auto reused = threshold("0.375", "0.375");
  const auto consumer = reused.find("halt(7)");
  reused.replace(consumer, 7, "halt(cut * 1000)");
  const auto live = compile_case(reused, true);
  require(!applied(live, "staged-threshold-offset"), "a second read needs the unshifted parameter");
  expect_display(live, "deg", 625);

  const auto staged = [](const std::string& otherwise) {
    return compile_case(R"(program Routes {
  state {
    direction: counter -1..1 = 0
  }
  loop {
    direction = sign(cos(100))
    if direction == 0 { emit_quota(0.75) }
    else { if direction < 0 { emit_quota(0.5) } }
    )" + otherwise + R"(
  }
  fn emit_quota(quota) { halt(quota * 100) }
})", true);
  };
  const auto both = staged("halt(9)");
  require(applied(both, "guarded-argument-staging") && applied(both, "staged-argument-elision"),
          "all callers prepare the private argument");
  expect_display(both, "grad", 75);
  expect_display(both, "deg", 50);
  expect_display(both, "rad", 9);
  const auto extra = staged("emit_quota(0.25)");
  require(applied(extra, "guarded-argument-staging") && !applied(extra, "staged-argument-elision"),
          "an ordinary caller still needs the original argument");
  expect_display(extra, "rad", 25);
  expect_display(extra, "grad", 75);
  expect_display(extra, "deg", 50);

  const auto accumulate = [](const std::string& value) {
    return compile_case(R"(program Scale {
  state {
    n: counter 0..2 = 1
    sum_value: counter 0..250 = 20
  }
  loop {
    n = 1 + sign(cos(100))
    sum_value += )" + value + R"(
    halt(sum_value + n)
  }
})", true);
  };
  const auto chain = accumulate("int(0.125 * pow10(1 + n))");
  require(applied(chain, "late-accumulator-load"), "literal siblings may commute");
  expect_display(chain, "deg", 21);
  expect_display(chain, "grad", 33);
  expect_display(chain, "rad", 147);
  require(!applied(accumulate("2 - n"), "late-accumulator-load"),
          "a noncommutative right operand cannot cross its sibling");

  // Keep the index live so the RHS is evaluated as an independent
  // full-stack expression rather than folded into a stack-only producer.
  const auto pressure = compile_case(R"(program Pressure {
  state {
    h: counter 0..3 = 0
    acc: counter -11..99 = 21
  }
  loop {
    h = 2 + sign(cos(100))
    acc += (int(100 * frac(0.111827 * pow10(2 * h))) - 10)
    if acc > 50 { acc = 50 }
    halt(acc + h)
  }
})");
  expect_display(pressure, "rad", 14);
  expect_display(pressure, "deg", 30);
  expect_display(pressure, "grad", 40);

  for (const int start : {2, 3, 4}) {
    const auto program = compile_case(slide(start, "sign(cos(100))"));
    require(applied(program, "bounded-unit-step"), "unit step with swapped limits");
    const int up = std::min(start + 1, 4), down = std::max(start - 1, 2);
    expect_display(program, "rad", up * 10 + up - start);
    expect_display(program, "deg", down * 10 + down - start);
    expect_display(program, "grad", start * 10);
    for (const int step : {-1, 0, 1}) {
      const auto fixed = compile_case(slide(start, std::to_string(step)));
      const int end = std::clamp(start + step, 2, 4);
      expect_display(fixed, "rad", end * 10 + end - start);
      require(std::none_of(fixed.steps.begin(), fixed.steps.end(),
                           [](const auto& instruction) { return instruction.opcode == 0x13; }),
              "a fixed direction needs no division");
      // 0 + index simplifies to index before unit-step matching.
      if (step != 0)
        require(applied(fixed, "bounded-unit-step") && fixed.steps.size() <= 14,
                "one endpoint test for a constant unit step");
    }
  }
  require(!applied(compile_case(slide(3, "2")), "bounded-unit-step"),
          "a step can skip past the endpoint");
  require(!applied(compile_case(slide(5, "sign(cos(100))")), "bounded-unit-step"),
          "an initial value outside the clamp is not an induction proof");
  const auto program = compile_case(threshold("0.375", "0.375"));
  require(applied(program, "guarded-call-selection"), "shared guarded call");
  require(applied(program, "fractional-tie-break"), "strict comparison at equality");
  expect_display(program, "deg", 7);
  expect_display(program, "grad", 9);
  expect_display(program, "rad", 9);
  const auto near = compile_case(threshold("0.37499999", "0.375"));
  require(applied(near, "fractional-tie-break"), "near-equal fraction");
  expect_display(near, "grad", 7);
  const auto unknown = compile_case(threshold("sample", "0.375"));
  require(!applied(unknown, "fractional-tie-break"), "sample can exceed the unit interval");
  const auto outside = compile_case(threshold("frac(sample)", "1.25"));
  require(!applied(outside, "guarded-call-selection") && !applied(outside, "fractional-tie-break"),
          "one out-of-domain actual invalidates a joined proof");
}

} // namespace mkpro::tests
