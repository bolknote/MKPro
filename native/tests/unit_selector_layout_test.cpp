#include "mkpro/core/selector_vacancy_layout.hpp"
#include "mkpro/core/emit/lowering/proc_raw_setup.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/unit_selector_layout.hpp"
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
  calc.set_register("7", std::to_string(sign));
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

void exercise() {
  shared_decimal_return();
  two_choice_installation();
  const PostLayoutControlFlowOptions ctrl{.empty_return_target = 1};
  const auto apply = [&](const LayoutSearchArtifact& input, bool fixed = true) {
    return project_unit_selector_layout(input, ctrl, CompileOptions{}, fixed);
  };
  for (int target : {45, 64, 90})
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
