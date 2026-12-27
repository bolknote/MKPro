#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/compiler.hpp"
#include "mkpro/core/passes/jump_thread.hpp"
#include "mkpro/core/detail/payload_index_maps.hpp"
#include "mkpro/core/passes/return_suffix_gadget.hpp"
#include "mkpro/core/passes/tail_branch_inversion.hpp"
#include "mkpro/core/passes/register_coalesce.hpp"
#include "mkpro/core/passes/shared_call_tail.hpp"
#include "mkpro/core/passes/shared_terminal_tail.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "ir_pass_test_support.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::tests {
namespace {
using namespace irbuild;
namespace passes = core::passes;

CompileOptions sharing_options() {
  CompileOptions options;
  options.coalesce_copies = true;
  options.register_aware_tail_sharing = true;
  return options;
}

IrOp operation(int opcode) { return plain(opcode, "fixture"); }

IrOp stop(bool terminal) {
  IrOp result = terminal ? halt() : pause();
  result.meta.stop_disposition = terminal ? StopDisposition::Terminal : StopDisposition::Resumable;
  return result;
}

int cells(const std::vector<IrOp>& ops) {
  int result = 0;
  for (const auto& op : ops)
    result += passes::cells_per_op(op);
  return result;
}

bool shared_after_recoloring(const passes::PassResult& result) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                     [](const auto& item) { return item.name == "register-aware-tail-sharing"; });
}

std::vector<std::vector<IrOp>> recolor(
    const std::vector<IrOp>& ops,
    const std::vector<passes::RegisterWebRecoloringRequest>& requests,
    const CompileOptions& options = sharing_options()) {
  std::vector<std::vector<IrOp>> results;
  passes::for_each_register_web_recoloring(ops, {options}, requests,
      [&](std::vector<IrOp> candidate) { results.push_back(std::move(candidate)); });
  return results;
}

std::vector<IrOp> region_fixture(const std::string& first = "4",
                                  const std::string& second = "5") {
  return {
      recall("e"), call("outer_left"), stop(false), operation(0x0c), operation(2), stop(false),
      recall("d"), call("outer_right"), stop(false), operation(0x0c), operation(2), stop(true),
      label("outer_left"), call("left"), ret(),
      label("outer_right"), call("right"), ret(),
      label("left"), store(first), recall(first), operation(0x0e), operation(0x10), ret(),
      label("right"), store(second), recall(second), operation(0x0e), operation(0x10), ret(),
  };
}

std::vector<std::string> observe(const std::vector<IrOp>& ops,
                                 const std::string& first, const std::string& second) {
  const auto machine = lower_ir_to_machine(ops);
  const auto flow = core::build_post_layout_control_flow(machine);
  require(flow.proved, "shared-region fixture must retain an exact matched-call CFG");
  const auto resolved = resolve_machine_items(machine, {});
  require(resolved.diagnostics.empty(), "shared-region addresses must resolve");
  std::vector<int> bytes;
  for (const auto& step : resolved.steps)
    bytes.push_back(step.opcode);
  require(bytes.size() <= 105, "shared-region ROM fixture must fit stock memory");
  emulator::MK61 calc;
  require(calc.load_program(bytes).diagnostics.empty(), "shared-region ROM fixture must load");
  calc.set_register("e", first);
  calc.set_register("d", second);
  calc.set_register("b", "73");
  calc.set_register("c", "29");
  calc.set_register("X", "5");
  calc.set_register("Y", "17");
  calc.set_register("Z", "31");
  calc.set_register("T", "43");
  calc.set_register("X1", "59");
  calc.press_sequence({"\u0412/\u041e", "\u0421/\u041f"});
  std::vector<std::string> result;
  for (int phase = 0; phase < 4; ++phase) {
    require(calc.run_until_stable(4000, 6).stopped,
            "shared-region nested return must reach every declared stop");
    result.push_back(calc.display_text());
    for (const char* reg : {"X", "Y", "Z", "T", "X1", "b", "c", "d", "e"})
      result.push_back(calc.read_register(reg));
    if (phase != 3)
      calc.press("\u0421/\u041f");
  }
  return result;
}

} // namespace

void register_aware_tail_sharing_preserves_web_contracts() {
  using namespace irbuild;
  const auto options = sharing_options();
  const std::vector<IrOp> disjoint{
      operation(1), store("4"), recall("4"), operation(2), store("5"), recall("5"), stop(true)};
  const auto variants = recolor(disjoint, {{{1, 4}, {2, 5}}});
  require(variants.size() == 1 && variants[0].size() == disjoint.size() &&
              variants[0][1].register_name == variants[0][4].register_name &&
              variants[0][2].register_name == variants[0][5].register_name,
          "disjoint web constraints must recolor without deleting stores or requiring a copy");
  require(ir_ops_to_json(recolor(disjoint, {{{1, 4}, {2, 5}}})[0]) ==
              ir_ops_to_json(variants[0]), "web recoloring must be deterministic");
  require(recolor(disjoint, {{{999, 1}}, {{0, 1}}, {{1, 6}}, {}}).empty(),
          "invalid, non-register and empty operand requests must fail closed");

  const std::vector<IrOp> conflicts{
      operation(1), store("4"), operation(2), store("5"), recall("4"), recall("5"),
      operation(3), store("6"), recall("6"), stop(true)};
  require(recolor(conflicts, {{{1, 3}}}).empty(),
          "joining simultaneously live distinct values must be rejected before coloring");
  require(recolor(conflicts, {{{1, 3}}, {{3, 7}}}).size() == 1,
          "a rejected request must not contaminate the next independent partition");
  require(recolor({recall("4"), recall("5"), operation(0x10), stop(true)}, {{{0, 1}}}).empty(),
          "different setup-time entry values must keep their original physical homes");

  const std::vector<IrOp> pool{
      recall("e"), operation(1), store("4"), recall("4"), stop(true)};
  require(recolor(pool, {{{0, 2}}}).size() == 1,
          "an ordinary dead entry value may share its physical home with a later epoch");
  auto pooled = options;
  pooled.preloaded_constant_registers["e"] = "2";
  require(recolor(pool, {{{0, 2}}}, pooled).empty(),
          "an immutable pool must remain protected even after its last current read");

  auto raw = disjoint;
  raw[1].meta.raw = true;
  require(recolor(raw, {{{1, 4}}}).empty(), "raw instructions must block speculative recoloring");
  auto manual = disjoint;
  manual[1].meta.manual_interaction.emplace();
  manual[4].meta.manual_interaction.emplace();
  require(recolor(manual, {{{1, 4}}}).empty(), "manual register assignments must stay anchored");
  auto roles = disjoint;
  roles[1].meta.roles.push_back("fixture-fixed-home");
  roles[4].meta.roles.push_back("fixture-fixed-home");
  require(recolor(roles, {{{1, 4}}}).empty(), "layout-role operands must stay anchored");
  auto unreachable = disjoint;
  unreachable.insert(unreachable.end(), {store("7"), recall("7")});
  require(recolor(unreachable, {{{1, 7}}}).empty(), "unreachable operands are not entry proofs");
  auto unknown = disjoint;
  unknown.insert(unknown.end() - 1, indirect_recall("e"));
  require(recolor(unknown, {{{1, 4}}}).empty(), "unknown indirect aliases must reject recoloring");
  auto fixed = disjoint;
  fixed[0] = numeric_jump(1);
  require(recolor(fixed, {{{1, 4}}}).empty(), "numeric control-flow geometry must remain frozen");
  auto malformed = disjoint;
  malformed[1].opcode = 0x45;
  require(recolor(malformed, {{{1, 4}}}).empty(), "operand/opcode disagreement must fail closed");
  auto extended = disjoint;
  extended[1].register_name = "f";
  extended[1].opcode = 0x4f;
  require(recolor(extended, {{{1, 4}}}).empty(), "ordinary recoloring must not invent Rf");
  auto disabled = options;
  disabled.coalesce_copies = false;
  require(recolor(disjoint, {{{1, 4}}}, disabled).empty(), "allocation opt-out must be respected");

  const std::vector<IrOp> counter{
      recall("e"), operation(2), store("0"), label("again"), operation(0x54),
      loop("again"), recall("0"), stop(true)};
  require(recolor(counter, {{{0, 2}}}).empty(), "an FL epoch cannot be assigned outside R0-R3");

  for (const auto& homes : {std::pair{"4", "5"}, std::pair{"8", "a"}, std::pair{"2", "3"}}) {
    const auto original = region_fixture(homes.first, homes.second);
    auto ordinary_options = options;
    ordinary_options.register_aware_tail_sharing = false;
    const auto ordinary = passes::shared_terminal_tail(original, {ordinary_options});
    const auto optimized = passes::shared_terminal_tail(original, {options});
    require(cells(original) == 30 && cells(ordinary.ops) == 29 && cells(optimized.ops) == 27 &&
                shared_after_recoloring(optimized),
            "register-aware sharing must beat literal suffix sharing by two cells, independently of names");
    require(ir_ops_to_json(passes::shared_terminal_tail(original, {options}).ops) ==
                ir_ops_to_json(optimized.ops), "shared region selection must be deterministic");
    auto no_interprocedural = options;
    no_interprocedural.disable_interprocedural_opts = true;
    require(!shared_after_recoloring(passes::shared_terminal_tail(original, {no_interprocedural})),
            "interprocedural opt-out must prevent the new allocation/sharing package");
  }
}

static void check_neutral_call_selection() {
  const std::string source = R"mkpro(
program Buckets {
  state {
    direction: packed
    east: packed = 4
    west: packed = 5
  }
  loop {
    if 0 < direction {
      west = adjust(2, west)
    } else {
      if direction != 0 {
        east = adjust(2, east)
      } else {
        west = adjust(1, west)
        east = adjust(1, east)
      }
    }
    halt(east * 100 + west)
  }
  fn adjust(delta, amount) {
    if amount == 0 {
      return amount
    }
    return abs(amount - delta)
  }
}
)mkpro";
  CompileOptions options;
  options.analysis = true;
  options.budget = 999999;
  options.disable_candidate_search = true;
  options.stack_argument_function_entries = true;
  options.stack_through_function_entries = true;
  options.stack_ssa_function_entries = true;
  options.stack_resident_temps = true;
  const auto compile = [&](const std::string& code, bool selected) {
    const auto result = compile_source(code, options);
    require(result.implemented, "signed update fixture must compile");
    const bool converted = std::any_of(result.optimizations.begin(), result.optimizations.end(),
                                      [](const auto& entry) {
      return entry.name == "neutral-call-if-conversion";
    });
    require(converted == selected, "if-conversion must prove the neutral argument");
    return result;
  };
  const auto run = [](const CompileResult& result, const std::string& input,
                      const std::string& expected) {
    std::vector<int> bytes;
    for (const auto& step : result.steps)
      bytes.push_back(step.opcode);
    emulator::MK61 rom;
    require(rom.load_program(bytes).diagnostics.empty(), "signed update fixture must fit");
    for (const auto& preload : result.preloads)
      rom.set_register(preload.register_name, preload.value);
    rom.set_register(result.registers.at("direction"), input);
    rom.press_sequence({"В/О", "С/П"});
    require(rom.run_until_stable(3000, 6).stopped && rom.display_text() == expected,
            "wrong signed update for " + input + ": " + rom.display_text());
  };
  const auto replace = [](std::string& code, const std::string& from, const std::string& to) {
    code.replace(code.find(from), from.size(), to);
  };
  for (const bool swap_params : {false, true}) {
    auto code = source;
    if (swap_params) {
      replace(code, "adjust(delta, amount)", "adjust(amount, delta)");
      for (const std::string name : {"east", "west"})
        for (const std::string digit : {"1", "2"})
          replace(code, "adjust(" + digit + ", " + name + ")", "adjust(" + name + ", " + digit + ")");
    }
    const auto result = compile(code, true);
    for (const auto* input : {"-2", "-2E-1"})
      run(result, input, "205,");
    run(result, "0", "304,");
    for (const auto* input : {"7", "2E-1"})
      run(result, input, "403,");

    // Every positive argument of the state still has the same behavior,
    // but no argument leaves the empty bucket alone. One counterexample
    // inside the envelope must block the whole conversion.
    replace(code, "return amount", "return 1");
    const auto rejected = compile(code, false);
    require(result.steps.size() < rejected.steps.size(), "the two folded calls must save cells");
    run(rejected, "7", "403,");
    replace(code, "east: packed = 4", "east: packed = 0");
    run(compile(code, false), "7", "3,");
  }
}

static void check_decimal_envelopes() {
  CompileOptions options;
  options.analysis = true;
  options.budget = 999999;
  options.disable_candidate_search = true;
  const auto run = [&](const std::string& code, const std::string& expected) {
    const auto result = compile_source(code, options);
    require(result.implemented, "decimal envelope example must compile");
    std::vector<int> bytes;
    for (const auto& step : result.steps)
      bytes.push_back(step.opcode);
    emulator::MK61 rom;
    require(rom.load_program(bytes).diagnostics.empty(), "decimal envelope example must fit");
    for (const auto& preload : result.preloads)
      rom.set_register(preload.register_name, preload.value);
    rom.press_sequence({"В/О", "С/П"});
    require(rom.run_until_stable(3000, 6).stopped && rom.display_text() == expected,
            "wrong decimal result, expected " + expected + ", got " + rom.display_text());
    return result;
  };
  const auto uses = [](const CompileResult& result, const std::string& name) {
    return std::any_of(result.optimizations.begin(), result.optimizations.end(),
                       [&](const auto& entry) { return entry.name == name; });
  };
  // Encode the quotient sum and both remainder stores in the visible result.
  const std::string split_code = R"mkpro(
program Split {
  state {
    a: packed = 211
    b: packed = 132
    total: packed = 0
  }
  loop {
    a *= 10
    b *= 10
    total = int(a / 1000) + int(b / 1000)
    a = a % 1000
    b = b % 1000
    halt(total * 1000000 + a * 1000 + b)
  }
}
)mkpro";
  const auto split = [&](const std::string& first, const std::string& second,
                         bool combined, const std::string& expected) {
    auto code = split_code;
    code.replace(code.find("132"), 3, second);
    code.replace(code.find("211"), 3, first);
    const auto result = run(code, expected);
    require(uses(result, "divmod-pair-fusion") && uses(result, "divmod-scale-cancellation"),
            "independent exact scales should still cancel");
    require(uses(result, "carry-free-quotient-sum") == combined,
            "wrong fractional carry proof for " + first + " and " + second);
  };
  split("211", "132", true, "3110320,");
  split("198", "102", false, "2980020,");  // .98 + .02 carries exactly one.
  split("109", "102", false, "2090020,");  // Only the next iteration carries.
  split("211.75", "132", false, "3117820,");

  const auto replace = [](std::string code, const std::string& from, const std::string& to) {
    code.replace(code.find(from), from.size(), to);
    return code;
  };
  const auto reordered = replace(split_code, "a = a % 1000\n    b = b % 1000",
                                 "b = b % 1000\n    a = a % 1000");
  const auto baseline = run(split_code, "3110320,").steps.size();
  for (const auto& code : {reordered,
                           replace(reordered, "a *= 10\n    b *= 10", "b *= 10\n    a *= 10"),
                           replace(reordered, "int(a / 1000) + int(b / 1000)",
                                              "int(b / 1000) + int(a / 1000)")}) {
    const auto result = run(code, "3110320,");
    require(result.steps.size() == baseline && uses(result, "divmod-pair-fusion") &&
                uses(result, "carry-free-quotient-sum"),
            "independent producer, quotient and kill orders must preserve fusion");
  }
  const auto reject = [&](const std::string& from, const std::string& to,
                          const std::string& expected) {
    require(!uses(run(replace(reordered, from, to), expected), "divmod-pair-fusion"),
            "unsafe divmod pairing: " + to);
  };
  reject("b = b % 1000", "b = b % 100", "3110020,");
  reject("a = a % 1000", "a = b % 1000", "3132132,");
  reject("a = a % 1000", "b = b % 1000", "5110132,");
  reject("b *= 10", "b = a * 10", "23110100,");
  // Encode the auxiliary value too: a successful fusion must not discard
  // the intervening assignments, change their order or read a stale value.
  const auto interleaved = [&](const std::string& before, const std::string& between,
                               const std::string& expected, bool fused) {
    auto code = replace(split_code, "total: packed = 0", "total: packed = 0\n    note: packed = 7");
    code = replace(code, "a = a % 1000", before + "\n    a = a % 1000\n    " + between);
    code = replace(code, "+ b)", "+ b + note)");
    const auto result = run(code, expected);
    require(uses(result, "divmod-pair-fusion") == fused,
            "wrong divmod dependency decision: " + before + "; " + between);
    if (fused)
      require(uses(result, "divmod-scale-cancellation"),
              "scheduling must compose with deferred scale cancellation");
  };
  interleaved("note += 2", "note *= 3", "3110347,", true);
  interleaved("note = total", "note += a", "3110433,", true);
  interleaved("note = a", "note += 1", "3112431,", false);
  interleaved("note += 2", "note = b", "3111640,", false);
  interleaved("note += 2", "b += note", "3110338,", false);

  // Both kills match and commute, but 1/3 cannot be represented exactly.
  const auto thirds = run(R"mkpro(
program Thirds {
  state {
    a: packed = 7
    b: packed = 8
    total: packed = 0
  }
  loop {
    total = int(a / 3) + int(b / 3)
    b = b % 3
    a = a % 3
    halt(total * 100 + a * 10 + b)
  }
}
)mkpro", "412,");
  require(!uses(thirds, "divmod-pair-fusion"),
          "reordering cannot waive the exact fractional remainder proof");

  const auto reverse = [&](const std::string& seed, const std::string& change,
                           bool integral, const std::string& expected) {
    std::string code = R"mkpro(
program Reverse {
  state {
    n: packed = 123
  }
  loop {
    if n == 1 { n = 2 }
    halt(digit_at(n, 1) * 100 + digit_at(n, 2) * 10 + digit_at(n, 3))
  }
}
)mkpro";
    code.replace(code.find("123"), 3, seed);
    code.insert(code.find("halt("), change);
    const auto result = run(code, expected);
    require(uses(result, "packed-digit-permutation-fusion") &&
                uses(result, "integer-permutation-source") == integral,
            "source truncation needs an invariant on every path");
  };
  reverse("123", "", true, "321,");
  reverse("123.99", "", false, "321,");
  reverse("112", "if n == 0 {\n      n = entered()\n    }\n    ", false, "211,");

  // This callee has multiple arguments, writes in both arms and a
  // non-integral recurrence. No stack ABI is enabled for these calls.
  options.stack_argument_function_entries = false;
  options.stack_through_function_entries = false;
  options.stack_ssa_function_entries = false;
  const std::string multiple = R"mkpro(
program Multiple {
  state {
    n: packed = 123
    pos: packed = 0
    source: packed = 1
    count: packed = 0
  }
  loop {
    n = change(n, 2)
    halt(digit_at(n, 1) * 100 + digit_at(n, 2) * 10 + digit_at(n, 3))
  }
  fn change(number, increment) {
    source = frac(source * 3 + pi())
    count = int(source * increment)
    if number == 0 {
      pos = increment
    } else {
      pos = digit_set(number, 1, count)
    }
    return pos
  }
}
)mkpro";
  const auto function_case = [&](const std::string& code, bool integral, const std::string& expected) {
    const auto result = run(code, expected);
    require(uses(result, "packed-digit-permutation-fusion") &&
                uses(result, "integer-permutation-source") == integral,
            "function bounds must include both returned values and scalar writes");
  };
  const auto early = replace(multiple, "pos = increment", "pos = increment\n      return pos");
  for (const auto& code : {multiple, early}) {
    function_case(code, true, "21,");
    function_case(replace(code, "packed = 123", "packed = 0"), true, "200,");
  }
  const std::string update = "pos = digit_set(number, 1, count)";
  function_case(replace(multiple, update, "pos = number / 2"), false, "160,");
  auto effects = replace(multiple, "n = change", "count = change");
  for (const auto* digit : {"1", "2", "3"})
    effects = replace(effects, std::string("digit_at(n, ") + digit, std::string("digit_at(pos, ") + digit);
  function_case(effects, true, "21,");
  function_case(replace(effects, update, "pos = number / 2"), false, "160,");

  // The guard is a two-argument function with an early return. The
  // stack-through requirement applies only to the independent payload.
  options.branch_y_payload_forwarding = true;
  options.stack_argument_function_entries = true;
  options.stack_through_function_entries = true;
  options.forced_logical_register_assignments = {
      {.name = "east", .register_name = "2"}, {.name = "west", .register_name = "3"}};
  const std::string guarded = R"mkpro(
program Dispatch {
  state {
    east: packed = 2
    west: packed = 4
    amount: packed = 0
    flag: packed = 0
    cursor: packed = 1
  }
  loop {
    flag = pick(1, 2)
    amount = next(3)
    if flag != 0 {
      west *= amount
    } else {
      east *= amount
    }
    halt(east * 100 + west)
  }
  fn pick(offset, scale) {
    flag = frac(pi() * offset + 1)
    if flag == 0 {
      return 0
    }
    return int(flag * scale)
  }
  fn next(factor) {
    cursor = cursor + 1
    return cursor * factor
  }
}
)mkpro";
  for (const auto& result : {run(guarded, "1204,"),
                             run(replace(guarded, "pick(1, 2)", "pick(4, 2)"), "224,")}) {
    require(uses(result, "bounded-indicator") && uses(result, "indexed-branch-payload"),
            "source range must be independent of the guard calling convention");
  }
  const auto scheduled = [&](const std::string& before, const std::string& after,
                             const std::string& condition, const std::string& expected,
                             bool forward) {
    auto code = replace(guarded, "cursor: packed = 1", "cursor: packed = 1\n    note: packed = 7");
    code = replace(code, "amount = next(3)", before + "\n    amount = next(3)\n    " + after);
    code = replace(code, "flag != 0", condition);
    code = replace(code, "100 + west)", "100 + west + note)");
    const auto result = run(code, expected);
    require(uses(result, "indexed-branch-payload") == forward &&
                !uses(result, "branch-y-payload-forwarding"),
            "wrong payload dependency decision: " + before + "; " + after);
  };
  scheduled("note += 2", "note *= 3", "0.0 != flag", "1231,", true);
  scheduled("note += 2", "note *= 3", "flag == -0.0", "251,", true);
  // next() writes cursor. Both observing the old cursor and changing the
  // value that next() reads must prevent delaying a statement past the call.
  scheduled("note = cursor", "note += 2", "flag != 0", "1207,", false);
  scheduled("cursor = note", "note += 2", "flag != 0", "4813,", false);
  scheduled("note += 2", "note = east", "flag != 0", "1206,", false);
  scheduled("note += 2", "note = amount", "flag != 0", "1210,", false);
}

static void check_payload_index_maps() {
  const auto& maps = core::detail::payload_index_maps(FeatureProfile::Standard);
  require(!maps.empty(), "standard profile needs indexed selectors");
  for (const auto& map : maps) {
    for (const int input : {0, 1}) {
      const int output = input ? map.nonzero : map.zero;
      require(output >= 0 && output <= feature_profile_max_register_index(FeatureProfile::Standard),
              "a synthesized standard index must not name Rf");
      std::vector<int> bytes{0x61, 0x68, 0x0e, 0x31};
      bytes.insert(bytes.end(), map.code.begin(), map.code.end());
      bytes.insert(bytes.end(), {0x4c, 0x25, 0x50, 0x6c, 0x50});
      emulator::MK61 rom;
      require(rom.load_program(bytes).diagnostics.empty(), "selector example must fit");
      rom.set_register("8", std::to_string(input));
      rom.set_register("1", "234");
      rom.press_sequence({"В/О", "С/П"});
      require(rom.run_until_stable(3000, 6).stopped && rom.display_text() == std::to_string(input) + ",",
              "selector must preserve the saved guard");
      rom.press_sequence({"С/П"});
      require(rom.run_until_stable(3000, 6).stopped && rom.display_text() == std::to_string(output) + ",",
              "synthesized selector disagrees with ROM");
    }
  }
}

static void check_return_entries() {
  using namespace irbuild;
  CompileOptions options;
  options.exact_terminal_dead_code_elimination = true;
  const auto invert = [&](const auto& ops) {
    return passes::tail_branch_inversion(ops, {options});
  };
  const auto outline = [&](const auto& ops) {
    return passes::return_suffix_gadget(ops, {options});
  };
  const std::vector<IrOp> guard{
      recall("e"), call("choose"), recall("d"), operation(0x10),
      stop(false), operation(0x0c), operation(2), stop(false),
      recall("b"), stop(false), recall("c"), stop(true),
      label("choose"), cjump("rest"), ret(), label("rest"),
      recall("b"), operation(0x10), ret()};
  const auto merged = invert(guard);
  require(merged.applied == 1 && cells(merged.ops) == cells(guard) - 1,
          "one identical return should remain for both continuations");
  for (const char* x : {"0", "-2", "7.125"})
    require(observe(guard, x, "13") == observe(merged.ops, x, "13"),
            "sharing a return must preserve the matched caller and hidden state");
  auto vp_guard = guard;
  vp_guard[16] = operation(0x0c);
  require(!invert(vp_guard).applied, "VP can observe X2 on the fallthrough");
  auto separate_entry = guard;
  separate_entry.insert(separate_entry.begin() + 14, label("alternate"));
  require(!invert(separate_entry).applied, "do not erase an independently entered return");

  // A full tail and a shorter suffix ending in the very same return.
  // The shorter copy is in its own caller's body, not in a second function.
  const std::vector<IrOp> suffix{
      recall("e"), recall("d"), operation(0x14), operation(0x31), operation(0x34),
      store("c"), call("sub"), stop(false), operation(0x0c), operation(2), stop(false),
      recall("b"), stop(false), recall("c"), stop(true),
      label("sub"), recall("b"), operation(0x14), operation(0x31), operation(0x34),
      operation(0x10), recall("d"), operation(0x14), operation(0x31), operation(0x34), ret()};
  const auto outlined = outline(suffix);
  require(outlined.applied == 2 && cells(outlined.ops) == cells(suffix) - 3,
          "the retained body can host two read-only entries");
  require(observe(suffix, "-3.625", "17") == observe(outlined.ops, "-3.625", "17"),
          "all paths through the nested suffix must preserve the stack and VP");
  auto protected_copy = suffix;
  protected_copy[18].meta.manual_interaction.emplace();
  require(outline(protected_copy).applied == 1, "keep a manual interior entry");
  auto deep = suffix;
  deep[6] = call("outer");
  deep.insert(deep.end(), {label("outer"), call("second"), ret(),
                           label("second"), call("third"), ret(),
                           label("third"), call("fourth"), ret(),
                           label("fourth"), call("sub"), ret()});
  const auto limited = outline(deep);
  require(limited.applied == 1 && cells(limited.ops) == cells(deep) - 2,
          "the sixth frame must fall back to the original single entry");
  require(observe(deep, "12", "31") == observe(limited.ops, "12", "31"),
          "five-deep callers must return to the same continuations");
}

static void check_bounded_indicator() {
  const std::string source = R"mkpro(
program Bins {
  state {
    east: packed = 2
    west: packed = 4
    amount: packed = 0
    flag: packed = 0
    cursor: packed = 1
  }
  loop {
    flag = next(2)
    amount = next(3)
    if flag != 0 {
      west *= amount
    } else {
      east *= amount
    }
    halt(east * 100 + west)
  }
  fn next(factor) {
    cursor = frac(cursor * 3 + 1)
    return int(cursor * factor)
  }
}
)mkpro";
  CompileOptions options;
  options.analysis = true;
  options.budget = 999999;
  options.disable_candidate_search = true;
  options.branch_y_payload_forwarding = true;
  options.stack_argument_function_entries = true;
  options.stack_through_function_entries = true;
  options.forced_logical_register_assignments = {
      {.name = "east", .register_name = "1"}, {.name = "west", .register_name = "a"}};
  const auto variant = [&](const std::string& from, const std::string& to,
                           bool sign, bool absolute) {
    auto code = source;
    code.replace(code.find(from), from.size(), to);
    auto result = compile_source(code, options);
    require(result.implemented && std::any_of(result.optimizations.begin(), result.optimizations.end(),
                [](const auto& opt) { return opt.name == "indexed-branch-payload"; }),
            "all range variants must use the indexed update");
    const auto contains = [&](int opcode) {
      return std::any_of(result.steps.begin(), result.steps.end(),
                         [&](const auto& step) { return step.opcode == opcode; });
    };
    require(contains(0x32) == sign && contains(0x31) == absolute,
            "sign and unit bounds are independent: " + to);
    return result;
  };
  const auto run = [](const CompileResult& result, const std::string& seed,
                      const std::string& expected) {
    std::vector<int> bytes;
    for (const auto& step : result.steps)
      bytes.push_back(step.opcode);
    emulator::MK61 rom;
    require(rom.load_program(bytes).diagnostics.empty(), "bounded indicator must fit");
    for (const auto& preload : result.preloads)
      rom.set_register(preload.register_name, preload.value);
    rom.set_register(result.registers.at("cursor"), seed);
    rom.press_sequence({"В/О", "С/П"});
    require(rom.run_until_stable(3000, 6).stopped && rom.display_text() == expected,
            "wrong indexed result at seed " + seed);
  };
  const auto bounded = variant("next(2)", "next(2)", false, false);
  run(bounded, "0", "4,");
  run(bounded, "0.25", "200,");
  run(bounded, "3.333333E-1", "208,");
  // An eighth fractional digit makes 2 * .99999999 round to 2 on ROM.
  // Normalized input is essential: a leading zero consumes a digit.
  const auto full = variant("cursor * 3 + 1", "cursor", true, false);
  run(full, "9.9999999E-1", "212,");
  variant("next(2)", "next(3)", true, false);
  variant("flag = next(2)", "cursor = read()\n    flag = next(2)", true, true);
}

static void check_indexed_branch_payload() {
  const std::string source = R"mkpro(
program Dispatch {
  state {
    east: packed = 2
    west: packed = 4
    amount: packed = 0
    flag: packed = 0
    cursor: packed = 1
  }
  loop {
    flag = next(1)
    amount = next(3)
    if flag != 0 {
      west *= amount
    } else {
      east *= amount
    }
    halt(east * 100 + west)
  }
  fn next(factor) {
    cursor = cursor + 1
    return cursor * factor
  }
}
)mkpro";
  CompileOptions options;
  options.analysis = true;
  options.budget = 999999;
  options.disable_candidate_search = true;
  options.branch_y_payload_forwarding = true;
  options.stack_argument_function_entries = true;
  options.stack_through_function_entries = true;
  const auto applied = [](const CompileResult& result, const std::string& name) {
    for (const auto& report : result.optimizations) {
      if (report.name == name)
        return true;
    }
    return false;
  };
  // Addition, composition, reversed destinations and two-digit indices.
  // Read both accumulators: an update to the wrong one must not pass.
  for (const std::string pair : {"01", "1a", "23", "49", "32", "cd", "2b", "06"}) {
    options.forced_logical_register_assignments = {
        {.name = "east", .register_name = pair.substr(0, 1)},
        {.name = "west", .register_name = pair.substr(1, 1)}};
    const CompileResult result = compile_source(source, options);
    require(result.implemented && applied(result, "indexed-branch-payload"),
            "recoloring should permit one indexed multiplication");
    require(!applied(result, "overwritten-payload-guard"),
            "an arithmetic consumer is not a proof of four fresh pushes");
    std::vector<int> bytes;
    for (const auto& step : result.steps)
      bytes.push_back(step.opcode);
    const auto run = [&](const std::string& initial, const std::string& expected) {
      emulator::MK61 rom;
      require(rom.load_program(bytes).diagnostics.empty(), "indexed update must fit");
      for (const auto& preload : result.preloads)
        rom.set_register(preload.register_name, preload.value);
      rom.set_register(result.registers.at("cursor"), initial);
      rom.press_sequence({"В/О", "С/П"});
      rom.run_until_stable(3000, 6);
      require(rom.display_text() == expected, "wrong accumulator for cursor " + initial);
    };
    run("-1", "604,");
    run("1", "236,");
    run("-3", "188,");
    run("-0.5", "218,");
  }

  auto different = source;
  different.replace(different.find("east *="), 7, "east +=");
  const auto mixed = compile_source(different, options);
  require(mixed.implemented && !applied(mixed, "indexed-branch-payload"),
          "different arithmetic operators cannot share an indexed update");
}

void emulator_register_aware_tail_sharing_matches_original() {
  check_indexed_branch_payload();
  check_return_entries();
  check_neutral_call_selection();
  check_decimal_envelopes();
  check_payload_index_maps();
  check_bounded_indicator();
  // One arm jumps over the other. The common suffix on the second arm
  // has no terminating jump, and two labels alias the same continuation.
  const std::vector<IrOp> join{
      recall("e"), cjump("other"),
      operation(3), recall("b"), call("scale"), store("d"), jump("done"),
      label("other"), operation(7), recall("b"), call("scale"), store("d"),
      label("alias"), label("done"),
      stop(false), operation(0x0c), operation(2), stop(false),
      recall("d"), stop(false), recall("c"), stop(true),
      label("scale"), operation(0x12), ret()};
  const auto fold = [](const auto& ops) {
    return core::passes::shared_terminal_tail(ops, {sharing_options()});
  };
  const auto folded = fold(join);
  require(folded.applied == 1 && cells(folded.ops) == cells(join) - 4,
          "share recall/call/store at a fallthrough join without an extra jump");
  for (const char* guard : {"0", "-2", "7.125"})
    require(observe(join, guard, "13") == observe(folded.ops, guard, "13"),
            "both incoming paths must preserve stack, VP and the callee continuation");
  auto different = join;
  different[11] = store("c");
  require(fold(different).applied == 0, "unequal destination must remain separate");
  auto protected_call = join;
  protected_call[4].meta.manual_interaction.emplace();
  require(fold(protected_call).applied == 0, "never move a manual call");
  auto entered = join;
  entered.insert(entered.begin() + 4, label("middle"));
  require(fold(entered).applied == 0, "do not erase an independently entered suffix");
  auto incompatible = join;
  incompatible[10].meta.roles.push_back("stack-argument-function-call");
  require(fold(incompatible).applied == 0, "the stack ABI must agree on both calls");

  const std::vector<IrOp> countdown{
      recall("e"), store("0"), label("again"), recall("b"), operation(1),
      operation(0x10), store("b"), loop("back"),
      recall("b"), stop(false), operation(0x0c), operation(2), stop(false),
      recall("0"), stop(false), recall("d"), stop(true), label("back"), jump("again")};
  CompileOptions exact;
  exact.exact_terminal_dead_code_elimination = true;
  const auto thread = [&](const auto& ops) { return core::passes::jump_thread(ops, {exact}); };
  const auto threaded = thread(countdown);
  require(threaded.applied == 1 && threaded.ops[7].kind == IrKind::Loop &&
              threaded.ops[7].counter == "L0" &&
              std::get<std::string>(threaded.ops[7].target) == "again",
          "thread only the taken loop edge, preserving its counter");
  for (const char* count : {"1", "3"})
    require(observe(countdown, count, "12") == observe(threaded.ops, count, "12"),
            "threading a loop must preserve both exit and backedge on ROM");
  auto formal = countdown;
  formal[7].target_meta.formal_opcode = 0xeb;
  require(thread(formal).applied == 0, "do not relocate formal entries");
  auto fenced = countdown;
  fenced.back().meta.raw = true;
  require(thread(fenced).applied == 0, "do not bypass raw trampolines");

  const auto original = region_fixture();
  const auto optimized = core::passes::shared_terminal_tail(original, {sharing_options()});
  require(shared_after_recoloring(optimized), "ROM regression must exercise the new optimization");
  for (const auto& inputs : {std::pair{"0", "7"}, std::pair{"-11.25", "0.125"},
                            std::pair{"7777777", "99"}}) {
    require(observe(original, inputs.first, inputs.second) ==
                observe(optimized.ops, inputs.first, inputs.second),
            "recoloring and sharing must preserve displays, X/Y/Z/T/X1, VP-observable X2, "
            "setup values and both nested return continuations");
  }
}

void shared_call_tail_preserves_protected_occurrences() {
  using namespace irbuild;
  std::vector<IrOp> original;
  for (int index = 0; index < 7; ++index) {
    original.push_back(label("case_" + std::to_string(index)));
    IrOp invocation = call("leaf");
    IrOp continuation = jump("done");
    if (index == 3)
      invocation.meta.raw = true;
    if (index == 4)
      invocation.meta.manual_interaction.emplace();
    if (index == 5)
      continuation.meta.raw = true;
    if (index == 6)
      continuation.meta.manual_interaction.emplace();
    original.push_back(std::move(invocation));
    original.push_back(std::move(continuation));
  }
  original.insert(original.end(), {label("done"), stop(true), label("leaf"), ret()});
  const auto optimized = core::passes::shared_call_tail(original, {sharing_options()});
  require(optimized.applied == 3 && cells(optimized.ops) == cells(original) - 2,
          "only three unprotected call/jump pairs may share the helper");
  for (int index = 3; index < 7; ++index) {
    const std::string name = "case_" + std::to_string(index);
    const auto entry = std::find_if(optimized.ops.begin(), optimized.ops.end(),
        [&](const IrOp& op) { return op.kind == IrKind::Label && op.name == name; });
    require(entry != optimized.ops.end() && optimized.ops.end() - entry >= 3,
            "every protected occurrence must retain its entry label and both commands");
    const auto offset = static_cast<std::size_t>(index * 3 + 1);
    require_ops_equal({*(entry + 1), *(entry + 2)}, {original[offset], original[offset + 1]},
                      "protected call/jump occurrence");
  }
}

} // namespace mkpro::tests
