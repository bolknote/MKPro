#include "mkpro/core/selector_vacancy_layout.hpp"
#include "mkpro/core/emit/lowering/proc_raw_setup.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/unit_selector_layout.hpp"
#include "mkpro/core/detail/constrained_placement.hpp"
#include "mkpro/core/detail/straight_line_values.hpp"
#include "mkpro/core/detail/guarded_copy_order.hpp"
#include "mkpro/core/detail/guarded_selection.hpp"
#include "mkpro/core/detail/indexed_value_flow.hpp"
#include "mkpro/core/detail/phase_value_flow.hpp"
#include "mkpro/core/detail/stack_value_flow.hpp"
#include "mkpro/core/flow_sensitive_call_domains.hpp"
#include "mkpro/core/constant_folder.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/emulator/mk61.hpp"
#include "test_support.hpp"
#include <algorithm>

#include <iostream>

namespace {
using namespace mkpro;
using namespace mkpro::core;
using mkpro::tests::require;

LayoutSearchArtifact sample(int unit, int destination, int depth = 4) {
  LayoutSearchArtifact input;
  auto& v = input.items;
  auto op = [&](int c) -> MachineItem& {
    v.push_back(MachineItem::op(c, opcode_by_code(c).name));
    return v.back();
  };
  op(0x52);
  op(0x67);
  op((destination + 1) / 10).roles = {"late-decimal-selector-high:leaf",
                                      "late-decimal-selector-register:b"};
  op((destination + 1) % 10).roles = {"late-decimal-selector-low:leaf",
                                      "late-decimal-selector-register:b"};
  op(0x4b).roles = {"late-decimal-selector-store"};
  for (int i = 0; i < depth; ++i)
    op(0x67);
  while (static_cast<int>(v.size()) < destination)
    op(0x54);
  auto& dispatch = op(0x8b);
  dispatch.indirect_flow_targets = std::vector<IrTarget>{std::string("leaf")};
  dispatch.roles = {"late-decimal-selector-consumer"};
  v.push_back(MachineItem::label("leaf"));
  auto& stop = op(0x50);
  stop.stop_disposition = StopDisposition::Terminal;
  stop.roles = {kTypedDisplayObservationRole};
  auto& literal = input.preloads.emplace_back();
  literal.register_name = "7";
  literal.value = std::to_string(unit);
  return input;
}
LayoutSearchArtifact multi_entry(int limit) {
  LayoutSearchArtifact root;
  for (int p = 0; p <= limit; ++p) {
    auto& v = root.items;
    if (p == 2 || p == 4) {
      v.push_back(MachineItem::address(std::string(p == 2 ? "head" : "inner")));
      continue;
    }
    if (p == limit - 8 || p == limit - 4)
      v.push_back(MachineItem::label(p == limit - 8 ? "head" : "inner"));
    const int c = p == 0 || p == limit ? 0x52 : (p == 1 || p == 3 ? 0x53 : (p == 5 ? 0x50 : 0x54));
    v.push_back(MachineItem::op(c, opcode_by_code(c).name));
    if (p == 5)
      v.back().stop_disposition = StopDisposition::Terminal;
  }
  return root;
}

void rom(const LayoutSearchArtifact& trial, int sign, int expected_pc) {
  emulator::MK61 calc({.angle_mode = "deg"});
  std::vector<int> bytes;
  int p = 0;
  std::map<std::string, int> names;
  for (const auto& it : trial.items) {
    if (it.kind == MachineItemKind::Label)
      names[it.name] = p;
    else
      ++p;
  }
  for (const auto& it : trial.items) {
    if (it.kind == MachineItemKind::Op)
      bytes.push_back(it.opcode);
    else if (it.kind == MachineItemKind::Address)
      bytes.push_back(official_address_to_opcode(names.at(std::get<std::string>(it.target))));
  }
  require(calc.load_program(bytes).diagnostics.empty(), "ROM listing was truncated");
  for (const auto& word : trial.preloads)
    calc.set_register(word.register_name, word.value);
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(2000, 8).stopped &&
              calc.program_counter() == (expected_pc < 10 ? "0" : "") + std::to_string(expected_pc),
          "wrong visible continuation from projected selector");
  if (sign) {
    emulator::MK61 ref;
    ref.set_register("7", std::to_string(sign));
    require(calc.read_register("X") == ref.read_register("7") &&
                calc.read_register("Y") == ref.read_register("7"),
            "projection changed X/Y");
  }
}

void two_choice_installation() {
  CompileOptions opts;
  opts.ordinary_decimal_keyboard_input = true;
  std::vector<PreloadReport> words;
  const auto add = [&](const std::string& r, const std::string& v) -> PreloadReport& {
    auto& p = words.emplace_back();
    p.register_name = r;
    p.value = v;
    return p;
  };
  auto& capture = add("6", "stack.X");
  capture.setup_target_name = "mode";
  capture.setup_input_values = {0, 3};
  auto& derived = add("8", "mode * 1.002");
  derived.setup_expression = true;
  derived.setup_target_name = "amount";
  add("c", "0");
  add("d", "A3");
  const auto setup = emit::lowering::compile_setup_program_with_preloads({}, {}, words, opts);
  require(std::any_of(setup.optimizations.begin(), setup.optimizations.end(),
                      [](const auto& o) { return o.name == "setup-two-value-initializer"; }),
          "a two-valued initializer must share its validation");
  std::vector<int> bytes;
  for (const auto& step : setup.steps)
    bytes.push_back(step.opcode);
  for (const std::string input : {"0", "3", "2", "3.5", "-3"}) {
    emulator::MK61 calc;
    require(calc.load_program(bytes).diagnostics.empty(), "installer fits");
    calc.set_register("X", input)
        .set_register("d", "71")
        .set_register("c", "42")
        .set_register("8", "66");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(1500, 8).stopped, "installer stops");
    if (input == "0" || input == "3") {
      require(calc.read_register("c") == "0," && calc.read_register("6") == input + "," &&
                  calc.read_register("8") == (input == "0" ? "0," : "3,006") &&
                  calc.read_register("d") == "-3,",
              "both initialization rows must be exact");
    } else {
      require(calc.read_register("d") == "71," && calc.read_register("8") == "66,",
              "invalid setup may not run dependent initializers");
      calc.press("С/П");
      require(calc.run_until_stable(1500, 8).stopped && calc.read_register("d") == "71," &&
                  calc.read_register("8") == "66,",
              "error-resume must stay on the rejection arm");
    }
  }
  words[0].setup_input_values = {1, 3};
  const auto fallback = emit::lowering::compile_setup_program_with_preloads({}, {}, words, opts);
  require(std::none_of(fallback.optimizations.begin(), fallback.optimizations.end(),
                       [](const auto& o) { return o.name == "setup-two-value-initializer"; }),
          "no speculative zero on a nonzero domain");
}

void shared_decimal_return() {
  using namespace mkpro;
  using namespace mkpro::core;
  using tests::require;
  const PostLayoutControlFlowOptions control{.empty_return_target = 1};
  const auto make = [](int width) {
    std::vector<MachineItem> code;
    const auto emit = [&](int c) { code.push_back(MachineItem::op(c, opcode_by_code(c).name)); };
    for (int c : {0x52, 0x61, 0x62, 0x63, 0x64, 0xa7})
      emit(c);
    code.back().indirect_flow_targets = std::vector<IrTarget>{std::string("wrap")};
    emit(0x50);
    code.back().stop_disposition = StopDisposition::Terminal;
    emit(0x10);
    emit(0x52);
    code.push_back(MachineItem::label("wrap"));
    for (int c : {0x34, width, 0x13, 0x35, 1, 0x11, 0x35, 1, 0x10, width, 0x12, 0x52})
      emit(c);
    return code;
  };
  const auto pack = [&](const std::vector<MachineItem>& code) {
    SelectorVacancySeed seed{
        .items = code, .preloads = {{.register_name = "7", .value = "9"}}, .vacant = "8"};
    return pack_vacant_selector_call(seed, build_post_layout_control_flow(code, control), control);
  };
  const auto run = [](const auto& items, const std::string& value) {
    std::vector<int> bytes;
    for (const auto& item : items)
      if (item.kind == MachineItemKind::Op)
        bytes.push_back(item.opcode);
    emulator::MK61 calc;
    require(calc.load_program(bytes).diagnostics.empty(), "load exact correction on ROM");
    calc.set_register("1", "421")
        .set_register("2", "32")
        .set_register("3", "17")
        .set_register("4", value)
        .set_register("7", "9")
        .set_register("8", "7");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(2500, 8).stopped && calc.program_counter() == "07",
            "the factored return must pop the original caller exactly once");
    std::vector<std::string> seen;
    require(calc.read_register("8") == (bytes.size() == 20 ? "00000007," : "7,"),
            "only the rented address slot may be rewritten by indirect transfer");
    for (const auto* reg : {"X", "Y", "Z", "T", "X1", "7"})
      seen.push_back(calc.read_register(reg));
    return seen;
  };
  for (int width : {2, 4, 5, 8}) {
    const auto code = make(width);
    const auto saved = pack(code);
    require(saved && saved->shared_return && saved->preloads.back().value == "7" &&
                std::count_if(saved->items.begin(), saved->items.end(),
                              [](const auto& item) { return item.kind == MachineItemKind::Op; }) ==
                    20,
            "an exact distributed remainder must reuse the earlier sum and return");
    for (const auto* value : {"0", "1", "-1", "-6.75", "5.75", "17", "99999999", "-99999999"})
      require(run(code, value) == run(saved->items, value), "signed remainder disagrees on ROM");
  }
  require(!pack(make(3)), "a nonterminating decimal divisor cannot be reassociated");
  auto different = make(5);
  different[different.size() - 3] = MachineItem::op(4, opcode_by_code(4).name);
  require(!pack(different), "the quotient and final scale must agree");
  auto live = make(2);
  live[3] = MachineItem::op(0x68, opcode_by_code(0x68).name);
  require(!pack(live), "a live data register is not a vacant selector");
  auto shadow = make(8);
  shadow[2] = MachineItem::op(0x0f, opcode_by_code(0x0f).name);
  require(!pack(shadow), "do not change a routine with an exposed last operand");
  auto bypass = make(2);
  bypass.insert(bypass.end() - 4, MachineItem::label("inner"));
  bypass[5].indirect_flow_targets->push_back(std::string("inner"));
  require(!pack(bypass), "an independent entry must not bypass the precision proof");
}

void signed_address_projections() {
  PostLayoutControlFlowOptions ctrl;
  ctrl.empty_return_target = 1;
  const auto project = [&](const std::string& value, int destination) {
    LayoutSearchArtifact root;
    root.preloads.push_back({.register_name = "7", .value = value});
    auto& v = root.items;
    const auto emit = [&](int op) -> MachineItem& {
      return v.emplace_back(MachineItem::op(op, opcode_by_code(op).name));
    };
    emit(0x52);
    emit(0x67);
    const int initial = std::max(10, destination + 1);
    emit(initial / 10).roles = {"late-decimal-selector-high:leaf", "late-decimal-selector-register:8"};
    emit(initial % 10).roles = {"late-decimal-selector-low:leaf"};
    emit(0x48).roles = {"late-decimal-selector-store"};
    auto& edge = emit(0x88);
    edge.indirect_flow_targets = std::vector<IrTarget>{std::string("leaf")};
    edge.roles = {"late-decimal-selector-consumer"};
    for (int p = 6; p < initial; ++p)
      emit(p == initial - 1 ? 0x52 : 0x54);
    v.push_back(MachineItem::label("leaf"));
    emit(0x61);
    emit(0x62);
    auto& stop = emit(0x50);
    stop.stop_disposition = StopDisposition::Terminal;
    stop.roles = {"typed-display-observation:xy"};
    auto out = project_unit_selector_layout(root, ctrl, {}, true);
    if (out)
      require(out->items.size() + 1 == root.items.size(), "a projection must remove a digit");
    return out;
  };
  struct Case {
    const char* input;
    int address;
    int opcode;
  };
  for (const auto& row : {
           Case{"1", 5, 0x1c}, Case{"-1", 5, 0x1c}, Case{"-1", 44, 0x16},
           Case{"-1", 80, 0x1a}, Case{"1", 10, 0x15}, Case{"0.1", 10, 0x23},
           Case{"-0.1", 10, 0x23}, Case{"-0.1", 24, 0x15}, Case{"-0.1", 43, 0x16},
           Case{"0.1", 76, 0x21}, Case{"0.1", 84, 0x1a}, Case{"0.1", 91, 0x17},
           Case{"-0.1", 95, 0x19}}) {
    const auto out = project(row.input, row.address);
    require(out && out->items.at(2).opcode == row.opcode,
            "wrong signed selector for " + std::to_string(row.address));
    std::vector<int> bytes;
    for (const auto& it : out->items)
      if (it.kind == MachineItemKind::Op)
        bytes.push_back(it.opcode);
    emulator::MK61 calc({.angle_mode = "deg"});
    require(calc.load_program(bytes).diagnostics.empty(), "load signed projection");
    calc.set_register("7", row.input);
    calc.set_register("1", "7");
    calc.set_register("2", "3");
    for (int visit = 0; visit < 2; ++visit) {
      if (visit == 0)
        calc.press_sequence({"В/О", "С/П"});
      else
        calc.press_sequence({"БП", "0", "4", "С/П"}); // reuse the written-back selector
      require(calc.run_until_stable(500, 5).stopped &&
                  calc.program_counter() == std::to_string(row.address + 103).substr(1) &&
                  calc.read_register("X") == calc.read_register("2") &&
                  calc.read_register("Y") == calc.read_register("1"),
              "ROM destination or stack mismatch at " + std::to_string(row.address));
    }
  }
  require(!project("-0.1", 76) && !project("-0.1", 91) && !project("0", 76),
          "a partial projection must reject a negative argument or unknown amplitude");
}

void shared_projection_calls() {
  const PostLayoutControlFlowOptions ctrl{.empty_return_target = 1};
  for (int sign : {-1, 1}) {
    auto root = sample(sign, 69);
    auto& code = root.items;
    auto stop = code.back();
    code.pop_back();
    auto call = MachineItem::op(0xae, opcode_by_code(0xae).name);
    call.indirect_flow_targets = std::vector<IrTarget>{std::string("routine")};
    code.push_back(call);
    for (const char* label : {"routine", "alias"}) {
      code.push_back(MachineItem::op(0x53, opcode_by_code(0x53).name));
      code.push_back(MachineItem::address(std::string(label)));
    }
    code.push_back(stop);
    code.push_back(MachineItem::label("routine"));
    code.push_back(MachineItem::label("alias"));
    code.push_back(MachineItem::op(0x52, opcode_by_code(0x52).name));
    root.preloads.push_back({.register_name = "e", .value = "76"});
    const auto result = project_unit_selector_layout(root, ctrl, {}, true);
    require(result && result->items.size() + 3 == code.size(),
            "a single stable address must pay for both calls through distinct aliases");
    require(result->preloads.back().value == "73" &&
                std::count_if(result->items.begin(), result->items.end(), [](const auto& item) {
                  return item.kind == MachineItemKind::Op && item.opcode == 0xae;
                }) == 3,
            "all three transfers must share the relocated routine");
    rom(root, sign, 76);
    rom(*result, sign, 73);
    root.preloads.back().value = "75";
    require(!project_unit_selector_layout(root, ctrl, {}, true),
            "an incorrect preloaded destination must not fund more calls");
  }
}

void degree_probe() {
  const auto setup = emit::lowering::compile_setup_program_with_preloads(
      {}, {}, {{.register_name = "8", .value = "47"}}, CompileOptions{}, "deg");
  std::vector<int> bytes;
  for (const auto& step : setup.steps)
    bytes.push_back(step.opcode);
  require(bytes.size() == 8 && bytes[0] == 7 && bytes[1] == 0x16 &&
              bytes[2] == 0x1d && bytes[3] == 0x18,
          "the degree probe must fit in four cells before any constant stores");
  for (const std::string mode : {"deg", "grad", "rad"}) {
    emulator::MK61 calc({.angle_mode = mode});
    require(calc.load_program(bytes).diagnostics.empty(), "load degree probe");
    calc.set_register("8", "17");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(1500, 8).stopped, "degree probe must stop");
    if (mode == "deg")
      require(calc.read_register("8") == "47,", "degrees must pass the logarithm guard");
    else
      require(calc.read_register("8") == "17," && calc.display_text() == "ЕГГ0Г",
              "wrong mode must trap before the first constant store");
  }
}

void select_weight_scale() {
  const PostLayoutControlFlowOptions ctrl{.empty_return_target = 1};
  for (int sign : {-1, 1}) {
    // At its old scale the weight has no projection to address 50. Placing
    // the arithmetic use and the new selector together makes 48 reachable.
    auto root = sample(sign, 50);
    root.preloads.push_back({.register_name = "6", .value = "2"});
    for (int i = 5; i < 9; ++i)
      root.items[static_cast<std::size_t>(i)] = MachineItem::op(0x66, opcode_by_code(0x66).name);
    const int product[] = {0x66, 1, 0x11, 0x15, 0x67, 0x12, 0x0e};
    for (std::size_t i = 0; i < std::size(product); ++i)
      root.items[i + 9] = MachineItem::op(product[i], opcode_by_code(product[i]).name);
    const auto apply = [&] { return project_unit_selector_layout(root, ctrl, {}, true); };
    const auto out = apply();
    require(out && out->items.size() + 3 == root.items.size() &&
                out->preloads.front().value == (sign == 1 ? "0.1" : "-0.1"),
            "joint weight, exponent and selector placement");
    rom(root, sign * 10, 52);
    rom(*out, sign * 10, 49);
    root.preloads.back().value = "0.5";
    require(!apply(), "fractional powers do not commute with the decade shift");
    root.preloads.back().value = "2";
    root.items[18] = MachineItem::op(0x67, opcode_by_code(0x67).name);
    require(!apply(), "another observation of the original coefficient must block scaling");
  }
}

void placed_continuations() {
  const PostLayoutControlFlowOptions ctrl{.empty_return_target = 1};
  auto root = sample(1, 47);
  auto& v = root.items;
  v[14] = MachineItem::op(0x51, opcode_by_code(0x51).name);
  v[15] = MachineItem::address(std::string("after"));
  v[23] = MachineItem::op(0x52, opcode_by_code(0x52).name);
  v.insert(v.begin() + 24, MachineItem::label("after"));
  const auto trial = project_unit_selector_layout(root, ctrl, {}, true);
  require(trial && trial->items.size() + 3 == v.size() && trial->items[1].opcode == 0x67 &&
              std::none_of(trial->items.begin(), trial->items.end(),
                           [](const auto& it) {
                             return it.kind == MachineItemKind::Op && it.opcode == 0x51;
                           }),
          "place the continuation, not another block, at the fallthrough edge");
  rom(root, 1, 49);
  rom(*trial, 1, 46);
  v.insert(v.begin() + 14, MachineItem::label("other_entry"));
  require(!project_unit_selector_layout(root, ctrl, {}, true),
          "never discard another entry to the transfer");

  auto vacant = sample(1, 46);
  vacant.items[14] = MachineItem::op(0x8c, opcode_by_code(0x8c).name);
  vacant.items[14].indirect_flow_targets = std::vector<IrTarget>{std::string("next")};
  vacant.items.insert(vacant.items.begin() + 15, MachineItem::label("next"));
  vacant.preloads.push_back({.register_name = "c", .value = "15"});
  const auto idle = project_unit_selector_layout(vacant, ctrl, {}, true);
  require(idle && idle->items.size() + 2 == vacant.items.size() &&
              idle->preloads.back().value == "15",
          "a released address need not be rented to another call");
  rom(*idle, 1, 46);
}

void fractional_projections() {
  const PostLayoutControlFlowOptions ctrl{.empty_return_target = 1};
  for (int pc : {9, 48, 83})
    for (const char* value : {"0.1", "-0.1"}) {
      auto input = sample(1, pc);
      input.preloads.front().value = value;
      const auto out = project_unit_selector_layout(input, ctrl, {}, true);
      require(out && out->items.size() + 1 == input.items.size(),
              "a signed tenth must select its own exact ROM projection");
      rom(input, 0, pc + 2);
      rom(*out, 0, pc + 1);
      input.preloads.front().value = "0.1000001";
      require(!project_unit_selector_layout(input, ctrl, {}, true),
              "a close decimal is not a certified coefficient");
    }
}

// Both the guarded update and the common selector must shrink before the
// two entries into the tail can share the physical return at zero.
LayoutSearchArtifact reduction(int candidate, bool wrap, bool helper, bool scale = false) {
  LayoutSearchArtifact input;
  input.preloads = {{.register_name = "6", .value = "1"},
                    {.register_name = "7", .value = std::to_string(candidate)}};
  auto& v = input.items;
  int pc = 0;
  auto op = [&](int c) -> MachineItem& {
    ++pc;
    v.push_back(MachineItem::op(c, opcode_by_code(c).name));
    return v.back();
  };
  auto transfer = [&](int c, const char* target) {
    op(c);
    ++pc;
    v.push_back(MachineItem::address(std::string(target)));
  };
  auto join = [&] {
    for (int c : {0x66, 0x67, 0x36, 0x46})
      op(c);
  };
  op(0x52);
  op(0x66);
  op(0x67);
  transfer(0x59, "empty");
  if (helper)
    transfer(0x53, "update");
  else
    join();
  op(0x11);
  transfer(0x57, "equal");
  for (int i = 0; i < 4; ++i)
    op(0x66);
  v.push_back(MachineItem::label("empty"));
  v.push_back(MachineItem::label("equal"));
  for (int i = 0; i < 4; ++i)
    op(0x66);
  op(0x67);
  op(0x32);
  op(0x48);
  const int destination = scale ? 54 : 49;
  op(scale ? 0x69 : 0x68);
  op(destination / 10).roles = {"late-decimal-selector-high:leaf",
                                "late-decimal-selector-register:b"};
  op(destination % 10).roles = {"late-decimal-selector-low:leaf",
                                "late-decimal-selector-register:b"};
  op(0x4b).roles = {"late-decimal-selector-store"};
  for (int i = 0; i < 4; ++i)
    op(0x66);
  if (scale) {
    input.preloads.push_back({.register_name = "9", .value = candidate < 0 ? "-1" : "1"});
    input.preloads.push_back({.register_name = "5", .value = "2"});
    op(0x69);
    transfer(0x59, "skip");
    for (int c : {0x65, 1, 0x11, 0x15, 0x69, 0x12})
      op(c);
    v.push_back(MachineItem::label("skip"));
    for (int i = 0; i < 3; ++i)
      op(0x66);
  }
  while (pc < destination - 4)
    op(0x54);
  transfer(0x53, "inner");
  auto& call = op(0xab);
  call.indirect_flow_targets = std::vector<IrTarget>{std::string("leaf")};
  call.roles = {"late-decimal-selector-consumer"};
  auto& stop = op(0x50);
  stop.stop_disposition = StopDisposition::Terminal;
  stop.roles = {kTypedDisplayObservationRole};
  require(pc == destination, "unprojected destination");
  v.push_back(MachineItem::label("leaf"));
  op(0x54);
  v.push_back(MachineItem::label("inner"));
  const int tail = wrap ? (scale ? 111 : 109) : destination + 3;
  while (pc < tail)
    op(0x54);
  op(0x52);
  if (helper) {
    v.push_back(MachineItem::label("update"));
    join();
    op(0x52);
  }
  return input;
}

void shared_weight_and_reduction() {
  const PostLayoutControlFlowOptions ctrl{.empty_return_target = 1};
  for (const int candidate : {-2, 3}) {
    // The address moves from 54 to 48 only when all three preceding
    // reductions are placed. The last return can then wrap to physical 00.
    auto root = reduction(candidate, true, false, true);
    auto& items = root.items;
    const auto folded = project_unit_selector_layout(root, ctrl, {}, true);
    require(folded && folded->items.size() + 7 == items.size() &&
                folded->preloads[2].value == (candidate < 0 ? "-0.1" : "0.1"),
            "the phase, coefficient, exit pair and physical wrap must be proved together");
    rom(*folded, std::max(candidate, 1), 48);
    const auto join =
        std::find_if(items.begin(), items.end(), [](const auto& it) { return it.name == "skip"; });
    *(join + 1) = MachineItem::op(0x45, opcode_by_code(0x45).name);
    require(!project_unit_selector_layout(root, ctrl, {}, true),
            "a live phase value at just one continuation must block the whole placement");
  }
}

void joint_reduction() {
  const PostLayoutControlFlowOptions ctrl{.empty_return_target = 1};
  const auto apply = [&](const LayoutSearchArtifact& root) {
    return project_unit_selector_layout(root, ctrl, {}, true);
  };
  for (const int candidate : {-2, 1, 3}) {
    for (const bool helper : {false, true}) {
      auto root = reduction(candidate, false, helper);
      const auto trial = apply(root);
      require(trial && trial->items.size() + 4 == root.items.size(),
              "a matched empty update and projection must be placed together");
      rom(root, std::max(candidate, 1), 49);
      rom(*trial, std::max(candidate, 1), 45);
    }
    const auto full = reduction(candidate, true, false);
    const auto folded = apply(full);
    require(folded && folded->items.size() + 5 == full.items.size() &&
                std::any_of(folded->optimizations.begin(), folded->optimizations.end(),
                            [](const auto& opt) { return opt.name == "multi-entry-wrap-return"; }),
            "compare final size after folding the multi-entry tail");
    rom(*folded, std::max(candidate, 1), 45);
  }
  auto dirty = reduction(-2, false, false);
  dirty.preloads.front().value = "-3";
  require(!apply(dirty), "a negative accumulator can be changed by an empty candidate");
  auto diverging = reduction(-2, false, false);
  diverging.items.at(4).target = std::string("leaf");
  require(!apply(diverging), "different failure continuation");
  auto exposed = reduction(-2, false, false);
  const auto pos = std::find_if(exposed.items.begin(), exposed.items.end(),
                                [](const auto& it) { return it.name == "equal"; });
  *(pos + 2) = MachineItem::op(0x14, opcode_by_code(0x14).name);
  *(pos + 3) = MachineItem::op(0x45, opcode_by_code(0x45).name);
  require(!apply(exposed), "one recall still exposes a different Y");
}


// A right-hand raw multiplier is also a sign-changing address word.
// Test the actual setup recipe and write-back on ROM rather than seeding
// an emulator with the value and assuming setup would have produced it.
void signed_raw_installation() {
  CompileOptions options;
  options.ordinary_decimal_keyboard_input = true;
  for (const char digit : std::string("ABCD")) {
    for (const int exponent : {2, 3, 4}) {
      for (const bool negative : {false, true}) {
        std::vector<PreloadReport> words(3);
        words[1].register_name = "3";
        words[1].value = "stack.X";
        words[1].setup_target_name = "display";
        auto &input = words.front();
        input.register_name = "2";
        input.value = "stack.X";
        input.setup_target_name = "choice";
        input.setup_input_values = {0, 3};
        auto &phase = words.back();
        phase.register_name = "b";
        phase.value =
            (negative ? "-" : "") + std::string(1, digit) + "E-" + std::to_string(exponent);
        const auto setup =
            emit::lowering::compile_setup_program_with_preloads({}, {}, words, options);
        std::vector<int> bytes;
        for (const auto &step : setup.steps)
          bytes.push_back(step.opcode);
        if (exponent == 2) {
          std::vector<int> direct{1, 0, 8, 0x0e, 1, 0, digit - 'A' + 2, 0x38, 0x35};
          if (negative)
            direct.push_back(0x0b);
          direct.push_back(0x4b);
          require(std::search(bytes.begin(), bytes.end(), direct.begin(), direct.end()) != bytes.end(),
                  "second fractional nibble must not need exponent entry");
        }
        emulator::MK61 calc, expected;
        expected.set_register("b", phase.value);
        require(calc.load_program(bytes).diagnostics.empty(), "signed installer must load");
        calc.press_sequence({"3", "В/О", "С/П"});
        require(calc.run_until_stable(3000, 8).stopped &&
                    calc.read_register("b") == expected.read_register("b"),
                "raw mantissa and exponent must be installed as one word: " + phase.value);
      }
    }
  }
}

void exact_integral_setup_literals() {
  for (const auto& text : {"-1.0", "7.00", "-12.000", "1.25", "0.5"}) {
    const auto setup = emit::lowering::compile_setup_program_with_preloads(
        {}, {}, {{.register_name = "8", .value = text}}, {});
    std::vector<int> bytes;
    for (const auto& step : setup.steps)
      bytes.push_back(step.opcode);
    if (std::string_view(text) == "-1.0")
      require(bytes == std::vector<int>{1, 0x0b, 0x48, 0x50},
              "negative decimal unit is not a two-nibble address");
    emulator::MK61 calc, expected;
    // Direct injection preserves leading zeros; keyboard entry normalizes them.
    expected.set_register("8", std::string_view(text) == "0.5" ? "5E-1" : text);
    require(calc.load_program(bytes).diagnostics.empty(), "load decimal installer");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(3000, 8).stopped &&
                calc.read_register("8") == expected.read_register("8"),
            std::string("setup changed the numeric value of ") + text);
  }
}

void sign_orbit_control() {
  std::vector<MachineItem> code;
  const auto op = [&](int c) -> MachineItem & {
    code.push_back(MachineItem::op(c, opcode_by_code(c).name));
    return code.back();
  };
  code.push_back(MachineItem::label("ret"));
  op(0x52);
  op(0x69);
  op(0x0b);
  op(0x49).roles.push_back("phase-sign-orbit");
  op(0x79).indirect_flow_targets = std::vector<IrTarget>{std::string("ret")};
  op(0x50).stop_disposition = StopDisposition::Terminal;
  std::vector<PreloadReport> words(1);
  words.front().value = "CE-3";
  words.front().register_name = "9";
  const auto check = [&] {
    return verified_phase_sign_flips(code, words, AddressSpaceModel::Standard);
  };
  require(check() == std::map<int, int>{{3, 9}}, "both signs must return to the same entry");
  code[3].opcode = 0x32;
  require(check().empty(), "an arbitrary unary operation cannot certify a phase flip");
  code[3].opcode = 0x0b;
  words.front().value = "13";
  require(check().empty(), "unrelated selector initializer");
  words.front().value = "CE-3";
  code.insert(code.end() - 1, MachineItem::op(0x49, opcode_by_code(0x49).name));
  require(check().empty(), "a competing definition must invalidate the entire orbit");
}

void contextual_continuations() {
  const PostLayoutControlFlowOptions cfg{.empty_return_target = 1};
  const auto fixture = [](bool observe, int last) {
    LayoutSearchArtifact root;
    root.preloads = {{.register_name = "7", .value = "1"},
                     {.register_name = "8", .value = "2"}};
    int pc = 0;
    auto op = [&](int c) -> MachineItem& {
      ++pc;
      root.items.push_back(MachineItem::op(c, opcode_by_code(c).name));
      return root.items.back();
    };
    auto call = [&](const char* name) {
      op(0x53);
      root.items.push_back(MachineItem::address(std::string(name)));
      ++pc;
    };
    op(0x52);
    op(0x67);
    call("short");
    op(0x67);
    op(0x67);
    call("shared");
    op(0x67);
    call("short");
    if (!observe)
      op(0x67);
    op(0x67);
    auto& halt = op(0x50);
    halt.stop_disposition = StopDisposition::Terminal;
    halt.roles = {kTypedDisplayObservationRole};
    while (pc < last - 2)
      op(0x54);
    root.items.push_back(MachineItem::label("shared"));
    op(0x42);
    op(0x68);
    op(0x52);
    root.items.push_back(MachineItem::label("short"));
    op(0x42);
    op(0x52);
    return root;
  };
  for (int last : {24, 105}) {
    const auto original = fixture(false, last);
    const auto candidate = fold_contextual_continuations(original, cfg);
    require(candidate && candidate->items.size() + (last == 105 ? 4U : 3U) == original.items.size(),
            "two saved PCs must share one store and dead scratch tail, including physical wrap");
    rom(*candidate, 1, 14);
    if (last == 24)
      rom(original, 1, 14);
    require(!fold_contextual_continuations(fixture(true, last), cfg),
            "one caller observes the borrowed result in Y");
  }
  auto dirty = fixture(false, 24);
  dirty.items[dirty.items.size() - 5] = MachineItem::op(0x48, opcode_by_code(0x48).name);
  require(!fold_contextual_continuations(dirty, cfg), "a private tail must not write memory");
  auto trapped = fixture(false, 24);
  trapped.items[trapped.items.size() - 5] = MachineItem::op(0x13, opcode_by_code(0x13).name);
  require(!fold_contextual_continuations(trapped, cfg), "an unproved divisor can trap");
  auto live = fixture(false, 24);
  live.items[11] = MachineItem::op(0x0f, opcode_by_code(0x0f).name);
  require(!fold_contextual_continuations(live, cfg), "hidden stack restoration is observable");
}

void mixed_counter_wrap() {
  using namespace mkpro;
  using namespace mkpro::core;
  LayoutSearchArtifact src;
  auto& v = src.items;
  const auto op = [](int c) { return MachineItem::op(c, opcode_by_code(c).name); };
  v.assign(106, op(0x54));
  v[0] = op(0x52);
  // A nested call at EB saves F3, not the canonical spelling of PC 41.
  v[1] = op(0x53);
  v[2] = MachineItem::address(39);
  v[2].formal_opcode = 0xeb;
  v[39] = op(0x53);
  v[40] = MachineItem::address(20);
  v[20] = op(0x61);
  v[21] = op(1);
  v[22] = op(0x10);
  v[23] = op(0x41);
  v[24] = op(0x52);
  v[47] = op(0x61);
  // Visit the last block as a callee and on a bare path. Both transitions
  // from A4 have to fetch the same return at the physical alias A5.
  v[3] = op(0x53);
  v[4] = MachineItem::address(103);
  v[5] = op(0x57);
  v[6] = MachineItem::address(103);
  v[7] = op(0x50);
  v[7].stop_disposition = StopDisposition::Terminal;
  v[103] = op(0x62);
  v[104] = op(0x10);
  v[105] = op(0x52);
  PostLayoutControlFlowOptions control;
  control.empty_return_target = 1;
  const auto folded = close_wrapping_return(src, control);
  require(folded && folded->items.size() == 105U, "preserve a side-space call across a cyclic return");
  const auto flow = build_post_layout_control_flow(folded->items, control);
  bool dark = false, bare = false, framed = false;
  for (const auto& state : flow.execution_states) {
    if (state.address == 20 && !state.formal_return_stack.empty())
      dark |= state.formal_return_stack.back() == 0xf3;
    if (state.formal_opcode != 0xa5 || state.address != 0)
      continue;
    bare |= state.return_stack.empty();
    framed |= state.return_stack.size() == 1U && state.return_stack.back() == 5;
  }
  require(flow.proved && dark && bare && framed, "lost a counter or a live return context");
  const auto image = resolve_machine_items(folded->items, CompileOptions{});
  std::vector<int> bytes;
  for (const auto& step : image.steps)
    bytes.push_back(step.opcode);
  emulator::MK61 calc;
  require(image.diagnostics.empty() && bytes.size() == 105U && bytes[2] == 0xeb &&
              calc.load_program(bytes).diagnostics.empty(), "load physical wrap on stock ROM");
  for (int initial : {-8, 5}) {
    calc.set_register("1", std::to_string(initial));
    calc.set_register("2", "7");
    calc.press_sequence({"В/О", "С/П"});
    const auto stopped = calc.run_until_stable(3000, 8);
    require(stopped.stopped && calc.program_counter() == "08" &&
                calc.display_text() == (initial < 0 ? "1," : "13,") &&
                calc.read_register("1") == (initial < 0 ? "-6," : "6,"),
            "an empty return restarts exactly once; a framed return resumes the caller");
  }
  auto named = src;
  named.items[6] = MachineItem::address(105);
  require(!close_wrapping_return(named, control), "do not erase an independently addressed return");
  auto different = control;
  different.empty_return_target.reset();
  require(!close_wrapping_return(src, different), "a bare return requires its exact continuation");
}

void selection_value_proofs() {
  using namespace mkpro::core::detail;
  const auto trace = [](std::initializer_list<int> ops) {
    StackValueFlow flow;
    int pc = 0;
    for (const int op : ops) require(flow.step(pc++, op), "model selection step");
    return flow;
  };
  const auto score = reduction_score(trace({0x68, 0x36, 0x54, 0x48, 0x14, 0x11}));
  require(score && score->home == 8 && score->read == 0 && score->write == 3,
          "recover a scheduled winner and a reversed equality difference");
  require(!reduction_score(trace({0x68, 0x36, 0x47, 0x11})) &&
              !reduction_score(trace({0x68, 0x14, 0x36, 0x48, 0x11})) &&
              !reduction_score(trace({0x68, 0x36, 0x48, 0x0e, 0x11})),
          "neither another home, the incumbent nor a duplicate is the candidate");
  require(shared_union_store(trace({0x38, 0x41, 0x54, 0x49}), 9, 1) == 1 &&
              shared_union_store(trace({0x38, 0x49, 0x41}), 9, 1) == 2 &&
              !shared_union_store(trace({0x38, 0x49, 0x14, 0x41}), 9, 1),
          "both writes must store the union, in either order");
  GuardedTransfer copies;
  require(copies.step(10, 0x65) && copies.step(11, 0x48) && copies.step(12, 0x68) &&
              copies.step(13, 0x4a) && copies.copy(5, 10) == 13 && !copies.copy(8, 10),
          "track a non-counter source through an intermediate register");
  require(copies.step(14, 0x45) && !copies.copy(5, 10),
          "a clobbered source is not an immutable transfer");
  require(zero_falls_through(0x5e) == true && zero_falls_through(0xed) == true &&
              zero_falls_through(0x57) == false && zero_falls_through(0x78) == false &&
              !zero_falls_through(0x59).has_value(), "zero edge follows the machine predicate");

  emulator::MK61 calc;
  for (const bool reverse : {false, true}) {
    for (int candidate : {1, 2, 3}) {
      std::vector<int> ops{0x63, 0x68, 0x36, 0x48, reverse ? 0x14 : 0x54, 0x11,
                           0x5e, 0x10, 0x65, 0x49, 0x50};
      require(calc.load_program(ops).diagnostics.empty(), "load comparison");
      calc.set_register("3", std::to_string(candidate));
      calc.set_register("8", "2");
      calc.set_register("5", "7");
      calc.set_register("9", "1");
      calc.set_register("a", std::to_string(std::max(candidate, 2)));
      calc.set_register("b", candidate >= 2 ? "7" : "1");
      calc.press_sequence({"В/О", "С/П"});
      require(calc.run_until_stable(500, 4).stopped &&
                  calc.read_register("8") == calc.read_register("a") &&
                  calc.read_register("9") == calc.read_register("b"),
              "ROM: compare the winner with the candidate, including ties");
    }
  }
}

void guarded_copy_scheduling() {
  const auto schedule = [](const std::string& assignments, std::size_t alternative = 0) {
    auto tree = parse_program(R"(program Transfer {
  state {
    a: packed = 2
    b: packed = 3
    c: packed = 4
    first: packed = 0
    second: packed = 0
    third: packed = 0
  }
  unless a != b {
)" + assignments + R"(
  }
  c = second
  a = third
  b = first
  halt(b)
})");
    require(tree.v2.has_value(), "transfer example must parse");
    const auto choices = mkpro::core::detail::canonicalize_guarded_copies(*tree.v2, alternative);
    if (alternative) require(choices >= alternative, "requested copy schedule must exist");
    return tree.v2->body.front();
  };
  const auto parallel = schedule("    first = a\n    second = b\n    third = c");
  require(!parallel.negated && parallel.predicate && parallel.predicate->op == "==" &&
              parallel.then_body.size() == 3 && parallel.then_body[0].target == "second" &&
              parallel.then_body[1].target == "third" && parallel.then_body[2].target == "first",
          "order independent copies by readback, not source names or tuple size");
  const auto alternate = schedule("    first = a\n    second = b\n    third = c", 1);
  require(alternate.then_body.front().target == "third" &&
              alternate.then_body.back().target == "first",
          "replay changes just the selected independent pair");
  const auto dependent = schedule("    first = a\n    second = first");
  require(dependent.then_body[0].target == "first" && dependent.then_body[1].expr == "first",
          "a read of an earlier destination cannot commute");
  const auto overwritten = schedule("    first = a\n    second = b\n    first = c");
  require(overwritten.then_body.front().target == "first" && overwritten.then_body.back().expr == "c",
          "a repeated destination must keep its last writer");
  auto many = parse_program(R"(program Schedule {
  state {
    a: packed = 2
    b: packed = 3
    c: packed = 4
    p: packed = 0
    q: packed = 0
    r: packed = 0
    s: packed = 0
    t: packed = 0
    u: packed = 0
  }
  if a == c {
    p = a
    q = b
  }
  if b == c {
    p = a
    q = b
    r = a
    s = c
    t = b
    u = a
  }
  halt(p)
})");
  require(many.v2.has_value(), "parse independent guard schedules");
  auto replay = *many.v2;
  std::vector<mkpro::core::detail::GuardedExchange> trials;
  require(mkpro::core::detail::canonicalize_guarded_copies(*many.v2, 0, &trials) == 6,
          "all adjacent transpositions are available");
  mkpro::core::detail::order_guarded_exchanges(trials);
  require(trials.size() == 6 && trials[0].groups_reads && trials[0].id == 1 &&
              trials[1].id == 6 && trials.back().id == 5,
          "each arm gets a trial before a long arm's remaining exchanges");
  mkpro::core::detail::canonicalize_guarded_copies(replay, trials[1].id);
  require(replay.body.front().then_body.front().target == "q" &&
              replay.body[1].then_body.front().target == "p",
          "replaying a late exchange must leave the other arm alone");
  const auto computed = schedule("    first = a\n    second = b + 1");
  require(computed.then_body[0].target == "first", "do not move a computation across a copy");
}

void retained_terminal_observation() {
  const std::string source = R"(program Record {
  state {
    greatest: packed = 2
    sample: packed = 2
    row: packed = 3
    column: packed = 1
    chosen: packed = 0
    retained: packed = 0
  }
  if sample == greatest {
    chosen = row
    retained = column
  }
  preview(grid_norm(retained))
  halt(0)
})";
  const auto request = defer_retained_payload_preview(source);
  require(request && request->field == "retained" && request->coordinate == "column" &&
              request->projected_source.size() == source.size() &&
              request->projected_source.find("halt(0)") == source.find("halt(0)") &&
              !defer_retained_payload_preview(request->projected_source),
          "defer only the typed projection and retain source coordinates");
  const auto reject = [&](const std::string& part, const std::string& replacement) {
    auto other = source;
    other.replace(other.find(part), part.size(), replacement);
    require(!defer_retained_payload_preview(other), "cannot defer: " + replacement);
  };
  const auto discover = [&](const std::string& part, const std::string& replacement) {
    auto other = source;
    other.replace(other.find(part), part.size(), replacement);
    return defer_retained_payload_preview(other);
  };
  const auto first = discover("grid_norm(retained)", "grid_norm(chosen)");
  require(first && first->coordinate == "row" && first->field == "chosen",
          "follow the observed field even when it is the first of several copies");
  const auto seeded = discover("retained: packed = 0", "retained: packed = 1");
  require(seeded && seeded->initial_value == "1" && request->initial_value == "0",
          "the declared seed, not a default word, must travel with the observation");
  const auto reordered = discover("    chosen = row\n    retained = column",
                                  "    retained = column\n    chosen = row\n    sample = greatest");
  require(reordered && reordered->coordinate == "column",
          "other definitions in a guarded block do not select the observed copy");
  const auto inverted = discover("if sample == greatest {", "unless sample != greatest {");
  require(inverted && inverted->field == request->field,
          "negation does not change the identity of the captured field");
  const auto with_else = discover("    chosen = row", "    chosen = row\n  } else {");
  require(with_else && with_else->coordinate == "column", "track copies on either arm");
  const auto annotated = discover("preview(grid_norm(retained))",
                                  "preview( grid_norm( retained ) ) // terminal Y");
  require(annotated && annotated->projected_source.find("halt(0)") != std::string::npos,
          "the AST, not the physical spelling of a line, selects the projection");
  const auto other_stop = discover("  if sample == greatest {",
      "  if sample < 0 {\n    halt(9)\n  }\n  if sample == greatest {");
  require(other_stop && other_stop->projected_source.find("halt(9)") != std::string::npos,
          "an independent terminal must remain intact");
  const auto expression = discover("grid_norm(retained)",
      "(frac(frac(int(retained) / 4) - 1) + 1) * 4");
  require(expression && expression->width == 4 && expression->field == "retained",
          "derive the one-based residue from the actual rounded arithmetic");
  const auto helper = discover("  preview(grid_norm(retained))",
      "  fn residue(v) {\n    return grid_wrap(int(v), 4)\n  }\n  preview(residue(retained))");
  require(helper && helper->field == "retained", "a pure unary wrapper has the same observation");
  const auto split = discover("  halt(0)", "  finish()\n  fn finish() {\n    halt(0)\n  }");
  require(split && split->projected_source.find("finish()") != std::string::npos,
          "the terminal consumer may be a separate procedure");
  auto with_temp = source;
  with_temp.insert(with_temp.find("    greatest:"), "    saved: packed\n");
  with_temp.replace(with_temp.find("  preview"), std::string("  preview(grid_norm(retained))").size(),
                    "  saved = grid_wrap(retained, 4)\n  preview(saved)");
  const auto via_temp = defer_retained_payload_preview(with_temp);
  require(via_temp && via_temp->field == "retained" &&
              via_temp->projected_source.find("saved =") == std::string::npos,
          "erase the entire private producer chain, not just its consumer");
  reject("grid_norm(retained)", "(frac(frac(int(retained) / 4) + 1) - 1) * 4");
  reject("  halt(0)", "  sample = column\n  halt(0)");
  reject("  halt(0)", "  finish()\n  fn finish() {\n    sample = 9\n    halt(0)\n  }");
  reject("grid_norm(retained)", "retained");
  reject("retained: packed = 0", "retained: packed = 9");
  reject("retained = column", "retained = column + 1");
  reject("preview(", "retained = row\n  preview(");
  reject("halt(0)", "halt(1)");
}

void indexed_flow_and_explicit_scores() {
  using Values = mkpro::core::detail::StackValueFlow;
  Values values;
  // No bitmap or power operation here: use the general producer graph for
  // an expression spilled to a temporary, then consumed by another sum.
  int pc = 0;
  for (const int op : {0x65, 0x69, 0x12, 0x4c, 0x61, 0x6c, 0x10})
    require(values.step(pc++, op), "ordinary straight-line arithmetic must be traceable");
  const auto product = values.writes().at(0).value;
  require(values.has_operands(product, 0x12, Values::initial(5), Values::initial(9)) &&
              values.has_operands(values.top(), 0x10, Values::initial(1), product) &&
              values.reads().back().value == product && values.lanes()[1] == product,
          "a spilled result must retain its exact producer and rounding boundary");
  require(!values.step(pc, 0x50) && !values.step(pc, 0xb1),
          "a stop or an unproved alias must end a straight-line proof");

  const auto residue = [](int width) {
    const std::vector<int> ops{0x34, width, 0x13, 0x35, 1, 0x11, 0x35, 1, 0x10, width, 0x12, 0x52};
    return mkpro::core::detail::stack_values::signed_residue(0, width, [&](int p) {
      return ops.at(static_cast<std::size_t>(p));
    });
  };
  require(residue(5) == 11 && residue(8) == 11 && residue(3) < 0,
          "the signed lattice must cover finite fractions only, including rounded eighths");

  using Flow = mkpro::core::detail::IndexedValueFlow;
  const auto next = [](int p) { return p + 1; };
  const auto credit = [&](std::vector<int> ops) {
    return Flow::shifted_credit(0, 8, static_cast<int>(ops.size()),
                                [&](int pc) { return ops.at(static_cast<std::size_t>(pc)); }, next);
  };
  const auto plain = credit({1, 0x11, 0x15, 0x68, 0x12, 0x10, 0xb3});
  const auto moved = credit({1, 0x11, 0x68, 0x14, 0x15, 0x54, 0x12, 0x14, 0x10, 0xb1});
  require(plain && plain->factor_lane == 0 && plain->delta_lane == 0 &&
              plain->factor == 3 && plain->multiply == 4 && plain->add == 5 && plain->write == 6 &&
              moved && moved->factor_lane == 1 && moved->delta_lane == 1 &&
              moved->factor == 2 && moved->multiply == 6 && moved->add == 8 && moved->write == 9,
          "trace both operands of the bank credit through the scheduled operations");
  require(!credit({1, 0x14, 0x11, 0x15, 0x68, 0x12, 0x10, 0xb3}) &&
              !credit({2, 0x11, 0x15, 0x68, 0x12, 0x10, 0xb3}) &&
              !credit({1, 0x11, 0x15, 0x69, 0x12, 0x10, 0xb3}) &&
              !credit({1, 0x11, 0x15, 0x68, 0x40, 0x12, 0x10, 0xb3}) &&
              !credit({1, 0x11, 0x15, 0x68, 0x12, 0x10, 0x0e, 0xb3}) &&
              !credit({1, 0x11, 0x15, 0x68, 0x12, 0x10}),
          "reject reversed or different shifts, foreign data, escaping effects and missing writes");
  const auto floor = [&](std::vector<int> ops, int donor) {
    return Flow::floor_product(0, donor, static_cast<int>(ops.size()),
                               [&](int pc) { return ops.at(static_cast<std::size_t>(pc)); }, next);
  };
  const auto reverse = floor({0x61, 0x54, 0x6a, 0x14, 0x12, 0x15, 0x54, 0x34}, 2);
  require(reverse && reverse->factor == 0 && reverse->floor == 7 &&
              floor({0x6a, 0x61, 0x12, 0x15, 0x34}, 0),
          "prove the rounded product in either read order");
  require(!floor({0x6a, 0x6a, 0x12, 0x15, 0x34}, 0) &&
              !floor({0x6a, 0x61, 0x12, 0x15, 0x35}, 0) &&
              !floor({0x6a, 0x0e, 0x61, 0x12, 0x15, 0x34}, 0) &&
              !floor({0x6a, 0x40, 0x61, 0x12, 0x15, 0x34}, 0) &&
              !floor({0x6a, 0x61, 0x12, 0x15, 0x34}, 2),
          "the observed factor must be independent and the raw donor may not escape");
  const auto debit = [&](std::vector<int> ops) {
    return Flow::debit(0, 10, static_cast<int>(ops.size()),
                       [&](int pc) { return ops.at(static_cast<std::size_t>(pc)); }, next);
  };
  require(debit({0x15, 0x54, 0x6a, 0x14, 0x12, 0x11}).has_value(),
          "prove the debit across a different schedule and exchanged product operands");
  require(!debit({0x15, 0x6a, 0x12, 0x14, 0x11}) &&
          !debit({0x15, 0x6b, 0x12, 0x11}) && !debit({0x15, 0x6a, 0x12, 0x40, 0x11}),
          "reject reversed subtraction, a foreign multiplier and an observable store");
  const auto growth = [&](std::vector<int> ops) {
    const auto n = static_cast<int>(ops.size());
    return Flow::union_store(0, n - 1, 8, 1, n,
        [&](int pc) { return ops.at(static_cast<std::size_t>(pc)); }, next);
  };
  require(growth({0x38, 0x48, 0x41, 0x11, 0x57}) == 1 &&
          growth({0x38, 0x41, 0x54, 0x48, 0x14, 0x11, 0x57}) == 3,
          "prove the same union through either store and comparison order");
  require(!growth({0x38, 0x48, 0x14, 0x41, 0x11, 0x57}) &&
          !growth({0x38, 0x41, 0x48, 0x10, 0x57}),
          "both writes must get the union and the guard must consume its difference");

  const auto domain = [](const std::string& argument) {
    const auto tree = parse_program("program Span {\n  state {\n    result: packed\n  }\n"
        "  save(" + argument + ")\n  halt(result)\n"
        "  fn save(n) {\n    result = n\n  }\n}");
    const auto facts = prove_flow_sensitive_call_domains(*tree.v2, {"save"});
    const auto it = facts.find("save");
    return it == facts.end() ? FlowSensitiveCallDomainProof{} : it->second;
  };
  for (int w : {2, 5, 8}) {
    const auto call = domain("grid_wrap(7, " + std::to_string(w) + ")");
    require(call.valid && call.decimal_derivation_exact && call.domain.minimum == 1 &&
                call.domain.maximum == w, "use the proved width, not the default width");
  }
  require(!domain("grid_norm(7, 3)").valid && !domain("grid_norm(9999999, 4)").valid,
          "neither recurring nor rounded quotients certify exact decimal execution");

  const auto score = [](const std::string& expr) {
    return parse_program("program Distance {\n  state {\n    line: packed = 2\n"
                         "    out: packed\n  }\n  out = " + expr + "\n  halt(out)\n}");
  };
  bool rejected = false;
  try {
    (void)score("packed_score(line, 2)");
  } catch (const ParseError& e) {
    rejected = std::string(e.what()).find("explicit center") != std::string::npos;
  }
  require(rejected, "the language must never supply a game-specific default center");
  auto tree = score("packed_score(line, 1, 0.25) + packed_score(line, 2, 0.75)");
  const auto folded = mkpro::core::fold_program_constants(
      *tree.v2, {}, mkpro::core::ConstantFoldMode::Full, true);
  require(folded.centered_packed_scores == 1 && folded.packed_score_center &&
              tree.v2->body.front().expr->find("0.75") != std::string::npos,
          "a different explicit center must not silently reuse the first center");
}

void return_display_paths() {
  const auto trace = [](const std::vector<int>& bytes, bool typed = true) {
    std::vector<MachineItem> items;
    for (const int code : bytes)
      items.push_back(MachineItem::op(code, opcode_by_code(code).name));
    items.back().stop_disposition = StopDisposition::Terminal;
    if (typed)
      items.back().roles.push_back(kTypedDisplayObservationRole);
    const auto graph = build_post_layout_control_flow(items, {.empty_return_target = 1});
    require(graph.proved, "the synthetic return path must be reachable");
    return prove_return_display(items, graph);
  };
  const std::vector<int> direct{0x52, 0x62, 0x68, 0x50};
  const std::vector<int> shifted{0x52, 0x54, 0x68, 0x62, 0x14, 0x50};
  const auto a = trace(direct), b = trace(shifted);
  require(a && b && a->x == 8 && a->y == 2 && b->x == a->x && b->y == a->y &&
          a->stop_item != b->stop_item, "follow the two producers to the actual stop");
  const auto display = [](const std::vector<int>& bytes) {
    emulator::MK61 calc({.angle_mode = "deg"});
    require(calc.load_program(bytes).diagnostics.empty(), "prompt must fit stock ROM");
    calc.set_register("2", "3").set_register("8", "6");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(500, 4).stopped, "return path must stop");
    return std::pair{calc.read_register("X"), calc.read_register("Y")};
  };
  const auto values = display(direct);
  require(values.first.starts_with("6,") && values.second.starts_with("3,") &&
          display(shifted) == values, "two different prompt schedules must agree on ROM");
  require(!trace(direct, false), "a stop without a typed observation is not a prompt proof");
  require(!trace({0x52, 0x62, 0x68, 0x48, 0x50}), "reject a side effect before the stop");
  require(!trace({0x52, 0x61, 0x62, 0x68, 0x50}), "do not lose another stack lane");
  const auto wrong = trace({0x52, 0x68, 0x62, 0x50});
  require(wrong && wrong->x != a->x && wrong->y != a->y,
          "using the same registers in reverse does not establish pair equality");
}

void signed_terminal_continuation() {
  const PostLayoutControlFlowOptions control{.empty_return_target = 1};
  LayoutSearchArtifact root;
  auto& v = root.items;
  const auto op = [&](int c) -> MachineItem& {
    v.push_back(MachineItem::op(c, opcode_by_code(c).name));
    return v.back();
  };
  v.push_back(MachineItem::label("ret"));
  op(0x52);
  op(0x53);
  v.push_back(MachineItem::address(std::string("exit")));
  op(0x69);
  op(0x0b);
  op(0x49);
  v.push_back(MachineItem::label("exit"));
  op(0x69);
  op(0x99).indirect_flow_targets = std::vector<IrTarget>{std::string("ret")};
  op(0x32);
  op(0x0b);
  op(0);
  op(0x50).stop_disposition = StopDisposition::Terminal;
  v.back().roles = {kTypedDisplayObservationRole};
  auto& input = root.preloads.emplace_back();
  input.register_name = "2";
  input.value = "stack.X";
  input.setup_target_name = "selector";
  input.setup_input_values = {0, 3};
  root.preloads.push_back({.register_name = "9", .value = "-DE-2"});
  // A product equivalent to 10^-1 is not sufficient. Compare the exact
  // terminal X:Y and the signed carrier after a return AND a later halt.
  for (const std::string magnitude : {"1E-1", "AE-2", "BE-2", "CE-2", "DE-2"}) {
    auto probe = root;
    probe.preloads.back().value = "-" + magnitude;
    const auto compact = fold_contextual_continuations(probe, control);
    const bool exact = magnitude == "1E-1" || magnitude == "AE-2";
    require(compact.has_value() == exact, "only an exact logarithmic unit may replace sign/negate");
    if (!compact)
      continue;
    require(compact->preloads == probe.preloads && compact->items.size() + 1 == probe.items.size() &&
                compact->items.at(compact->items.size() - 3).opcode == 0x17,
            "a logarithmic terminal needs no spare register");
    emulator::MK61 expected;
    expected.set_register("7", "-1.0").set_register("9", magnitude);
    for (const LayoutSearchArtifact* code : {static_cast<const LayoutSearchArtifact*>(&probe),
                                             &*compact}) {
      std::vector<int> bytes;
      for (const auto& cell : code->items)
        if (cell.kind != MachineItemKind::Label)
          bytes.push_back(cell.kind == MachineItemKind::Address ? 6 : cell.opcode);
      emulator::MK61 calc;
      calc.set_register("9", probe.preloads.back().value);
      require(calc.load_program(bytes).diagnostics.empty(), "load signed orbit on ROM");
      calc.press_sequence({"В/О", "С/П"});
      require(calc.run_until_stable(3000, 8).stopped &&
                  calc.read_register("9") == expected.read_register("9") &&
                  calc.read_register("X") == expected.read_register("0") &&
                  calc.read_register("Y") == expected.read_register("7"),
              "both edges of the orbit must preserve the marker and return context");
    }
    auto bypass = probe;
    bypass.items.insert(bypass.items.end() - 3, MachineItem::label("alternate"));
    require(!fold_contextual_continuations(bypass, control), "do not remove a branch destination");
    auto resumable = probe;
    resumable.items.back().stop_disposition = StopDisposition::Resumable;
    require(!fold_contextual_continuations(resumable, control), "resumption can expose last X");
  }
  const auto folded = fold_signed_terminal_continuation(root, control, {"7"});
  require(folded && folded->items.size() + 1 == root.items.size() &&
              folded->preloads.back().register_name == "8",
          "fold the terminal sign into a free data home, not a reserved selector");
  for (const auto* image : {static_cast<const LayoutSearchArtifact*>(&root), &*folded}) {
    emulator::MK61 calc;
    const auto setup = emit::lowering::compile_setup_program_with_preloads({}, {}, image->preloads, {});
    std::vector<int> bytes;
    for (const auto& step : setup.steps)
      bytes.push_back(step.opcode);
    require(calc.load_program(bytes).diagnostics.empty(), "install the signed continuation words");
    calc.press_sequence({"3", "В/О", "С/П"});
    require(calc.run_until_stable(3000, 8).stopped, "installer did not stop");
    bytes.clear();
    for (const auto& it : image->items)
      if (it.kind != MachineItemKind::Label)
        bytes.push_back(it.kind == MachineItemKind::Address ? 6 : it.opcode);
    require(calc.load_program(bytes).diagnostics.empty(), "load both entry paths");
    calc.press_sequence({"В/О", "С/П"});
    emulator::MK61 expected;
    expected.set_register("9", "DE-2").set_register("8", "-1.0");
    require(calc.run_until_stable(3000, 8).stopped &&
                calc.read_register("9") == expected.read_register("9") &&
                calc.read_register("X") == expected.read_register("0") &&
                calc.read_register("Y") == expected.read_register("8"),
            "the first invocation must return and the second must stop at (0,-1)");
  }
  require(!fold_signed_terminal_continuation(root, control, {"7","8","a","b","c","d","e"}),
          "the standard calculator cannot silently allocate Rf");
  // The only available home is an address register on the other arm.
  // Its incoming contents are dead there, but not on the signed exit.
  const std::set<std::string> only_eight{"7","9","a","b","c","d","e"};
  const auto command = [](int code) { return MachineItem::op(code, opcode_by_code(code).name); };
  auto fork = root;
  auto jump = command(0x88);
  jump.indirect_flow_targets = std::vector<IrTarget>{std::string("other_stop")};
  auto halt = command(0x50);
  halt.stop_disposition = StopDisposition::Terminal;
  halt.roles = {kTypedDisplayObservationRole};
  fork.items.insert(fork.items.begin() + 2,
                    {command(0x62), command(0x5e), MachineItem::address(std::string("signed")),
                     command(7), command(0x48), jump, MachineItem::label("other_stop"), halt,
                     MachineItem::label("signed")});
  const auto shared = fold_signed_terminal_continuation(fork, control, only_eight);
  require(shared && shared->items.size() + 1 == fork.items.size() &&
              shared->preloads.back().register_name == "8",
          "the startup literal and a later independent selector can share a home");
  for (int choice : {0, 3}) {
    std::vector<std::string> reference;
    for (const auto* image : {static_cast<const LayoutSearchArtifact*>(&fork), &*shared}) {
      emulator::MK61 calc;
      std::vector<int> bytes;
      for (const auto& it : image->items) {
        if (it.kind == MachineItemKind::Op)
          bytes.push_back(it.opcode);
        if (it.kind == MachineItemKind::Address)
          bytes.push_back(std::get<std::string>(it.target) == "signed" ? 0x08 : 0x13);
      }
      require(calc.load_program(bytes).diagnostics.empty(), "load the two selector epochs");
      calc.set_register("2", std::to_string(choice)).set_register("9", "-DE-2");
      if (image == &*shared)
        calc.set_register("8", shared->preloads.back().value);
      calc.press_sequence({"В/О", "С/П"});
      require(calc.run_until_stable(3000, 8).stopped, "both selector epochs must stop");
      std::vector<std::string> observed{calc.read_register("X"), calc.read_register("Y"),
                                        calc.read_register("9")};
      if (choice == 0) {
        require(calc.program_counter() == "08", "the initialized selector must reach its own exit");
        observed.push_back(calc.read_register("8"));
      } else {
        require(calc.program_counter() == (image == &*shared ? "18" : "19"),
                "the signed path must take the shortened terminal exit");
      }
      if (reference.empty())
        reference = observed;
      else
        require(reference == observed, "installing a private literal changed a visible result");
    }
  }
  auto exposed = fork;
  exposed.items[5] = command(0x68);
  require(!fold_signed_terminal_continuation(exposed, control, only_eight),
          "an incoming selector value may not be read before the first write");
  auto overwritten = root;
  overwritten.items.insert(overwritten.items.begin() + 2, command(0x48));
  require(!fold_signed_terminal_continuation(overwritten, control, only_eight),
          "a write reaching the terminal read invalidates the initial value");
  auto changed = root;
  changed.items.back().stop_disposition = StopDisposition::Resumable;
  require(!fold_signed_terminal_continuation(changed, control, {}), "resumable terminal exposes Z");
  changed = root;
  changed.items.insert(changed.items.end() - 3, MachineItem::label("side"));
  require(!fold_signed_terminal_continuation(changed, control, {}), "preserve interior entry");
  changed = root;
  changed.preloads.back().value = "0";
  require(!fold_signed_terminal_continuation(changed, control, {}), "a zero sign is not a unit");
}

void translated_fold_proofs() {
  namespace values = mkpro::core::detail::stack_values;
  const auto price = [](const std::vector<int>& ops) -> std::optional<int> {
    values::TranslatedIncrement proof;
    const auto read = [](int r) -> std::optional<values::Value> {
      if (r == 8) return values::exact(values::TranslatedIncrement::precision / 4);
      if (r == 9) return values::exact(values::TranslatedIncrement::precision / 2);
      return {};
    };
    int pc = 0;
    for (const int op : ops)
      if (!proof.step(pc++, op, false, read)) return {};
    return proof.upper();
  };
  const std::vector<int> square{0x15, 0x13, 0x35, 0x68, 0x11, 0x22, 0x10};
  const std::vector<int> product{0x15, 0x13, 0x35, 0x68, 0x14, 0x11,
                                 0x0e, 0x12, 0x14, 0x10};
  const auto bound = price(square);
  require(bound && *bound >= 562500 && *bound < 562530 && price(product) == bound,
          "price either square from producer identity, including machine rounding");
  const auto weighted = price({0x15, 0x13, 0x35, 0x68, 0x11, 0x22, 0x69, 0x12, 0x10});
  require(weighted && *weighted >= 281250 && *weighted < 281280,
          "the scale comes from the actual extra multiplication");
  const auto fraction = price({0x15, 0x13, 0x35, 0x10});
  require(fraction && *fraction >= 1000000 && *fraction < 1000010,
          "a nonnegative contribution needs neither a center nor a square");
  require(!price({0x15, 0x13, 0x35, 0x68, 0x11, 0x10}) &&
              !price({0x15, 0x13, 0x35, 0x67, 0x12, 0x10}) &&
              !price({0x15, 0x13, 0x35, 0x48, 0x10}) &&
              !price({0x15, 0x13, 0x35, 0x0e, 0x10}) &&
              !price({0x15, 0x13, 0x35, 0x10, 0x0e}),
          "reject signed contributions, unknown reads, writes and lost or duplicated carries");

  emulator::MK61 calc;
  for (const auto& leaf : {square, product}) {
    std::vector<int> program{0x64, 0x65, 0x66};
    program.insert(program.end(), leaf.begin(), leaf.end());
    program.push_back(0x50);
    require(calc.load_program(program).diagnostics.empty(), "load translated expression");
    calc.set_register("4", "2").set_register("5", "7").set_register("6", "1");
    calc.set_register("8", "0.25").set_register("b", "2.2025");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(500, 4).stopped &&
                calc.read_register("X") == calc.read_register("b"),
            "ROM: both evaluation orders preserve the contribution and the carry");
  }
}

void projected_argument_proofs() {
  const auto accepts = [](const std::vector<int>& ops) {
    mkpro::core::detail::ProjectedArguments bindings;
    int pc = 0;
    for (const auto op : ops) {
      if (op == 0x53 ? !bindings.project() : !bindings.step(pc, op)) return false;
      ++pc;
    }
    return bindings.binds(2, 9, 8);
  };
  const std::vector<int> ordinary{0x53, 0x49, 0x62, 0x53, 0x48};
  const std::vector<int> reversed{0x62, 0x53, 0x48, 0x14, 0x53, 0x49};
  const std::vector<int> deferred{0x53, 0x62, 0x53, 0x48, 0x14, 0x49};
  require(accepts(ordinary) && accepts(reversed) && accepts(deferred),
          "bind normalized values by input, not by the order of calls or stores");
  require(!accepts({0x53, 0x48, 0x62, 0x53, 0x49}) &&
              !accepts({0x53, 0x49, 0x63, 0x53, 0x48}) &&
              !accepts({0x53, 0x49, 0x62, 0x53, 0x48, 0x0e}) &&
              !accepts({0x53, 0x49, 0x62, 0x53, 0x4a, 0x48}),
          "reject wrong homes, input substitution, changed stack and escaping values");

  emulator::MK61 calc;
  for (const auto& plan : {ordinary, reversed, deferred}) {
    std::vector<int> program{0x61};
    for (const int op : plan) {
      program.push_back(op);
      if (op == 0x53) program.push_back(0x20);
    }
    program.push_back(0x50);
    program.resize(20, 0x54);
    program.insert(program.end(), {0x34, 5, 0x13, 0x35, 1, 0x11, 0x35, 1, 0x10, 5, 0x12, 0x52});
    require(calc.load_program(program).diagnostics.empty(), "load scheduled residue calls");
    calc.set_register("1", "11").set_register("2", "7");
    calc.set_register("8", "0").set_register("9", "0");
    calc.set_register("a", "1").set_register("b", "2");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(500, 4).stopped &&
                calc.read_register("9") == calc.read_register("a") &&
                calc.read_register("8") == calc.read_register("b"),
            "ROM: reordered residue calls deliver both original operands to the right homes");
  }
}

void masked_update_proofs() {
  const auto prove = [](const std::vector<int>& ops) {
    const auto end = static_cast<int>(ops.size());
    return mkpro::core::detail::MaskedUpdate::prove(0, end, end,
        [&](int p) { return p < 0 || p >= end ? -1 : ops[static_cast<std::size_t>(p)]; },
        [](int p) { return p + 1; });
  };
  const std::vector<int> ordinary{0xb1, 0x67, 0x37, 0x35};
  const std::vector<int> spaced{0xb1, 0x54, 0x67, 0x14, 0x14, 0x37, 0x54, 0x35};
  const std::vector<int> different_y{0xb1, 0x67, 0x14, 0x37, 0x35};
  const auto shifted = prove(spaced);
  require(prove(ordinary) && shifted && shifted->mask_read == 2 && shifted->fraction == 7,
          "prove the mask and the retained update independently of offsets");
  require(!prove(different_y) && !prove({0xb1, 0x67, 0x38, 0x35}) &&
              !prove({0xb1, 0x67, 0x49, 0x37, 0x35}) &&
              !prove({0xb1, 0x67, 0x37, 0x34}),
          "the retained Y, mask operation, memory effects and fraction must all agree");

  const auto run = [](const std::vector<int>& body) {
    emulator::MK61 calc;
    std::vector<int> program{0x66};
    program.insert(program.end(), body.begin(), body.end());
    program.push_back(0x50);
    require(calc.load_program(program).diagnostics.empty(), "load masked update");
    calc.set_register("1", "10").set_register("6", "8.125").set_register("7", "8.375");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(500, 4).stopped &&
                calc.read_register("9") == calc.read_register("6"), "ROM: indexed store");
    return std::pair{calc.read_register("X"), calc.read_register("Y")};
  };
  const auto expected = run(ordinary), wrong = run(different_y);
  require(run(spaced) == expected && wrong.first == expected.first && wrong.second != expected.second,
          "ROM: matching fractions do not imply matching division operands");
}

void straight_line_value_proofs() {
  namespace values = mkpro::core::detail::stack_values;
  const auto fetch = [](const std::vector<int>& block) {
    return [&block](int p) {
      return p >= 0 && static_cast<std::size_t>(p) < block.size()
          ? block[static_cast<std::size_t>(p)] : -1;
    };
  };
  // Two implementations of the positive representative of a signed
  // remainder, including the zero -> width case. Neither reads a register.
  for (const int w : {2, 4}) {
    const std::vector<int> a{0x34, w, 0x13, 0x35, 1, 0x11, 0x35, 1, 0x10, w, 0x12, 0x52};
    std::vector<int> b{0x34, w, 0x13, 0x35, 1, 0x14, 0x11, 0x35, 1, 0x14, 0x11, w, 0x12, 0x52};
    require(values::signed_residue(0, w, fetch(a)) == 11 &&
            values::signed_residue(0, w, fetch(b)) == 13,
            "equivalent residue blocks must not depend on length or subtraction order");
    b[7] = 0x34;
    require(values::signed_residue(0, w, fetch(b)) < 0, "integer extraction is not fraction");
    b[7] = 0x35;
    b.insert(b.end() - 1, 0x0e);
    require(values::signed_residue(0, w, fetch(b)) < 0, "preserve lanes below the remainder");
    const std::vector<int> wrong{0x34, w, 0x13, 0x35, 1, 0x10, 0x35, w, 0x12, 0x52};
    require(values::signed_residue(0, w, fetch(wrong)) < 0, "zero is not its positive alias");
  }

  const auto read = [](int r) -> std::optional<values::Value> {
    if (r != 7)
      return {};
    return values::Value{values::Kind::Bounded, 0, values::scale};
  };
  const std::vector<int> square{0x13, 0x35, 0x67, 0x11, 0x22, 0x10, 0x52};
  std::vector<int> product{0x13, 0x35, 0x67, 0x14, 0x11, 0x0e, 0x12, 0x10, 0x52};
  require(values::bounded_carry(0, fetch(square), read) == 6 &&
          values::bounded_carry(0, fetch(product), read) == 8,
          "prove the envelope of either square from producer identity");
  product[5] = 0x67;
  require(values::bounded_carry(0, fetch(product), read) < 0,
          "multiplication of distinct values need not be nonnegative");
  product[5] = 0x0e;
  product[2] = 0x68;
  require(values::bounded_carry(0, fetch(product), read) < 0, "no bound on a mutable read");
  product[2] = 0x37;
  require(values::bounded_carry(0, fetch(product), read) < 0, "no random inputs in pure leaves");
}

void joint_selector_relocation() {
  LayoutSearchArtifact root;
  const auto op = [&](int c) -> MachineItem& {
    root.items.push_back(MachineItem::op(c, opcode_by_code(c).name));
    return root.items.back();
  };
  op(0xa7).indirect_flow_targets = std::vector<IrTarget>{std::string("first")};
  op(0xa8).indirect_flow_targets = std::vector<IrTarget>{std::string("second")};
  op(0x50).stop_disposition = StopDisposition::Terminal;
  root.items.push_back(MachineItem::label("first"));
  op(0x61);
  op(0x52);
  root.items.push_back(MachineItem::label("second"));
  op(0x62);
  op(0x10);
  op(0x52);
  root.preloads = {{.register_name = "7", .value = "3"}, {.register_name = "8", .value = "5"}};
  const PostLayoutControlFlowOptions control{.empty_return_target = 1};
  const auto graph = build_post_layout_control_flow(root.items, control);
  require(graph.proved, "two-call source graph must be complete");
  const std::map<int, int> targets{{7, 4}, {8, 6}};
  const auto moved = relocate_stable_flow_words(root, graph, targets);
  require(moved && moved->at(0).value == "4" && moved->at(1).value == "6" &&
          root.preloads[0].value == "3" && root.preloads[1].value == "5",
          "rebind both callers without changing the source image");
  const auto run = [](std::vector<int> bytes, const std::vector<PreloadReport>& words) {
    emulator::MK61 calc({.angle_mode = "deg"});
    calc.load_program(bytes);
    calc.set_register("1", "3").set_register("2", "6");
    for (const auto& w : words)
      calc.set_register(w.register_name, w.value);
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(500, 4).stopped, "relocated calls must return to the stop");
    return calc.read_register("X");
  };
  std::vector<int> bytes{0xa7, 0xa8, 0x50, 0x61, 0x52, 0x62, 0x10, 0x52};
  const auto original = run(bytes, root.preloads);
  bytes.insert(bytes.begin() + 3, 0x54);
  require(original.find('9') != std::string::npos && run(bytes, *moved) == original,
          "relocated subroutines must return the same sum on ROM");
  root.preloads[1].value = "6";
  require(!relocate_stable_flow_words(root, graph, targets) && root.preloads[0].value == "3",
          "a stale second address must fail the entire transaction");
  root.preloads[1].value = "5";
  root.items[4] = MachineItem::op(0x68, opcode_by_code(0x68).name);
  const auto observed = build_post_layout_control_flow(root.items, control);
  require(observed.proved, "observed address must have a complete source graph");
  require(!relocate_stable_flow_words(root, observed, targets),
          "the address is also an observable operand of the sum");
}

void constrained_placements() {
  using mkpro::core::detail::PlacementWindow;
  using mkpro::core::detail::visit_chain_placements;
  using mkpro::core::detail::visit_home_assignments;

  // Independent reference for complete order, tie order, and offsets.
  std::vector<PlacementWindow> small{{2}, {3}, {1}, {2}, {1}};
  require(small[0].constrain(0, 0, 0) && small[1].constrain(1, 4, 7) &&
          small[2].constrain(0, 3, 8), "valid chain constraints");
  auto impossible = small[1];
  require(!impossible.constrain(0, 0, 1), "inconsistent pins must not replace each other");
  std::vector<std::vector<std::size_t>> reference, actual;
  std::vector<std::size_t> permutation{0, 1, 2, 3, 4};
  do {
    int pc = 0;
    bool ok = true;
    for (auto block : permutation) {
      if (block == 0 && pc != 0) ok = false;
      if (block == 1 && (pc + 1 < 4 || pc + 1 > 7)) ok = false;
      if (block == 2 && pc < 3) ok = false;
      pc += small[block].width;
    }
    if (ok) reference.push_back(permutation);
  } while (std::next_permutation(permutation.begin(), permutation.end()));
  std::size_t effort = 256;
  visit_chain_placements(small, effort, [&](const auto& order, const auto&) {
    actual.push_back(order);
    return false;
  });
  require(!reference.empty() && actual == reference, "lost or reordered feasible placements");

  // Add seven independent samples, square the sum, then stop. Execute
  // nine chains in a different order from their physical layout. Eight
  // immutable address words, not the group numbers, select the edges.
  std::vector<PlacementWindow> blocks{{2}, {3}, {3}, {3}, {3}, {3}, {3}, {2}, {1}};
  const std::vector<std::size_t> order{0, 5, 7, 1, 4, 8, 6, 3, 2};
  std::vector<int> destinations;
  int end = 0;
  for (auto block : order) {
    const auto offset = blocks[block].width - 1;
    require(blocks[block].constrain(offset, end + offset, end + offset), "pin interior cell");
    if (block) destinations.push_back(end);
    end += blocks[block].width;
  }
  std::vector<int> image;
  const auto emit = [&](const auto& placed, const auto& start) {
    require(placed == order, "pinned block changed position");
    std::vector<std::vector<bool>> choices(8, std::vector<bool>(8));
    for (std::size_t g = 0; g < 8; ++g)
      for (std::size_t h = 0; h < 8; ++h)
        choices[g][h] = start[g + 1] == destinations[h];
    auto conflict = choices;
    conflict[1] = conflict[0];
    require(!visit_home_assignments(conflict, [](const auto&) { return true; }),
            "two distinct flows cannot both use the same sole selector");
    return visit_home_assignments(choices, [&](const auto& homes) {
      for (const auto block : placed) {
        if (block < 7) {
          image.push_back(0x60 + static_cast<int>(block));
          if (block != 0) image.push_back(0x10);
        } else {
          image.push_back(block == 7 ? 0x22 : 0x50);
        }
        if (block < 8) image.push_back(0x87 + static_cast<int>(homes[block]));
      }
      return true;
    });
  };
  effort = blocks.size();
  require(!visit_chain_placements(blocks, effort, emit) && image.empty(),
          "a partial placement cannot be delivered");
  effort = blocks.size() + 1;
  require(visit_chain_placements(blocks, effort, emit) && static_cast<int>(image.size()) == end,
          "fixed long layout should cost one prefix per block");
  emulator::MK61 calc;
  require(calc.load_program(image).diagnostics.empty(), "load indirect sample reduction");
  for (int i = 0; i < 7; ++i) calc.set_register(std::to_string(i), std::to_string(i + 1));
  for (std::size_t h = 0; h < destinations.size(); ++h)
    calc.set_register(std::string(1, "789abcde"[h]), std::to_string(destinations[h]));
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(1200, 6).stopped && calc.read_register("X") == "784,",
          "ROM: selectors must visit every sample once before squaring");

  // A feasible coloring can still fail a later CFG or stack proof.
  std::size_t tried = 0;
  require(visit_home_assignments({{true, true}, {true, true}}, [&](const auto& homes) {
            ++tried;
            return homes.front() == 1;
          }) && tried == 2, "a rejected first matching must not hide a second one");
}

void exercise() {
  constrained_placements();
  translated_fold_proofs();
  projected_argument_proofs();
  masked_update_proofs();
  straight_line_value_proofs();
  joint_selector_relocation();
  mixed_counter_wrap();
  retained_terminal_observation();
  guarded_copy_scheduling();
  selection_value_proofs();
  indexed_flow_and_explicit_scores();
  return_display_paths();
  exact_integral_setup_literals();
  signed_terminal_continuation();
  contextual_continuations();
  sign_orbit_control();
  signed_raw_installation();
  signed_address_projections();
  shared_projection_calls();
  select_weight_scale();
  placed_continuations();
  fractional_projections();
  joint_reduction();
  shared_weight_and_reduction();
  degree_probe();
  shared_decimal_return();
  two_choice_installation();
  const PostLayoutControlFlowOptions ctrl{.empty_return_target = 1};
  const auto apply = [&](const LayoutSearchArtifact& input, bool fixed = true) {
    return project_unit_selector_layout(input, ctrl, CompileOptions{}, fixed);
  };
  for (int target : {45, 64, 69, 90})
    for (int sign : {-1, 1}) {
      auto root = sample(sign, target);
      const auto out = apply(root);
      require(out && out->items.size() + 1 == root.items.size(), "one unit projection cell");
      rom(root, sign, target + 2);
      rom(*out, sign, target + 1);
      require(!apply(root, false), "no fixed DEG contract");
    }
  require(!apply(sample(0, 45)) && !apply(sample(2, 90)), "not a signed unit");
  require(!apply(sample(1, 63)), "not a proved destination");
  require(!apply(sample(-1, 45, 0)), "displaced accumulator is visible");
  auto unknown = sample(1, 64);
  unknown.preloads.clear();
  require(!apply(unknown), "unconstrained register");
  auto alias = sample(1, 45);
  alias.items.at(5) = MachineItem::op(0x6b, opcode_by_code(0x6b).name);
  require(!apply(alias), "selector also used as data");
  auto hidden = sample(1, 90);
  hidden.items.at(6) = MachineItem::op(0x0f, opcode_by_code(0x0f).name);
  require(!apply(hidden), "live X1");
  auto entry = sample(1, 45);
  entry.items.insert(entry.items.begin() + 3, MachineItem::label("alternate"));
  require(!apply(entry), "second digit can be addressed directly");

  const auto exact = multi_entry(105);
  const auto folded = close_wrapping_return(exact, ctrl);
  require(folded && folded->items.size() + 1 == exact.items.size(),
          "two distinct return frames must wrap");
  rom(*folded, 0, 6);
  require(!close_wrapping_return(multi_entry(104), ctrl) &&
              !close_wrapping_return(multi_entry(106), ctrl),
          "wrap only at physical limit");
  auto expanded = ctrl;
  expanded.address_space_model = AddressSpaceModel::Mk61SMiniExpanded;
  require(!close_wrapping_return(exact, expanded), "stock wrap is not a miniature expanded wrap");
  auto observed = exact;
  observed.items.insert(observed.items.end() - 1, MachineItem::label("caller"));
  require(!close_wrapping_return(observed, ctrl), "explicit return has a separate entry");
  auto wrong = exact;
  wrong.items.front() = MachineItem::op(0x54, opcode_by_code(0x54).name);
  require(!close_wrapping_return(wrong, ctrl), "wrong physical zero");
}
} // namespace
int main() {
  try {
    exercise();
    std::cout << "unit_selector_layout: ok\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
