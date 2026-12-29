#include "mkpro/core/passes/constant_folding.hpp"
#include "mkpro/core/passes/finite_domain.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/opcodes.hpp"

#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::tests {

namespace {

IrOp plain(int opcode, std::string mnemonic, bool raw = false) {
  IrOp op;
  op.kind = IrKind::Plain;
  op.opcode = opcode;
  op.meta.mnemonic = std::move(mnemonic);
  op.meta.raw = raw;
  return op;
}

IrOp stop() {
  IrOp op;
  op.kind = IrKind::Stop;
  op.opcode = 0x50;
  op.semantic = "halt";
  op.meta.mnemonic = "С/П";
  return op;
}

core::passes::PassResult run_constant_folding(const std::vector<IrOp>& ops) {
  const CompileOptions options;
  return core::passes::constant_folding(ops, core::passes::PassContext{.options = options});
}

core::passes::PassResult run_bounded_symbolic_superoptimizer(const std::vector<IrOp>& ops) {
  const CompileOptions options;
  return core::passes::bounded_symbolic_superoptimizer(
      ops, core::passes::PassContext{.options = options});
}

struct StackObservation {
  std::array<std::string, 5> values;
  std::string program_counter;
  bool stopped = false;
};

std::string describe_stack(const StackObservation& observation) {
  return "X1=" + observation.values.at(0) + ", X=" + observation.values.at(1) +
         ", Y=" + observation.values.at(2) + ", Z=" + observation.values.at(3) +
         ", T=" + observation.values.at(4);
}

StackObservation observe_stack_program(const std::vector<int>& opcodes) {
  emulator::MK61 calc;
  const emulator::ProgramLoadResult loaded = calc.load_program(opcodes);
  require(loaded.diagnostics.empty(), "symbolic-superoptimizer emulator probe should load");
  calc.set_register("x1", "9.125");
  calc.set_register("x", "3.25");
  calc.set_register("y", "4.5");
  calc.set_register("z", "5.75");
  calc.set_register("t", "6.125");
  calc.press_sequence({"В/О", "С/П"});
  const emulator::RunResult run = calc.run_until_stable(300, 5);
  return StackObservation{
      .values = {calc.read_register("x1"), calc.read_register("x"), calc.read_register("y"),
                 calc.read_register("z"), calc.read_register("t")},
      .program_counter = calc.program_counter(),
      .stopped = run.stopped,
  };
}

// A counted loop gives all of {-1/2, 0, 1/2} (or two extra points).
// A label separates the producer from the window. It is not a request
// to fold the surrounding arithmetic or a trusted input-domain annotation.
void finite_domain_contract() {
  using core::passes::finite_domain_superoptimizer;
  const auto op = [](int code) { return MachineItem::op(code, opcode_by_code(code).name); };
  const std::vector<PreloadReport> preloads{
      {.register_name = "7", .value = "0.25", .lowered_data_value = "0.25"}};
  const auto fixture = [&](const std::vector<int>& body, const std::vector<int>& tail,
                           bool extra = false) {
    std::vector<MachineItem> items{
        op(0x67), op(extra ? 5 : 3), op(0x40), MachineItem::label("next"),
        op(0x60), op(extra ? 3 : 2), op(0x11), op(extra ? 4 : 2), op(0x13),
        MachineItem::label("body")};
    for (int code : body) items.push_back(op(code));
    for (int code : tail) items.push_back(op(code));
    items.push_back(op(0x5d));
    items.push_back(MachineItem::address(std::string("next")));
    items.push_back(op(0x50));
    items.back().stop_disposition = StopDisposition::Terminal;
    return items;
  };
  const auto measure = [](const std::vector<int>& body, const std::string& value) {
    emulator::MK61 calc;
    std::vector<int> image{0x61};
    image.insert(image.end(), body.begin(), body.end());
    image.insert(image.end(), {0x0e, 0x34, 0x50, 0x0c, 1, 0x50});
    require(calc.load_program(image).diagnostics.empty(), "finite arithmetic ROM image");
    calc.set_register("1", value);
    calc.set_register("7", "0.25");
    calc.set_register("x", "31");
    calc.set_register("y", "32");
    calc.set_register("z", "33");
    calc.set_register("t", "34");
    calc.set_register("x1", "35");
    calc.press("В/О");
    std::vector<std::string> observations;
    for (int i = 0; i < 2; ++i) {
      calc.press("С/П");
      require(calc.run_until_stable(300, 5).stopped, "finite arithmetic must reach both stops");
      for (const auto* reg : {"x1", "x", "y", "z", "t", "7"})
        observations.push_back(calc.read_register(reg));
    }
    return observations;
  };
  const std::vector<int> scale{2, 0x12}, keep{0x0e, 0x34}, quarter{0x0e, 0x0e, 4, 0x13};
  const auto positive = [&](const std::vector<int>& body, const std::vector<int>& expected) {
    const auto input = fixture(body, keep);
    const auto choice = finite_domain_superoptimizer(input, preloads);
    require(choice.saved == 1 && choice.rows == 3 && choice.items.size() + 1 == input.size(),
            "a shorter arithmetic program must cover the entire loop domain: " + choice.reason);
    std::vector<int> selected;
    for (std::size_t i = 0; i < expected.size(); ++i)
      selected.push_back(choice.items.at(10 + i).opcode);
    require(selected == expected, "synthesize by value, not by the spelling of the producer");
    for (const auto* x : {"-0.5", "0", "0.5"})
      require(measure(body, x) == measure(selected, x),
              "ROM stack, X1, memory and resumed VP must agree at " + std::string(x));
  };
  positive(scale, {0x32});
  positive({0x0e, 0x12}, {0x22});
  positive(quarter, {0x0e, 0x67, 0x12});
  auto indirect = fixture(quarter, keep);
  indirect.insert(indirect.end() - 3, op(0xde));
  const auto carried = finite_domain_superoptimizer(indirect, preloads);
  const std::vector<int> all_homes{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};
  require(carried.saved == 1 && carried.items.size() >= 4 &&
              (carried.items.end() - 4)->indirect_memory_targets == all_homes &&
              !(indirect.end() - 4)->indirect_memory_targets,
          "publish the full read alias set without modifying the incumbent");
  (indirect.end() - 4)->indirect_memory_targets = std::vector<int>{1, 3};
  const auto pinned = finite_domain_superoptimizer(indirect, preloads);
  require(pinned.saved == 1 && pinned.items.size() >= 4 &&
              (pinned.items.end() - 4)->indirect_memory_targets ==
                  (indirect.end() - 4)->indirect_memory_targets,
          "preserve an existing indirect-read proof");
  require(measure(scale, "0.25") != measure({0x32}, "0.25"),
          "the extra quarter point really distinguishes the sequences on ROM");
  const auto unchanged = [&](const std::vector<MachineItem>& image, const std::string& why) {
    const auto answer = finite_domain_superoptimizer(image, preloads);
    require(!answer.saved && answer.items.empty(), why);
  };
  unchanged(fixture(scale, keep, true), "extra quarter points invalidate the sign reduction");
  unchanged(fixture(scale, {0x32}), "a live T distinguishes a unary from a pushed binary");
  unchanged(fixture(quarter, {0x34, 0x0c, 2}), "VP may observe the old X2");
  unchanged(fixture(quarter, {0x0e, 0x0f}), "F Bx consumes the changed X1");
  auto mixed = fixture(scale, keep);
  mixed.insert(mixed.begin() + 9,
      {op(0x57), MachineItem::address(std::string("body")), op(0x6a)});
  unchanged(mixed, "one unknown incoming value must poison the complete join");
  auto changed = fixture(quarter, keep);
  changed.insert(changed.begin() + 2, op(0x47));
  unchanged(changed, "a store invalidates a setup constant before its use");
  auto entered = fixture(quarter, keep);
  entered.insert(entered.begin() + 13, MachineItem::label("middle"));
  entered.insert(entered.begin() + 9, {op(0x57), MachineItem::address(std::string("middle"))});
  unchanged(entered, "a branch may not bypass an instruction of the equivalent window");
  auto opaque = fixture(quarter, keep);
  opaque.at(12).raw = true;
  unchanged(opaque, "raw code is not an arithmetic operand");
  // No comparison against a fixture-specific opcode spelling: execute the
  // resolved images with the same nontrivial stack, including a VP probe
  // after the stop. The relocated program counters themselves may differ.
  const auto observe = [](const std::vector<MachineItem>& image) {
    const auto resolved = resolve_machine_items(image);
    require(resolved.diagnostics.empty(), "finite-domain label resolution");
    std::vector<int> bytes;
    for (const auto& step : resolved.steps) bytes.push_back(step.opcode);
    bytes.insert(bytes.end(), {0x0c, 1, 0x50});
    emulator::MK61 calc;
    require(calc.load_program(bytes).diagnostics.empty(), "finite-domain CFG ROM load");
    calc.set_register("7", "0.25");
    calc.set_register("8", "2");
    calc.set_register("x1", "17");
    calc.set_register("x", "23");
    calc.set_register("y", "31");
    calc.set_register("z", "43");
    calc.set_register("t", "57");
    calc.press("В/О");
    std::vector<std::string> seen;
    for (int stop_index = 0; stop_index < 2; ++stop_index) {
      calc.press("С/П");
      require(calc.run_until_stable(1500, 5).stopped, "finite-domain CFG ROM stop");
      for (const auto* reg : {"x", "y", "z", "t", "x1", "0", "7", "8"})
        seen.push_back(calc.read_register(reg));
    }
    return seen;
  };
  auto registers = preloads;
  registers.push_back({.register_name = "8", .value = "2", .lowered_data_value = "2"});
  const auto smaller = [&](const std::vector<MachineItem>& image, std::size_t count) {
    const auto answer = finite_domain_superoptimizer(image, registers);
    require(answer.saved == count && answer.items.size() + count == image.size(),
            "expected " + std::to_string(count) + " cells from finite composition: " + answer.reason);
    require(observe(image) == observe(answer.items), "composed ROM trace and resumed X2 must agree");
    return answer.items;
  };
  const auto label = [](const char* name) { return MachineItem::label(name); };
  const auto target = [](const char* name) { return MachineItem::address(std::string(name)); };

  // The leaf returns a canonical sign; only one edge determines its
  // exact value. The original store, including its provenance, must stay.
  const auto predicate = [&](int reg, bool positive) {
    std::vector<MachineItem> code{op(0x51), target("main"), label("leaf"),
        op(0x32), op(0x52), label("main"), op(reg), op(0x53), target("leaf")};
    if (positive)
      code.insert(code.end(), {op(0x57), target("end"), op(0x59), target("end")});
    else
      code.insert(code.end(), {op(0x5e), target("end")});
    code.insert(code.end(), {label("literal"), op(positive ? 1 : 0), op(0x40)});
    code.back().comment = "save incoming";
    code.insert(code.end(), {label("end"), op(0x68), op(0x68), op(0x68),
                             op(0x68), op(0x10), op(0x50)});
    code.back().stop_disposition = StopDisposition::Terminal;
    return code;
  };
  using core::passes::finite_predicate_stores;
  for (const int reg : {0x61, 0x68}) {
    for (const bool use_positive_edge : {false, true}) {
      const auto code = predicate(reg, use_positive_edge);
      const auto projected = finite_predicate_stores(code);
      require(projected.saved == 1 && projected.items.size() + 1U == code.size(),
              "project a singleton through matched call, return and branch");
      require(std::any_of(projected.items.begin(), projected.items.end(),
                          [](const auto& m) { return m.comment == "save incoming"; }),
              "forwarding must preserve the store and its metadata");
      require(observe(code) == observe(projected.items),
              "both branch outcomes, full ROM stack, stored value and resumed VP must agree");
    }
  }
  auto opaque_input = predicate(0x61, false);
  opaque_input[3] = op(0x54);
  require(!finite_predicate_stores(opaque_input).saved,
          "a tested input zero need not be a canonical decimal word");
  auto bypassed = predicate(0x61, false);
  bypassed.insert(bypassed.begin() + 6, {op(0x59), target("literal")});
  require(!finite_predicate_stores(bypassed).saved, "an alternate entry can carry unknown X");
  auto wrong_word = predicate(0x68, true);
  wrong_word[14] = op(2);
  require(!finite_predicate_stores(wrong_word).saved, "the stored word must match the singleton");
  auto observable = predicate(0x61, false);
  observable.erase(observable.end() - 6, observable.end() - 1);
  require(!finite_predicate_stores(observable).saved, "a stop can observe the displaced Y");
  auto exponent = predicate(0x61, false);
  exponent.insert(exponent.end() - 6, {op(0x0c), op(2)});
  require(!finite_predicate_stores(exponent).saved, "VP observes the old entry shadow");

  // Both disjoint reductions depend on kills inside a common indirect
  // callee. The two return addresses move by different amounts; R8 must
  // continue to reach 02 without any setup change.
  auto call = op(0xa8);
  call.indirect_flow_targets = std::vector<IrTarget>{std::string("leaf")};
  std::vector<MachineItem> calls{op(0x51), target("main"), label("leaf"), op(0x0e),
                                 op(0x34), op(0x52), label("main")};
  auto root = fixture(scale, {});
  root.insert(root.end() - 3, {call, op(0x60), op(2), op(0x11), op(2), op(0x13),
                                label("square"), op(0x0e), op(0x12), call});
  calls.insert(calls.end(), root.begin(), root.end());
  smaller(calls, 2);
  // Run the same closed graph twice, with a work limit that permits at
  // least one whole solution but not the complete search. No prefix wins.
  const auto full = finite_domain_superoptimizer(calls, registers);
  require(full.work > 1 && full.alternatives >= 2 && !full.exhausted && full.saved == 2,
          "the fixture needs independent early and late winners");
  const auto exact_budget = finite_domain_superoptimizer(calls, registers, full.work);
  require(!exact_budget.exhausted && exact_budget.saved == full.saved &&
              exact_budget.work == full.work,
          "consuming the last allowed unit is not exhaustion");
  const auto interrupted = finite_domain_superoptimizer(calls, registers, full.work - 1);
  require(interrupted.exhausted && interrupted.alternatives > 0 && !interrupted.saved &&
              interrupted.items.empty() && interrupted.work < full.work &&
              interrupted.reason.find("budget") != std::string::npos,
          "the work cap must discard every earlier winner, not just the unfinished window");
  auto unknown = calls;
  (unknown.end() - 4)->indirect_flow_targets.reset();
  unchanged(unknown, "an unresolved indirect edge cannot license a local proof");
  auto moved = fixture(scale, keep);
  auto jump = op(0x88);
  jump.indirect_flow_targets = std::vector<IrTarget>{std::string("absolute")};
  moved.insert(moved.end() - 1, {jump, label("absolute")});
  unchanged(moved, "a symbolic name must not hide a changed physical indirect destination");

  // Overlapping two- and four-cell choices must not count the same cell twice.
  smaller(fixture({0x0e, 0x12, 0x0e, 0x12}, keep), 2);
  auto diamond = fixture(scale, keep);
  diamond.insert(diamond.begin() + 12,
      {op(0x59), target("join"), op(0x54), label("join")});
  smaller(diamond, 1);
  auto escape = fixture(scale, keep);
  escape.insert(escape.end() - 3, label("exit"));
  escape.insert(escape.begin() + 12, {op(0x59), target("exit")});
  unchanged(escape, "one branch exposing T and last-X forbids the replacement");

  // The address of the direct jump is also a reachable digit on the
  // other branch. It may survive a suffix contraction, never change byte.
  auto operand = target("entry");
  operand.roles.emplace_back("exec");
  std::vector<MachineItem> overlay{op(0x57), target("operand"), op(0x51),
                                   label("operand"), operand, label("entry")};
  const auto body = fixture(scale, keep);
  overlay.insert(overlay.end(), body.begin(), body.end());
  const auto packed = smaller(overlay, 1);
  require(resolve_machine_items(packed).steps.at(3).opcode == 4,
          "executable operand retains the encoded digit 04");
  auto unsafe = fixture(scale, keep);
  auto late = target("end");
  late.roles.emplace_back("exec");
  unsafe.insert(unsafe.begin(), {op(0x57), target("word"), op(0x51), label("word"), late});
  unsafe.insert(unsafe.end() - 1, label("end"));
  unchanged(unsafe, "a changing address byte is not the same executable command");

  // A VP consumer can distinguish the second contraction. Keep the
  // independent first reduction; never drop the live entry shadow.
  auto partial = fixture(scale, {});
  partial.insert(partial.end() - 3, {label("second"), op(0x0e), op(0x12), op(0x20),
                                      op(0x34), op(0x0c), op(1)});
  smaller(partial, 1);

  // A nonzero fallthrough removes an interior point of the integer hull.
  // No register holds a scale factor here and no copy of X is retained.
  // Reciprocal rows for +/-3 cannot be represented by an exact decimal.
  std::vector<MachineItem> guarded{
      op(9), op(0x40), label("iteration"), op(0x60), op(5), op(0x11),
      op(0x57), target("next_count"), op(2), op(0x13), op(0x34), op(0x32),
      op(0x0e), op(0x34), label("next_count"), op(0x5d), target("iteration"), op(0x50)};
  guarded.back().stop_disposition = StopDisposition::Terminal;
  const auto reduced = smaller(guarded, 1);
  const std::vector<int> projection{2, 0x13, 0x34, 0x32};
  std::vector<int> synthesized;
  for (std::size_t i = 8; i < 11; ++i) synthesized.push_back(reduced.at(i).opcode);
  for (int x = -4; x <= 4; ++x) {
    if (!x) continue;
    const auto word = std::to_string(x);
    require(measure(projection, word) == measure(synthesized, word),
            "every nonzero row agrees on ROM including resumed X2: " + word);
  }
  require(measure(projection, "0") != measure(synthesized, "0"),
          "the guard excludes a real zero-divisor fault");
  auto unguarded = guarded;
  unguarded.erase(unguarded.begin() + 6, unguarded.begin() + 8);
  unchanged(unguarded, "integer hull including zero cannot license a reciprocal");
  auto bypass = guarded;
  bypass.insert(bypass.begin() + 8, label("shared"));
  bypass.insert(bypass.begin() + 6, {op(0x57), target("shared")});
  unchanged(bypass, "a second incoming edge can carry zero past the nonzero guard");

  // On nonintegral columns, retaining the fractional part is an identity.
  // This domain includes zero and has no guard or reciprocal.
  positive({0x35, 0x32}, {0x32});

  const auto limited = finite_domain_superoptimizer(fixture(quarter, keep), preloads, 1);
  require(!limited.saved && limited.items.empty() && limited.reason.find("budget") != std::string::npos,
          "an exhausted search cannot publish a partial witness");
}

} // namespace

void constant_folding_matches_typescript_contract() {
  finite_domain_contract();
  for (const int preceding : {0x00, 0x07, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e}) {
    for (const bool multiply : {false, true}) {
      const auto result = run_constant_folding(
          {plain(preceding, "prefix"), plain(multiply ? 1 : 0, multiply ? "1" : "0"),
           plain(multiply ? 0x12 : 0x10, multiply ? "*" : "+"), stop()});
      require(result.applied == 0 && result.ops.size() == 4U,
              "an entry continuation is not an independent identity operand");
    }
  }
  for (const auto& code : {std::vector<int>{7, 0, 0, 0, 0x10},
                           std::vector<int>{2, 1, 0x12}}) {
    std::vector<IrOp> input;
    for (int opcode : code)
      input.push_back(plain(opcode, std::to_string(opcode)));
    input.push_back(stop());
    const auto folded = run_constant_folding(input);
    std::vector<int> before = code;
    before.push_back(0x50);
    std::vector<int> after;
    for (const auto& op : folded.ops)
      after.push_back(op.opcode);
    const auto expected = observe_stack_program(before);
    const auto actual = observe_stack_program(after);
    require(expected.stopped && actual.stopped && expected.values == actual.values,
            "folding a multi-digit operand changed the ROM stack");
  }
  {
    const core::passes::PassResult result =
        run_constant_folding({plain(0x00, "0"), plain(0x10, "+"), stop()});

    require(result.applied == 1, "constant-folding did not drop identity 0+ pair");
    require(result.ops.size() == 1, "constant-folding produced wrong op count for 0+");
    require(result.ops.at(0).kind == IrKind::Stop, "constant-folding dropped wrong op for 0+");
    require(result.optimizations.size() == 1, "constant-folding did not report optimization");
    require(result.optimizations.at(0).name == "constant-folding",
            "constant-folding reported wrong optimization name");
    require(result.optimizations.at(0).detail ==
                "Dropped 1 identity arithmetic operation(s) (0+ or 1*).",
            "constant-folding reported wrong optimization detail");
  }

  {
    const core::passes::PassResult result =
        run_constant_folding({plain(0x01, "1"), plain(0x12, "*"), stop()});

    require(result.applied == 1, "constant-folding did not drop identity 1* pair");
    require(result.ops.size() == 1, "constant-folding produced wrong op count for 1*");
    require(result.ops.at(0).kind == IrKind::Stop, "constant-folding dropped wrong op for 1*");
  }

  {
    const core::passes::PassResult result =
        run_constant_folding({plain(0x00, "0"), plain(0x11, "-"), stop()});

    require(result.applied == 0, "constant-folding incorrectly folded 0-");
    require(result.ops.size() == 3, "constant-folding changed non-identity subtraction");
  }

  {
    const core::passes::PassResult result =
        run_constant_folding({plain(0x01, "1"), plain(0x13, "/"), stop()});

    require(result.applied == 0, "constant-folding incorrectly folded 1/");
    require(result.ops.size() == 3, "constant-folding changed non-identity division");
  }

  {
    const core::passes::PassResult result =
        run_constant_folding({plain(0x00, "0", true), plain(0x10, "+"), stop()});

    require(result.applied == 0, "constant-folding ignored raw literal barrier");
    require(result.ops.size() == 3, "constant-folding changed raw literal sequence");
  }

  {
    const core::passes::PassResult result =
        run_constant_folding({plain(0x00, "0"), plain(0x10, "+", true), stop()});

    require(result.applied == 0, "constant-folding ignored raw arithmetic barrier");
    require(result.ops.size() == 3, "constant-folding changed raw arithmetic sequence");
  }

  {
    const core::passes::PassResult result = run_constant_folding(
        {plain(0x00, "0"), plain(0x10, "+"), plain(0x01, "1"), plain(0x12, "*"), stop()});

    require(result.applied == 2, "constant-folding did not fold both identity pairs");
    require(result.ops.size() == 1, "constant-folding produced wrong op count for two folds");
  }

  {
    const core::passes::PassResult result = run_bounded_symbolic_superoptimizer(
        {plain(0x14, "X↔Y"), plain(0x14, "X↔Y"), plain(0x14, "X↔Y"), stop()});
    require(result.applied == 1,
            "bounded symbolic superoptimizer did not replace equivalent stack region");
    require(result.ops.size() == 2,
            "bounded symbolic superoptimizer produced wrong stack-region size");
    require(result.ops.at(0).opcode == 0x14 && result.ops.at(1).kind == IrKind::Stop,
            "bounded symbolic superoptimizer selected the wrong shortest sequence");
    require(result.optimizations.size() == 1 &&
                result.optimizations.at(0).name == "bounded-symbolic-superoptimizer",
            "bounded symbolic superoptimizer did not report its rewrite");

    const StackObservation original = observe_stack_program({0x14, 0x14, 0x14, 0x50});
    const StackObservation optimized = observe_stack_program({0x14, 0x50});
    require(original.stopped && optimized.stopped,
            "symbolic-superoptimizer direct emulator probes should stop");
    require(original.values == optimized.values,
            "symbolic-superoptimizer rewrite must preserve X/Y/Z/T/X1: original " +
                describe_stack(original) + "; optimized " + describe_stack(optimized));

    const StackObservation original_x2 =
        observe_stack_program({0x0e, 0x14, 0x14, 0x14, 0x54, 0x0a, 0x50});
    const StackObservation optimized_x2 =
        observe_stack_program({0x0e, 0x14, 0x54, 0x0a, 0x50});
    require(original_x2.stopped && optimized_x2.stopped &&
                original_x2.values == optimized_x2.values,
            "symbolic-superoptimizer rewrite must preserve hidden X2 restored through dot");

    const StackObservation original_call =
        observe_stack_program({0x53, 0x03, 0x50, 0x14, 0x14, 0x14, 0x52});
    const StackObservation optimized_call =
        observe_stack_program({0x53, 0x03, 0x50, 0x14, 0x52});
    require(original_call.stopped && optimized_call.stopped &&
                original_call.program_counter == optimized_call.program_counter,
            "symbolic-superoptimizer rewrite must preserve subroutine return-stack flow");
    require(original_call.values == optimized_call.values,
            "symbolic-superoptimizer subroutine rewrite must preserve stack state");
  }

  {
    const core::passes::PassResult result = run_bounded_symbolic_superoptimizer(
        {plain(0x0d, "Cx"), plain(0x0d, "Cx"), plain(0x0d, "Cx"), stop()});
    require(result.applied == 1 && result.ops.size() == 3 &&
                result.ops.at(0).opcode == 0x0d && result.ops.at(1).opcode == 0x0d &&
                result.ops.at(2).kind == IrKind::Stop,
            "bounded symbolic superoptimizer did not shorten repeated exact clear state");
  }

  {
    const core::passes::PassResult result = run_bounded_symbolic_superoptimizer(
        {plain(0x14, "X↔Y"), plain(0x14, "X↔Y"), plain(0x14, "X↔Y"),
         plain(0x01, "1"), stop()});
    require(result.applied == 0 && result.ops.size() == 5,
            "bounded symbolic superoptimizer crossed a previous-command-sensitive digit");
  }

  {
    const core::passes::PassResult result = run_bounded_symbolic_superoptimizer(
        {plain(0x14, "X↔Y", true), plain(0x14, "X↔Y"), plain(0x14, "X↔Y"), stop()});
    require(result.applied == 0 && result.ops.size() == 4,
            "bounded symbolic superoptimizer crossed a raw rewrite barrier");
  }
}

} // namespace mkpro::tests
