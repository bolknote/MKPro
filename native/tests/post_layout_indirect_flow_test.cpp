#include "mkpro/core/compiler_static_proof_gate.hpp"
#include "mkpro/core/compiler.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/late_bound_decimal_selector.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"
#include "mkpro/core/passes/preloaded_indirect_flow.hpp"
#include "mkpro/core/post_layout_indirect_flow.hpp"
#include "mkpro/core/super_dark_layout.hpp"
#include "mkpro/core/terminal_cyclic_layout.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

namespace mkpro::tests {

namespace {

MachineItem digit() {
  return MachineItem::op(0x00, "0");
}

MachineItem terminal_stop() {
  MachineItem item = MachineItem::op(0x50, "С/П");
  item.stop_disposition = StopDisposition::Terminal;
  return item;
}

MachineItem resumable_stop() {
  MachineItem item = MachineItem::op(0x50, "С/П");
  item.stop_disposition = StopDisposition::Resumable;
  return item;
}

MachineItem stop_tail_loop_back() {
  MachineItem item = MachineItem::op(0x8b, "К БП b");
  item.indirect_flow_targets = std::vector<IrTarget>{std::string("base")};
  return item;
}

std::vector<MachineItem> jump(const std::string& target) {
  return {
      MachineItem::op(0x51, "БП"),
      MachineItem::address(target),
  };
}

std::vector<MachineItem> jump_address(int target) {
  return {
      MachineItem::op(0x51, "БП"),
      MachineItem::address(target),
  };
}

std::vector<MachineItem> call(const std::string& target) {
  return {
      MachineItem::op(0x53, "ПП"),
      MachineItem::address(target),
  };
}

std::vector<MachineItem> cjump(const std::string& target) {
  return {
      MachineItem::op(0x5e, "F x=0"),
      MachineItem::address(target),
  };
}

std::vector<MachineItem> program_with_backward_jump(int filler_cells) {
  std::vector<MachineItem> items = {MachineItem::label("top")};
  for (int index = 0; index < filler_cells; ++index)
    items.push_back(digit());
  const std::vector<MachineItem> branch = jump("top");
  items.insert(items.end(), branch.begin(), branch.end());
  return items;
}

std::vector<MachineItem> super_dark_address_overlay_program() {
  std::vector<MachineItem> items = jump("site");
  items.push_back(MachineItem::label("continuation"));
  const std::vector<MachineItem> continuation = jump("done");
  items.insert(items.end(), continuation.begin(), continuation.end());
  for (int index = 0; index < 45; ++index) {
    if (index < 7) {
      const std::string name =
          index == 0 ? "8" : index == 1 ? "9"
                                          : std::string(1, static_cast<char>('a' + index - 2));
      items.push_back(MachineItem::op(0x48 + index, "X->П " + name));
    } else {
      items.push_back(MachineItem::op(0x0d, "Cx"));
    }
  }
  items.push_back(MachineItem::label("entry"));
  items.push_back(MachineItem::op(0x07, "7"));
  std::vector<MachineItem> return_to_continuation = jump("continuation");
  return_to_continuation.front().raw = true;
  items.insert(items.end(), return_to_continuation.begin(), return_to_continuation.end());
  items.push_back(MachineItem::label("site"));
  const std::vector<MachineItem> enter = jump("entry");
  items.insert(items.end(), enter.begin(), enter.end());
  items.push_back(MachineItem::label("done"));
  items.push_back(terminal_stop());
  return items;
}

std::vector<MachineItem> error_padding_overlay_program() {
  std::vector<MachineItem> items = call("helper_return");
  MachineItem error = MachineItem::op(0x29, "К ÷");
  error.stop_disposition = StopDisposition::Resumable;
  items.push_back(std::move(error));
  MachineItem padding = MachineItem::op(0x54, "К НОП");
  padding.roles.push_back(kResumableErrorPaddingRole);
  items.push_back(std::move(padding));
  items.push_back(MachineItem::op(0x40, "X->П 0"));
  MachineItem stop = MachineItem::op(0x50, "С/П");
  stop.stop_disposition = StopDisposition::Terminal;
  items.push_back(std::move(stop));
  items.push_back(MachineItem::label("helper_return"));
  items.push_back(MachineItem::op(0x52, "В/О"));
  return items;
}

std::vector<int> resolved_opcodes(const std::vector<MachineItem>& items) {
  const ResolvedProgram resolved = resolve_machine_items(items);
  std::vector<int> opcodes;
  opcodes.reserve(resolved.steps.size());
  for (const ResolvedStep& step : resolved.steps)
    opcodes.push_back(step.opcode);
  return opcodes;
}

} // namespace

void resumable_overlay_return_contract() {
  const auto observe = [](const std::vector<MachineItem>& items, bool resume) {
    emulator::MK61 calc;
    require(calc.load_program(resolved_opcodes(items)).diagnostics.empty(),
            "resumable overlay fixture must load");
    calc.set_register("5", "99").set_register("8", "99").set_register("x", "0")
        .set_register("y", "13").set_register("z", "17").set_register("t", "19");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(600, 5).stopped, "overlay fixture must reach its first stop");
    if (resume) {
      calc.input_number("7", true).press("С/П");
      require(calc.run_until_stable(600, 5).stopped, "called prompt must resume and return");
    }
    require(std::stod(calc.read_register("x")) == 99,
            "caller continuation recall must remain executable after the callee returns");
    std::vector<std::string> values;
    for (const auto* name : {"x", "y", "z", "t", "x1"})
      values.push_back(calc.read_register(name));
    calc.press(".");
    values.push_back(calc.display_text());
    return values;
  };

  auto items = call("helper");
  items.push_back(MachineItem::label("continuation"));
  items.push_back(MachineItem::op(0x65, "recall 5"));
  items.push_back(terminal_stop());
  while (core::machine_cell_count(items) < 66)
    items.push_back(MachineItem::op(0x54, "nop"));
  items.push_back(MachineItem::label("helper"));
  const auto prompt = items.size();
  items.push_back(resumable_stop());
  items.push_back(MachineItem::op(0x52, "return"));
  const auto unchanged = core::optimize_post_layout_address_code_overlay(items);
  require(unchanged.applied == 0 &&
              observe(items, true) == observe(unchanged.items, true),
          "a resumable callee must not make its caller continuation disposable");

  auto terminal = items;
  terminal.at(prompt) = terminal_stop();
  require(core::optimize_post_layout_address_code_overlay(terminal).applied == 1,
          "a genuinely terminal callee may still admit its proved address/code overlay");
  // The shortened image, not its input, must fit before a physical operand
  // may double as code in the exact terminal-reachability candidate.
  CompileOptions exact;
  exact.exact_terminal_dead_code_elimination = true;
  auto boundary = terminal;
  while (core::machine_cell_count(boundary) < 106)
    boundary.push_back(MachineItem::op(0x54, "nop"));
  const auto fits = core::optimize_post_layout_address_code_overlay(boundary, {}, exact);
  require(fits.applied == 1 && core::machine_cell_count(fits.items) == 105,
          "an overlay that brings the whole program into memory is legal");
  boundary.push_back(MachineItem::op(0x54, "nop"));
  const auto oversized = core::optimize_post_layout_address_code_overlay(boundary, {}, exact);
  require(oversized.applied == 0 && core::machine_cell_count(oversized.items) == 107 &&
              oversized.optimizations.empty(),
          "a logical image must retain its independent executable instruction");
  auto unknown = items;
  unknown.at(prompt).stop_disposition = StopDisposition::Unknown;
  require(core::optimize_post_layout_address_code_overlay(unknown).applied == 0,
          "an unknown stop must not acquire a no-return proof");

  auto cycle = call("branch");
  cycle.push_back(MachineItem::label("first_continuation"));
  cycle.push_back(MachineItem::op(0x54, "nop"));
  const auto second = call("back_edge");
  cycle.insert(cycle.end(), second.begin(), second.end());
  cycle.push_back(MachineItem::label("second_continuation"));
  cycle.push_back(MachineItem::op(0x68, "recall 8"));
  cycle.push_back(terminal_stop());
  while (core::machine_cell_count(cycle) < 66)
    cycle.push_back(MachineItem::op(0x54, "nop"));
  cycle.push_back(MachineItem::label("branch"));
  const auto branch = cjump("back_edge");
  cycle.insert(cycle.end(), branch.begin(), branch.end());
  cycle.push_back(MachineItem::op(0x52, "return"));
  cycle.push_back(MachineItem::label("back_edge"));
  const auto back = jump("branch");
  cycle.insert(cycle.end(), back.begin(), back.end());
  const auto cyclic = core::optimize_post_layout_address_code_overlay(cycle);
  require(cyclic.applied == 0 && observe(cycle, false) == observe(cyclic.items, false),
          "a visited back edge must not cache a false no-return result for a later caller");
}

void overlaid_selector_annotation_contract() {
  auto consumer = MachineItem::op(0xa7, "indirect call");
  consumer.indirect_flow_targets = std::vector<IrTarget>{std::string("helper")};
  consumer.comment = "call; preloaded R7=40 indirect-target=40 shifted-forward indirect flow";
  std::vector<MachineItem> items{consumer, terminal_stop()};
  while (core::machine_cell_count(items) < 38)
    items.push_back(MachineItem::op(0x54, "nop"));
  const auto owner = jump("target");
  items.insert(items.end(), owner.begin(), owner.end());
  items.push_back(MachineItem::label("helper"));
  items.push_back(MachineItem::op(0x54, "nop"));
  items.push_back(MachineItem::op(0x52, "return"));
  while (core::machine_cell_count(items) < 55)
    items.push_back(MachineItem::op(0x54, "nop"));
  items.push_back(MachineItem::label("target"));
  items.push_back(terminal_stop());
  const std::vector<PreloadReport> preloads{{.register_name = "7", .value = "40"}};
  const auto result = core::optimize_post_layout_address_code_overlay(items, preloads);
  require(result.applied == 1 && result.preloads.front().value == "39" &&
              result.items.front().comment.has_value() &&
              result.items.front().comment->find("preloaded R7=39 indirect-target=39") !=
                  std::string::npos &&
              core::build_post_layout_control_flow(result.items).proved,
          "overlay retargeting must refresh delivered selectors and operand-entry annotations");
  std::vector<std::vector<std::string>> observed;
  for (const bool after : {false, true}) {
    emulator::MK61 calc;
    const auto& image = after ? result.items : items;
    require(calc.load_program(resolved_opcodes(image)).diagnostics.empty(),
            "selector overlay image must load");
    calc.set_register("7", after ? "39" : "40").set_register("x", "11")
        .set_register("y", "13").set_register("z", "17").set_register("t", "19");
    calc.press_sequence({"В/О", "С/П"});
    require(calc.run_until_stable(600, 5).stopped, "operand-entry call must return to its caller");
    std::vector<std::string> values;
    for (const auto* name : {"x", "y", "z", "t", "x1"})
      values.push_back(calc.read_register(name));
    calc.press(".");
    values.push_back(calc.display_text());
    observed.push_back(std::move(values));
  }
  require(observed.at(0) == observed.at(1),
          "selector retargeting must preserve stack, X1, X2 and the helper return");
}

void post_layout_indirect_flow_matches_typescript_contract() {
  resumable_overlay_return_contract();
  overlaid_selector_annotation_contract();

  {
    const auto indirect = [](int opcode, const std::string& target) {
      MachineItem item = MachineItem::op(opcode, "indirect jump");
      item.indirect_flow_targets = std::vector<IrTarget>{target};
      return item;
    };
    const std::vector<MachineItem> program{
        MachineItem::label("entry"), MachineItem::op(0x60, "recall 0"),
        MachineItem::op(0x5e, "F x=0"), MachineItem::address("shim"),
        MachineItem::op(0x5c, "F x<0"), MachineItem::address("tail"),
        MachineItem::label("base"), resumable_stop(), indirect(0x87, "entry"),
        MachineItem::label("shim"), indirect(0x88, "base"),
        MachineItem::label("tail"), digit(), resumable_stop(), indirect(0x87, "entry"),
    };
    const std::vector<PreloadReport> preloads{
        {.register_name = "7", .value = "0"},
        {.register_name = "8", .value = "5"},
    };
    const auto result = core::optimize_post_layout_stop_tail_reuse(program, preloads);
    require(result.applied == 1 &&
                core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "a rejected shim candidate must not starve an independent proved stop-tail merge");
    require(result.items.at(2).opcode == 0x5e &&
                result.items.at(3).kind == MachineItemKind::Address &&
                std::get<std::string>(result.items.at(3).target) == "shim",
            "continuing the search must not relax the rejected branch's proof");
    const auto tail = std::find_if(result.items.begin(), result.items.end(),
                                  [](const MachineItem& item) {
      return item.kind == MachineItemKind::Label && item.name == "tail";
    });
    require(tail != result.items.end() && std::distance(tail, result.items.end()) >= 3 &&
                (tail + 2)->opcode == 0x88,
            "the independent zero tail should reuse the existing stop selector");

    const auto observe = [](const std::vector<MachineItem>& items) {
      const auto image = resolve_machine_items(items);
      require(image.diagnostics.empty(), "stop-tail starvation fixture must resolve");
      std::vector<int> bytes;
      for (const auto& step : image.steps)
        bytes.push_back(step.opcode);
      emulator::MK61 calculator;
      require(calculator.load_program(bytes).diagnostics.empty(), "stop-tail fixture must load");
      calculator.set_register("7", "0");
      calculator.set_register("8", "5");
      calculator.press("В/О");
      std::vector<std::string> observations;
      for (const std::string input : {"0", "3", "-7", "0"}) {
        calculator.set_register("0", input);
        calculator.press("С/П");
        require(calculator.run_until_stable(1000, 8).stopped,
                "each reused stop must remain resumable");
        for (const std::string reg : {"X", "Y", "Z", "T", "X1"})
          observations.push_back(calculator.read_register(reg));
        calculator.press(".");
        observations.push_back(calculator.display_text());
      }
      return observations;
    };
    require(observe(program) == observe(result.items),
            "skipping an unproved candidate must preserve resumptions, data stack, X1 and X2");

    auto terminal = program;
    terminal.at(13).stop_disposition = StopDisposition::Terminal;
    require(core::optimize_post_layout_stop_tail_reuse(terminal, preloads).applied == 0,
            "a terminal stop must not borrow a resumable stop's continuation");
    auto unknown = program;
    unknown.at(7).stop_disposition = StopDisposition::Unknown;
    require(core::optimize_post_layout_stop_tail_reuse(unknown, preloads).applied == 0,
            "a stop with an unknown continuation cannot become a reuse base");
    auto clobbered = program;
    clobbered.at(1) = MachineItem::op(0x48, "overwrite selector");
    require(core::optimize_post_layout_stop_tail_reuse(clobbered, preloads).applied == 0,
            "a stale preload must not prove the added stop-tail selector consumer");
  }

  {
    const auto settings = [](int target) {
      CompileOptions options;
      options.preloaded_indirect_flow = true;
      options.dual_use_constant_indirect_flow = true;
      options.forward_indirect_flow = true;
      options.aggressive_post_layout_indirect_flow = true;
      for (const std::string reg : {"7", "8", "9", "a", "b", "c", "d", "e"})
        options.preloaded_constant_registers[reg] = "23";
      options.preloaded_constant_registers["e"] = std::to_string(target);
      return options;
    };
    const auto indirect = [](const std::string& label) {
      auto op = MachineItem::op(0x8e, "indirect jump");
      op.indirect_flow_targets = std::vector<IrTarget>{label};
      return op;
    };
    const auto observe = [](const std::vector<MachineItem>& items,
                            const CompileOptions& options,
                            const std::vector<PreloadReport>& preloads,
                            const std::string& input, int phases) {
      emulator::MK61 calc;
      require(calc.load_program(resolved_opcodes(items)).diagnostics.empty(),
              "selector identity fixture must load");
      for (const auto& [reg, value] : options.preloaded_constant_registers)
        calc.set_register(reg, value);
      for (const auto& preload : preloads)
        calc.set_register(preload.register_name, preload.value);
      calc.set_register("1", "314");
      calc.set_register("X", input);
      calc.set_register("Y", "17");
      calc.set_register("Z", "19");
      calc.set_register("T", "23");
      std::vector<std::string> observations;
      for (int phase = 0; phase < phases; ++phase) {
        if (phase == 0)
          calc.press_sequence({"\u0412/\u041e", "\u0421/\u041f"});
        else {
          calc.input_number(input, true);
          calc.press("\u0421/\u041f");
        }
        require(calc.run_until_stable(500, 6).stopped,
                "selector identity fixture must reach its next stop");
        observations.push_back(calc.display_text());
        for (const std::string reg : {"X", "Y", "Z", "T", "X1"})
          observations.push_back(calc.read_register(reg));
      }
      calc.press("\u0412\u041f");
      observations.push_back(calc.display_text());
      return observations;
    };
    for (const int padding : {2, 5}) {
      auto error = MachineItem::op(0x29, "error");
      error.stop_disposition = StopDisposition::Terminal;
      std::vector<MachineItem> original{
          MachineItem::op(0x5e, "conditional"), MachineItem::address("second"),
          indirect("first")};
      for (int i = 0; i < padding; ++i)
        original.push_back(MachineItem::op(0x54, "nop"));
      original.push_back(MachineItem::label("first"));
      original.push_back(error);
      original.push_back(MachineItem::label("second"));
      original.push_back(MachineItem::op(0x61, "recall 1"));
      original.push_back(terminal_stop());
      const auto options = settings(padding + 3);
      const auto result = core::optimize_post_layout_indirect_flow(original, options, 0);
      require(result.applied == 0,
              "a fixed-point alias must not steal an immutable selector from another identity");
      for (const std::string input : {"0", "1", "-1"})
        require(observe(original, options, {}, input, 1) ==
                    observe(result.items, options, result.preloads, input, 1),
                "immutable target identity must preserve both branches, stack and hidden X2");
      auto incorrect = original;
      incorrect.front() = MachineItem::op(0xee, "unproved shared selector");
      incorrect.erase(incorrect.begin() + 1);
      require(observe(original, options, {}, "0", 1) !=
                  observe(incorrect, options, {}, "0", 1),
              "the ROM counterexample must distinguish error from the neighbouring payload");
    }
    auto pause = MachineItem::op(0x50, "stop");
    pause.stop_disposition = StopDisposition::Resumable;
    const std::vector<MachineItem> original{
        MachineItem::label("head"), MachineItem::op(0x61, "recall 1"), pause,
        MachineItem::op(0x5e, "conditional"), MachineItem::address("head"),
        indirect("head")};
    const auto options = settings(0);
    const auto result = core::optimize_post_layout_indirect_flow(original, options, 0);
    require(result.applied == 1 &&
                core::machine_cell_count(result.items) + 1 == core::machine_cell_count(original),
            "sharing a selector whose existing target does not move must remain profitable");
    for (const std::string input : {"0", "1"})
      require(observe(original, options, {}, input, 2) ==
                  observe(result.items, options, result.preloads, input, 2),
              "safe selector sharing must preserve both resumable continuations");
  }

  {
    const auto constant_options = [](const std::string& value) {
      CompileOptions result;
      result.preloaded_indirect_flow = true;
      result.dual_use_constant_indirect_flow = true;
      result.forward_indirect_flow = true;
      result.aggressive_post_layout_indirect_flow = true;
      for (const std::string reg : {"7", "8", "9", "a", "b", "c", "d", "e"})
        result.preloaded_constant_registers[reg] = "23";
      result.preloaded_constant_registers["a"] = value;
      return result;
    };
    const auto observe = [](const std::vector<MachineItem>& program,
                            const CompileOptions& options, int phases) {
      emulator::MK61 calc;
      require(calc.load_program(resolved_opcodes(program)).diagnostics.empty(),
              "constant-selector ROM program must load");
      for (const auto& [reg, value] : options.preloaded_constant_registers)
        calc.set_register(reg, value);
      calc.set_register("X", "17");
      calc.set_register("Y", "29");
      calc.set_register("Z", "31");
      calc.set_register("T", "43");
      calc.press("В/О");
      std::vector<std::string> observations;
      for (int phase = 0; phase < phases; ++phase) {
        calc.press("С/П");
        require(calc.run_until_stable(2000, 6).stopped,
                "constant-selector ROM continuation must stop");
        // Every stop follows recall a, so X observes the literal value.
        // Integer indirect write-back may pad its raw mantissa without
        // changing that value; indirect_addressing_test.cpp separately
        // checks exact stored words against the ROM.
        for (const std::string reg : {"X", "Y", "Z", "T", "X1"})
          observations.push_back(calc.read_register(reg));
        calc.press("ВП");
        observations.push_back(calc.display_text());
      }
      return observations;
    };
    auto pause = MachineItem::op(0x50, "stop");
    pause.stop_disposition = StopDisposition::Resumable;
    const std::vector<MachineItem> backward{
        MachineItem::label("head"), MachineItem::op(0x6a, "recall a"), pause,
        MachineItem::op(0x51, "jump"), MachineItem::address(0)};
    for (const std::string value : {"-5E-1", "1E3", "-2E-7", "2E-7", "0.25"}) {
      const bool preserves = value == "-5E-1" || value == "1E3";
      const CompileOptions settings = constant_options(value);
      const auto early = core::passes::run_preloaded_indirect_flow(
          raise_machine_to_ir(backward), {.options = settings});
      require(early.applied == (preserves ? 1 : 0),
              "IR constant dual use must require value-preserving write-back: " + value);
      const auto late = core::optimize_post_layout_indirect_flow(backward, settings, 0);
      const bool through_a = std::any_of(late.items.begin(), late.items.end(),
          [](const auto& item) {
            return item.kind == MachineItemKind::Op && item.opcode == 0x8a;
          });
      require(through_a == preserves,
              "post-layout backward dual use must reject destructive constants: " + value);
      require(observe(backward, settings, 3) == observe(late.items, settings, 3),
              "repeated dual-use loops must preserve data, stack and hidden X2: " + value);
    }

    std::vector<MachineItem> forward{
        MachineItem::label("main"), MachineItem::op(0x51, "jump"),
        MachineItem::address("target")};
    for (int filler = 0; filler < 6; ++filler)
      forward.push_back(MachineItem::op(0x0d, "clear"));
    forward.push_back(MachineItem::label("target"));
    forward.push_back(MachineItem::op(0x6a, "recall a"));
    forward.push_back(terminal_stop());
    for (const std::string value : {"7", "4.1200076E-4", "-4.1200076E-4"}) {
      const CompileOptions settings = constant_options(value);
      const auto result = core::optimize_post_layout_indirect_flow(forward, settings, 0);
      const bool through_a = std::any_of(result.items.begin(), result.items.end(),
          [](const auto& item) {
            return item.kind == MachineItemKind::Op && item.opcode == 0x8a;
          });
      require(through_a == (value == "7"),
              "fixed-point forward dual use must prove the final data word: " + value);
      require(observe(forward, settings, 1) == observe(result.items, settings, 1),
              "forward fixed-point flow must preserve the observed constant: " + value);
      if (value != "7") {
        auto destructive = forward;
        destructive.at(1) = MachineItem::op(0x8a, "unproved indirect jump");
        destructive.erase(destructive.begin() + 2);
        require(observe(forward, settings, 1) != observe(destructive, settings, 1),
                "ROM must independently reject address-only constant reuse: " + value);
      }
    }
  }
  {
    const auto loop_jump = [](int reg, const std::string& target) {
      auto item = MachineItem::op(0x80 + reg, "indirect loop jump");
      item.indirect_flow_targets = std::vector<IrTarget>{target};
      return item;
    };
    auto resume = MachineItem::op(0x50, "stop");
    resume.stop_disposition = StopDisposition::Resumable;
    const std::vector<MachineItem> original{
        loop_jump(11, "head"), MachineItem::label("head"),
        MachineItem::op(0x60, "recall 0"), MachineItem::op(0x53, "call"),
        MachineItem::address("worker"), resume, MachineItem::op(0x40, "store 0"),
        loop_jump(11, "head"), MachineItem::label("worker"),
        MachineItem::op(0x61, "recall 1"), MachineItem::op(0x10, "+"),
        MachineItem::op(0x52, "return"),
    };
    const auto released = core::optimize_post_layout_empty_return_selector_release(original, 11);
    require(released.applied == 2 && core::machine_cell_count(released.items) ==
                core::machine_cell_count(original),
            "stable selector release must replace both jumps without changing geometry");
    std::vector<std::vector<std::string>> observations;
    for (const auto* program : {&original, &released.items}) {
      emulator::MK61 calc;
      calc.set_register("0", "3");
      calc.set_register("1", "2");
      calc.set_register("b", "1");
      calc.set_register("x", "19");
      calc.set_register("y", "23");
      calc.set_register("z", "29");
      calc.set_register("t", "31");
      require(calc.load_program(resolved_opcodes(*program)).diagnostics.empty(),
              "empty-return selector fixture must load");
      calc.press_sequence({"В/О", "С/П"});
      std::vector<std::string> states;
      const auto snapshot = [&] {
        require(calc.run_until_stable(1000, 6).stopped,
                "both selector layouts must stop after returning from the worker");
        states.push_back(calc.display_text());
        states.push_back(calc.program_counter());
        for (const std::string reg : {"x", "y", "z", "t", "x1", "0", "1", "2", "3",
                                      "4", "5", "6", "7", "8", "9", "a", "b", "c", "d", "e"}) {
          const std::string value = calc.read_register(reg);
          // Indirect selection zero-pads this integer address in memory.
          // Hardware recall, unlike the raw debugger accessor, observes 1.
          states.push_back(reg == "b" ? std::to_string(std::stod(value)) : value);
        }
      };
      snapshot();
      for (const std::string value : {"7", "-4", "23"}) {
        calc.input_number(value);
        calc.press("С/П");
        snapshot();
      }
      observations.push_back(std::move(states));
    }
    require(observations.at(0).size() == observations.at(1).size(),
            "same-width loop observations must have the same arity");
    for (std::size_t index = 0; index < observations.at(0).size(); ++index)
      require(observations.at(0).at(index) == observations.at(1).at(index),
              "empty-return observation " + std::to_string(index) + ": expected " +
                  observations.at(0).at(index) + ", got " + observations.at(1).at(index));

    auto unknown = original;
    unknown.at(0).indirect_flow_targets.reset();
    require(core::optimize_post_layout_empty_return_selector_release(unknown, 11).applied == 0,
            "an unknown selector destination must not be guessed");
    auto wrong_target = original;
    wrong_target.at(0).indirect_flow_targets = std::vector<IrTarget>{std::string("worker")};
    wrong_target.at(7).indirect_flow_targets = std::vector<IrTarget>{std::string("worker")};
    require(core::optimize_post_layout_empty_return_selector_release(wrong_target, 11).applied == 0,
            "empty returns may only replace jumps to physical 01");
    auto terminal = resume;
    terminal.stop_disposition = StopDisposition::Terminal;
    for (const int opcode : {0x6b, 0xdb}) {
      auto load = MachineItem::op(opcode, "observe selector");
      if (opcode == 0xdb)
        load.indirect_memory_targets = std::vector<int>{1};
      const std::vector<MachineItem> probe{
          loop_jump(11, "load"), MachineItem::label("load"), load, terminal,
      };
      const auto rewritten = core::optimize_post_layout_empty_return_selector_release(probe, 11);
      require(rewritten.applied == 1, "hardware selector observation must retain its loop premise");
      std::vector<std::vector<std::string>> states;
      for (const auto* program : {&probe, &rewritten.items}) {
        emulator::MK61 calc;
        calc.set_register("b", "1");
        calc.set_register("1", "773");
        require(calc.load_program(resolved_opcodes(*program)).diagnostics.empty(),
                "selector normalization fact must load");
        calc.press_sequence({"В/О", "С/П"});
        require(calc.run_until_stable(1000, 6).stopped,
                "selector normalization fact must stop");
        std::vector<std::string> observed{calc.display_text()};
        for (const std::string reg : {"x", "y", "z", "t", "x1", "1"})
          observed.push_back(calc.read_register(reg));
        states.push_back(std::move(observed));
      }
      require(states.at(0) == states.at(1),
              "leading-zero selector padding must be unobservable through hardware recall and indexing");
    }
    std::vector<MachineItem> framed{
        loop_jump(12, "main"), MachineItem::label("head"), terminal,
        MachineItem::label("main"), MachineItem::op(0x53, "call"),
        MachineItem::address("worker"), terminal, MachineItem::label("worker"),
        loop_jump(11, "head"),
    };
    require(core::build_post_layout_control_flow(framed).proved,
            "framed rejection fixture must have a complete CFG");
    require(core::optimize_post_layout_empty_return_selector_release(framed, 11).applied == 0,
            "a jump inside a called worker must not pop its return frame");
    std::vector<MachineItem> unreachable{
        MachineItem::op(0x54, "nop"), MachineItem::label("head"), terminal,
        loop_jump(11, "head"),
    };
    require(core::optimize_post_layout_empty_return_selector_release(unreachable, 11).applied == 0,
            "an unexplored jump must not establish an empty-return premise");
    for (int reg = 0; reg <= 6; ++reg)
      require(core::optimize_post_layout_empty_return_selector_release(original, reg).applied == 0,
              "selectors with implicit mutation must never be replaced by returns");
  }
  CompileOptions options;
  options.delivery = DeliveryMode::Manual;
  options.budget = 999999;
  options.analysis = true;

  {
    // First the two back edges need canonical selectors because the body
    // crosses the F9 wrap. Shortening the initial jump must retain that choice.
    std::vector<MachineItem> original = jump("long_body");
    original.push_back(MachineItem::label("long_body"));
    for (int index = 0; index < 49; ++index)
      original.push_back(MachineItem::op(0x54, "К НОП"));
    auto resume = MachineItem::op(0x50, "С/П");
    resume.stop_disposition = StopDisposition::Resumable;
    original.push_back(resume);
    for (int index = 0; index < 2; ++index) {
      const auto back = jump("long_body");
      original.insert(original.end(), back.begin(), back.end());
    }
    const auto result = core::optimize_post_layout_indirect_flow(original, options, 0);
    require(result.applied == 3 &&
                core::machine_cell_count(result.items) == core::machine_cell_count(original) - 3,
            "later contractions must retain earlier canonical selector fallbacks");
    require(!result.preloads.empty() &&
                std::all_of(result.preloads.begin(), result.preloads.end(),
                            [](const auto& preload) { return preload.value == "01"; }),
            "retargeted selectors must stay canonical rather than reacquiring B3 aliases");
    std::vector<std::vector<std::string>> observations;
    for (const bool optimized : {false, true}) {
      emulator::MK61 calc;
      calc.set_register("x", "19");
      calc.set_register("y", "23");
      calc.set_register("z", "29");
      calc.set_register("t", "31");
      calc.set_register("x1", "37");
      if (optimized)
        for (const auto& preload : result.preloads)
          calc.set_register(preload.register_name, preload.value);
      require(calc.load_program(resolved_opcodes(optimized ? result.items : original))
                  .diagnostics.empty(),
              "sequential canonical-fallback fixture must load into stock ROM");
      calc.press_sequence({"В/О", "С/П"});
      std::vector<std::string> state;
      for (int stop = 0; stop < 3; ++stop) {
        require(calc.run_until_stable(1000, 6).stopped,
                "canonical retargeting must preserve every manual resume");
        state.push_back(calc.display_text());
        for (const std::string reg : {"x", "y", "z", "t", "x1"})
          state.push_back(calc.read_register(reg));
        calc.press(".");
        state.push_back(calc.display_text());
        if (stop < 2)
          calc.press("С/П");
      }
      observations.push_back(std::move(state));
    }
    require(observations.at(0) == observations.at(1),
            "sequential contractions must preserve stack, X1 and dot-observable X2");
  }

  {
    CompileOptions preload_options;
    preload_options.general_constant_preloads = true;
    const auto compiled = compile_source(R"(
program DataPreloadProvenance {
  state {
    value: counter 0..99 = 23
  }
  loop {
    pause(value * 99)
    value = read()
    pause(value / 99)
  }
}
)", preload_options);
    require(compiled.implemented, "data-preload provenance fixture must compile");
    const auto constant = std::find_if(compiled.preloads.begin(), compiled.preloads.end(),
                                      [](const PreloadReport& preload) {
      return preload.value == "99";
    });
    require(constant != compiled.preloads.end() &&
                constant->lowered_data_value == std::optional<std::string>{"99"},
            "lowering must retain the original value of a compiler-generated data constant");
    require(std::none_of(compiled.registers.begin(), compiled.registers.end(),
                         [&](const auto& allocation) {
                           return allocation.second == constant->register_name;
                         }),
            "the provenance fixture must cover a constant absent from public source registers");
  }

  {
    CompileResult constants;
    constants.preloads = {
        {.register_name = "7", .value = "39"},
        {.register_name = "8", .value = "94"},
        {.register_name = "9", .value = "39", .lowered_data_value = "39"},
        {.register_name = "a", .value = "94", .counts_against_program = true,
         .lowered_data_value = "94"},
        {.register_name = "b", .value = "B2", .lowered_data_value = "B2"},
        {.register_name = "c", .value = "111", .lowered_data_value = "111"},
    };
    require(demotable_indirect_flow_preload_values_for_testing(constants, {}) ==
                std::vector<std::string>({"39", "111"}),
            "constant demotion must ignore numeric flow addresses and unknown origins");
    require(demotable_indirect_flow_preload_values_for_testing(constants, {"39"}) ==
                std::vector<std::string>({"111"}),
            "suppression must still remove a genuine compiler data constant");

    CompileOptions suppressed_options;
    suppressed_options.suppress_constant_preloads.insert("39");
    const auto rejected =
        optimizer_static_proof_gate_rejection_reason_for_testing(suppressed_options, constants);
    require(rejected.has_value() &&
                rejected->starts_with("suppressed-constant preload proof failed") &&
                rejected->find("R9=39") != std::string::npos,
            "failed constant suppression must explain the remaining delivered preload");
  }

  {
    CompileOptions proof_options = options;
    proof_options.preloaded_indirect_flow = true;
    CompileResult vanished;
    vanished.items = {MachineItem::op(0x07, "7"), terminal_stop()};
    vanished.steps = resolve_machine_items(vanished.items, proof_options).steps;
    vanished.optimizations.push_back(
        OptimizationReport{.name = "preloaded-indirect-flow",
                           .detail = "all consumers removed by subsequent finalization"});
    require(optimizer_static_proof_gate_accepts_for_testing(proof_options, vanished),
            "a complete final CFG with no remaining selectors has a vacuous target proof");

    auto observed = vanished;
    observed.items.front() = MachineItem::op(0x67, "recall fresh selector");
    observed.steps = resolve_machine_items(observed.items, proof_options).steps;
    observed.preloads.push_back(
        PreloadReport{.register_name = "7", .value = "12", .counts_against_program = false});
    require(!optimizer_static_proof_gate_accepts_for_testing(proof_options, observed),
            "removed flow consumers must not hide a fresh preload observed as data");

    auto unchanged_constant = observed;
    unchanged_constant.preloads.front().lowered_data_value = "12";
    require(optimizer_static_proof_gate_accepts_for_testing(proof_options, unchanged_constant),
            "an unchanged compiler data constant needs no public source register name");
    unchanged_constant.preloads.front().value = "13";
    require(!optimizer_static_proof_gate_accepts_for_testing(proof_options, unchanged_constant),
            "changing a data preload must invalidate its unchanged-value provenance");
    unchanged_constant.preloads.front().value = "12";
    unchanged_constant.preloads.front().lowered_data_value.reset();
    require(!optimizer_static_proof_gate_accepts_for_testing(proof_options, unchanged_constant),
            "lost preload provenance must fail closed rather than infer an original constant");

    auto indexed = observed;
    indexed.items.front() = MachineItem::op(0xdd, "indirectly recall fresh selector");
    indexed.items.front().indirect_memory_targets = std::vector<int>{7};
    indexed.steps = resolve_machine_items(indexed.items, proof_options).steps;
    require(!optimizer_static_proof_gate_accepts_for_testing(proof_options, indexed),
            "vacuous flow proofs must still reject indirectly observed fresh preloads");

    auto remaining = vanished;
    remaining.items.front() = MachineItem::op(0x87, "unannotated indirect flow");
    remaining.items.front().indirect_flow_targets = std::vector<IrTarget>{1};
    remaining.steps = resolve_machine_items(remaining.items, proof_options).steps;
    require(!optimizer_static_proof_gate_accepts_for_testing(proof_options, remaining),
            "an unannotated surviving indirect branch is not a removed consumer");

    auto unresolved = vanished;
    unresolved.items = {MachineItem::op(0x51, "jump"), MachineItem::address(99), terminal_stop()};
    unresolved.steps = resolve_machine_items(unresolved.items, proof_options).steps;
    require(!optimizer_static_proof_gate_accepts_for_testing(proof_options, unresolved),
            "removed selectors do not excuse an incomplete delivered CFG");
  }

  {
    auto increment = MachineItem::op(0xd4, "increment counter");
    increment.discarded_indirect_recall_value = true;
    const std::vector<MachineItem> original{
        MachineItem::op(0x51, "jump"), MachineItem::address("counter_site"),
        MachineItem::label("counter_head"), increment,
        MachineItem::op(0x64, "recall counter"),
        MachineItem::op(0x64, "recall counter"),
        MachineItem::op(0x64, "recall counter"),
        MachineItem::op(0x64, "recall counter"), terminal_stop(),
        MachineItem::label("counter_site"),
        MachineItem::op(0x51, "jump"), MachineItem::address("counter_head"),
        MachineItem::op(0x51, "jump"), MachineItem::address("counter_head"),
    };
    const auto numeric_ir = [](const std::vector<MachineItem>& items) {
      auto ir = raise_machine_to_ir(items);
      const auto labels = core::passes::calculate_label_addresses(ir);
      for (auto& instruction : ir) {
        if (const auto* label = std::get_if<std::string>(&instruction.target);
            label != nullptr && labels.contains(*label))
          instruction.target = labels.at(*label);
      }
      return ir;
    };
    const auto decimal_preloads = [](const auto& result) {
      return !result.preloads.empty() &&
             std::all_of(result.preloads.begin(), result.preloads.end(), [](const auto& preload) {
               return !preload.value.empty() && preload.value.size() <= 2 &&
                      std::all_of(preload.value.begin(), preload.value.end(),
                                  [](char digit) { return digit >= '0' && digit <= '9'; });
             });
    };
    const auto early = core::passes::run_preloaded_indirect_flow(
        numeric_ir(original), core::passes::PassContext{.options = options},
        {.relax_max_target_guard = true, .allow_forward_targets = true});
    const auto late = core::optimize_post_layout_indirect_flow(original, options, 0);
    require(early.applied >= 2 && late.applied >= 2 &&
                decimal_preloads(early) && decimal_preloads(late),
            "dead counter reads should free decimal-only selectors in both allocators");

    CompileOptions proof_options = options;
    proof_options.preloaded_indirect_flow = true;
    CompileResult verified;
    verified.items = late.items;
    verified.steps = resolve_machine_items(late.items, proof_options).steps;
    verified.preloads = late.preloads;
    verified.registers["counter"] = "4";
    for (const auto& optimization : late.optimizations)
      verified.optimizations.push_back(
          OptimizationReport{.name = optimization.name, .detail = optimization.detail});
    require(optimizer_static_proof_gate_accepts_for_testing(proof_options, verified),
            "the final artifact must reprove discarded selector read nonobservation");
    CompileOptions suppression_options;
    suppression_options.suppress_constant_preloads.insert(
        std::to_string(std::stoi(verified.preloads.front().value)));
    require(optimizer_static_proof_gate_accepts_for_testing(suppression_options, verified),
            "a proved numeric selector is not a suppressed data-pool constant");

    auto data_constant = verified;
    data_constant.preloads.front().lowered_data_value = data_constant.preloads.front().value;
    require(!optimizer_static_proof_gate_accepts_for_testing(suppression_options, data_constant),
            "actual data-constant provenance must not be erased by a same-valued flow use");

    auto untyped_selector = verified;
    for (auto& item : untyped_selector.items)
      item.indirect_flow_targets.reset();
    untyped_selector.steps = resolve_machine_items(untyped_selector.items, proof_options).steps;
    require(!optimizer_static_proof_gate_accepts_for_testing(suppression_options,
                                                            untyped_selector),
            "missing typed consumers cannot exempt an unknown preload from suppression");

    for (auto& item : verified.items) {
      if (item.kind == MachineItemKind::Op && item.opcode == 0x64) {
        item = terminal_stop();  // Same width and targets, but the read is now visible.
        break;
      }
    }
    verified.steps = resolve_machine_items(verified.items, proof_options).steps;
    require(!optimizer_static_proof_gate_accepts_for_testing(proof_options, verified),
            "a later layout must not retain stale discarded-read allocation permission");
    require(!optimizer_static_proof_gate_accepts_for_testing(suppression_options, verified),
            "a matching numeric address needs a fresh nonobservation proof after layout");

    auto unmarked = original;
    unmarked.at(3).discarded_indirect_recall_value = false;
    auto hidden_x2 = original;
    hidden_x2.at(4) = MachineItem::op(0x0d, "clear X but retain the read in X2");
    for (std::size_t i = 5; i <= 7; ++i)
      hidden_x2.at(i) = MachineItem::op(0x54, "nop");
    for (const auto* negative : {&unmarked, &hidden_x2}) {
      require(core::passes::run_preloaded_indirect_flow(
                  numeric_ir(*negative), core::passes::PassContext{.options = options},
                  {.relax_max_target_guard = true, .allow_forward_targets = true}).applied == 0 &&
                  core::optimize_post_layout_indirect_flow(*negative, options, 0).applied == 0,
              "annotation alone or a visible X2 must not release indexed data registers");
    }

    for (const std::string counter : {"6", "7", "8"}) {
      std::vector<std::vector<std::string>> observations;
      for (const bool optimized : {false, true}) {
        emulator::MK61 calc;
        calc.set_register("4", counter);
        calc.set_register("7", "123");
        calc.set_register("8", "234");
        calc.set_register("9", "345");
        calc.set_register("x", "19");
        calc.set_register("y", "23");
        calc.set_register("z", "29");
        calc.set_register("t", "31");
        calc.set_register("x1", "37");
        if (optimized)
          for (const auto& preload : late.preloads)
            calc.set_register(preload.register_name, preload.value);
        require(calc.load_program(resolved_opcodes(optimized ? late.items : original))
                    .diagnostics.empty(),
                "discarded-read selector fixture must load into stock ROM");
        calc.press_sequence({"В/О", "С/П"});
        require(calc.run_until_stable(1000, 6).stopped,
                "discarded-read selector fixture must stop");
        std::vector<std::string> state{calc.display_text()};
        for (const std::string reg : {"x", "y", "z", "t", "x1", "4"})
          state.push_back(calc.read_register(reg));
        calc.press(".");
        state.push_back(calc.display_text());
        observations.push_back(std::move(state));
      }
      require(observations.at(0) == observations.at(1),
              "decimal selector allocation must preserve counter, stack, X1 and hidden X2");
    }
  }

  {
    const auto rom_literal = [](const std::string& value) {
      std::string result;
      for (const char digit : value) {
        switch (digit) {
        case 'A': result += "-"; break;
        case 'B': result += "L"; break;
        case 'C': result += "С"; break;
        case 'D': result += "Г"; break;
        case 'E': result += "Е"; break;
        case 'F': result += "_"; break;
        default: result += digit; break;
        }
      }
      return result;
    };
    for (const int opcode : {0xdd, 0xbd}) {
      auto memory = MachineItem::op(opcode, "indexed data through d");
      memory.indirect_memory_targets = std::vector<int>{7, 8, 9};
      const std::vector<MachineItem> original{
          MachineItem::op(0x51, "jump"), MachineItem::address("site"),
          MachineItem::label("head"), memory, terminal_stop(),
          MachineItem::label("site"),
          MachineItem::op(0x51, "jump"), MachineItem::address("head"),
          MachineItem::op(0x51, "jump"), MachineItem::address("head"),
      };
      const auto numeric_ir = [&](const std::vector<MachineItem>& items) {
        auto ir = raise_machine_to_ir(items);
        const auto labels = core::passes::calculate_label_addresses(ir);
        for (auto& op : ir) {
          if (const auto* name = std::get_if<std::string>(&op.target);
              name != nullptr && labels.contains(*name))
            op.target = labels.at(*name);
        }
        return ir;
      };
      const auto no_data_selectors = [](const auto& result) {
        return std::none_of(result.preloads.begin(), result.preloads.end(),
                            [](const auto& preload) {
                              return preload.register_name == "7" ||
                                     preload.register_name == "8" ||
                                     preload.register_name == "9" ||
                                     preload.register_name == "d";
                            });
      };
      const auto early = core::passes::run_preloaded_indirect_flow(
          numeric_ir(original), core::passes::PassContext{.options = options},
          {.relax_max_target_guard = true, .allow_forward_targets = true});
      const auto late = core::optimize_post_layout_indirect_flow(original, options, 0);
      require(early.applied >= 2 && late.applied >= 2 &&
                  no_data_selectors(early) && no_data_selectors(late),
              "both selector allocators must exclude indirectly accessed data registers");

      auto unknown = original;
      unknown.at(3).indirect_memory_targets.reset();
      require(core::passes::run_preloaded_indirect_flow(
                  numeric_ir(unknown), core::passes::PassContext{.options = options},
                  {.relax_max_target_guard = true, .allow_forward_targets = true}).applied == 0 &&
                  core::optimize_post_layout_indirect_flow(unknown, options, 0).applied == 0,
              "unknown indexed data targets must reserve every stable selector register");

      for (const std::string target : {"7", "8", "9"}) {
        std::vector<std::vector<std::string>> observations;
        for (const bool optimized : {false, true}) {
          emulator::MK61 calc;
          calc.set_register("7", "123");
          calc.set_register("8", "234");
          calc.set_register("9", "345");
          calc.set_register("d", target);
          calc.set_register("x", "19");
          calc.set_register("y", "23");
          calc.set_register("z", "29");
          calc.set_register("t", "31");
          calc.set_register("x1", "37");
          if (optimized)
            for (const auto& preload : late.preloads)
              calc.set_register(preload.register_name, rom_literal(preload.value));
          require(calc.load_program(resolved_opcodes(optimized ? late.items : original))
                      .diagnostics.empty(),
                  "indexed-data selector fixture must load into stock ROM");
          calc.press_sequence({"В/О", "С/П"});
          require(calc.run_until_stable(1000, 6).stopped,
                  "indexed-data selector fixture must reach its terminal stop");
          std::vector<std::string> state{calc.display_text()};
          for (const std::string reg : {"x", "y", "z", "t", "x1", "7", "8", "9", "d"})
            state.push_back(calc.read_register(reg));
          calc.press(".");
          state.push_back(calc.display_text());
          observations.push_back(std::move(state));
        }
        require(observations.at(0) == observations.at(1),
                "indexed data, stack and hidden X2 must survive selector allocation");
      }
    }
  }

  {
    const std::vector<MachineItem> candidate =
        error_padding_overlay_program();
    const core::AuthoritativePostLayoutControlFlow candidate_flow =
        core::build_post_layout_control_flow(candidate);
    require(candidate_flow.proved,
            "repayment candidate should have an authoritative input CFG");
    const core::PostLayoutRepaymentPipelineResult candidate_pipeline =
        core::optimize_post_layout_repayment_pipeline(
            candidate, {}, candidate_flow);
    require(candidate_pipeline.final_artifact_proved &&
                candidate_pipeline.code_overlay_applied == 1 &&
                candidate_pipeline.overlay_removed_cells == 1 &&
                candidate_pipeline.terminal_removed_cells == 0 &&
                candidate_pipeline.output_cells == 6,
            "proof-closed repayment should consume a proved error-padding overlay");

    std::vector<MachineItem> baseline = candidate;
    baseline.at(3).roles.clear();
    const core::AuthoritativePostLayoutControlFlow baseline_flow =
        core::build_post_layout_control_flow(baseline);
    require(baseline_flow.proved,
            "repayment negative fixture should retain an authoritative CFG");
    const core::PostLayoutRepaymentPipelineResult baseline_pipeline =
        core::optimize_post_layout_repayment_pipeline(
            baseline, {}, baseline_flow);
    require(baseline_pipeline.final_artifact_proved &&
                baseline_pipeline.code_overlay_applied == 0 &&
                baseline_pipeline.output_cells == 7 &&
                candidate_pipeline.output_cells < baseline_pipeline.output_cells,
            "repayment must fail closed without the typed skipped-cell proof and rank "
            "the proof-valid equal-byte candidate by final size");
  }

  {
    const std::vector<MachineItem> program =
        error_padding_overlay_program();
    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_error_padding_code_overlay(program);
    require(result.applied == 1 &&
                core::machine_cell_count(program) == 7 &&
                core::machine_cell_count(result.items) == 6,
            "error-padding/code overlay size baseline should be exactly 7->6 cells");
    require(!result.optimizations.empty() &&
                result.optimizations.front().name ==
                    "error-padding-code-overlay",
            "error-padding/code overlay should report its own optimization");
    const auto helper = std::find_if(
        result.items.begin(), result.items.end(),
        [](const MachineItem& item) {
          return item.kind == MachineItemKind::Label &&
                 item.name == "helper_return";
        });
    require(
        helper != result.items.end() && std::next(helper) != result.items.end() &&
            std::next(helper)->kind == MachineItemKind::Op &&
            std::next(helper)->opcode == 0x52 &&
            std::find(std::next(helper)->roles.begin(),
                      std::next(helper)->roles.end(),
                      kResumableErrorPaddingRole) !=
                std::next(helper)->roles.end(),
        "the separately addressed В/О should move onto the retained padding cell");

    for (const std::vector<MachineItem>* variant :
         {&program, &result.items}) {
      emulator::MK61 calc;
      calc.load_program(resolved_opcodes(*variant));
      calc.set_register("x", "5");
      calc.press("В/О");
      calc.press("С/П");
      const emulator::RunResult error_run =
          calc.run_until_stable(300, 5);
      require(error_run.stopped && calc.program_counter() == "04",
              "both layouts should call the helper return and stop at ЕГГ0Г with PC 04");
      calc.press("С/П");
      const emulator::RunResult resumed =
          calc.run_until_stable(300, 5);
      require(resumed.stopped && calc.read_register("0") == "5,",
              "continuing after ЕГГ0Г should skip the overlaid В/О and execute address 04");
    }

    std::vector<MachineItem> untyped_padding = program;
    untyped_padding.at(3).roles.clear();
    const core::PostLayoutIndirectFlowResult rejected_padding =
        core::optimize_post_layout_error_padding_code_overlay(
            untyped_padding);
    require(rejected_padding.applied == 0 &&
                core::machine_cell_count(rejected_padding.items) ==
                    core::machine_cell_count(untyped_padding),
            "an untyped ordinary cell after ЕГГ0Г must not be treated as padding");

    std::vector<MachineItem> fallthrough = program;
    fallthrough.at(5) = MachineItem::op(0x0d, "Cx");
    const core::PostLayoutIndirectFlowResult rejected_fallthrough =
        core::optimize_post_layout_error_padding_code_overlay(fallthrough);
    require(rejected_fallthrough.applied == 0,
            "a В/О entry with ordinary linear fallthrough must not move into error padding");
  }

  {
    CompileOptions borrowed_options = options;
    borrowed_options.aggressive_post_layout_indirect_flow = true;
    for (const std::string& register_name : {"7", "8", "a", "b", "c", "d", "e"})
      borrowed_options.preloaded_constant_registers[register_name] = "99";

    std::vector<MachineItem> program = {MachineItem::label("main")};
    const std::vector<MachineItem> branch = cjump("branch_write");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::op(0x49, "X->П 9"));
    MachineItem fallthrough_stop = MachineItem::op(0x50, "С/П");
    fallthrough_stop.stop_disposition = StopDisposition::Terminal;
    program.push_back(std::move(fallthrough_stop));
    program.push_back(MachineItem::label("branch_write"));
    program.push_back(MachineItem::op(0x49, "X->П 9"));
    MachineItem branch_stop = MachineItem::op(0x50, "С/П");
    branch_stop.stop_disposition = StopDisposition::Terminal;
    program.push_back(std::move(branch_stop));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_indirect_flow(program, borrowed_options, 0);
    require(result.applied == 1 &&
                core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "post-layout flow should borrow R9 before its first write when every path proves "
            "the entry value dead");
    require(result.preloads.size() == 1 && result.preloads.front().register_name == "9",
            "entry-phase rewrite should preload the allocated R9 itself");
    require(std::any_of(result.optimizations.begin(), result.optimizations.end(),
                        [](const auto& optimization) {
                          return optimization.name == "borrowed-entry-phase-selector";
                        }),
            "entry-phase register borrowing should be reported explicitly");
    require(std::any_of(result.items.begin(), result.items.end(),
                        [](const MachineItem& item) { return item.borrowed_entry_phase_selector; }),
            "borrowed selector use should retain typed proof provenance in the final artifact");
    require(core::prove_post_layout_borrowed_entry_selectors(result.items).proved,
            "the final borrowed-selector artifact should pass the exact lifetime proof");

    CompileResult verified;
    verified.items = result.items;
    verified.steps = resolve_machine_items(result.items, borrowed_options).steps;
    verified.preloads = result.preloads;
    verified.registers["allocated_value"] = "9";
    for (const auto& optimization : result.optimizations) {
      verified.optimizations.push_back(OptimizationReport{
          .name = optimization.name,
          .detail = optimization.detail,
      });
    }
    require(optimizer_static_proof_gate_accepts_for_testing(borrowed_options, verified),
            "the optimizer acceptance boundary should accept a typed, exact borrowed lifetime "
            "even though R9 is allocated as ordinary data");
  }

  {
    CompileOptions recurring_options = options;
    recurring_options.aggressive_post_layout_indirect_flow = true;
    for (const std::string& register_name : {"7", "8", "a", "b", "c", "d", "e"})
      recurring_options.preloaded_constant_registers[register_name] = "99";

    std::vector<MachineItem> program = {MachineItem::label("main")};
    const std::vector<MachineItem> branch = cjump("write");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("write"));
    program.push_back(MachineItem::op(0x49, "X->П 9"));
    const std::vector<MachineItem> loop = jump("main");
    program.insert(program.end(), loop.begin(), loop.end());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_indirect_flow(program, recurring_options, 0);
    require(result.applied == 0 &&
                core::machine_cell_count(result.items) == core::machine_cell_count(program),
            "entry-phase R9 borrowing must fail when control loops back after R9 is overwritten");
    require(std::none_of(result.optimizations.begin(), result.optimizations.end(),
                         [](const auto& optimization) {
                           return optimization.name == "borrowed-entry-phase-selector";
                         }),
            "a recurring branch must not claim the entry-phase lifetime proof");
  }

  {
    const std::vector<MachineItem> program = program_with_backward_jump(110);
    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_indirect_flow(program, options);

    require(result.applied == 1,
            "post-layout indirect flow should rescue an over-limit backward jump");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "post-layout indirect flow should shrink the direct branch by one cell");
    require(result.preloads.size() == 1,
            "post-layout indirect flow should report one selector preload");
    require(!result.preloads.at(0).counts_against_program,
            "post-layout selector preload should not count against program cells");

    const bool has_indirect_jump =
        std::any_of(result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Op && item.opcode >= 0x80 && item.opcode <= 0x8e;
        });
    require(has_indirect_jump, "post-layout indirect flow should emit an indirect jump");
    const bool has_direct_jump_or_address =
        std::any_of(result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return (item.kind == MachineItemKind::Op && item.opcode == 0x51) ||
                 item.kind == MachineItemKind::Address;
        });
    require(!has_direct_jump_or_address,
            "post-layout indirect flow should remove the direct jump/address pair");

    const std::optional<core::IndirectAddressEvaluation> decoded = core::evaluate_indirect_address(
        result.preloads.at(0).register_name, result.preloads.at(0).value,
        core::IndirectOperationKind::Flow);
    require(decoded.has_value() && decoded->actual_flow_target.has_value() &&
                *decoded->actual_flow_target == 0,
            "post-layout selector preload should decode back to the final target address");
    require(!decoded->formal_address.has_value() ||
                decoded->formal_address->kind == FormalAddressKind::Official,
            "a loop crossing F9 must use its canonical entry, not a premature B2 wrap");
    require(std::none_of(result.optimizations.begin(), result.optimizations.end(),
                         [](const core::passes::AppliedOptimization& optimization) {
                           return optimization.name == "dark-entry-layout";
                         }),
            "a canonical fallback must not claim a dark-entry optimization");
  }

  {
    const std::vector<MachineItem> program = program_with_backward_jump(10);
    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_indirect_flow(program, options);

    require(result.applied == 0, "post-layout indirect flow should leave in-budget code alone");
    require(result.preloads.empty(),
            "in-budget post-layout indirect flow should not add selector preloads");
    require(result.items.size() == program.size(),
            "in-budget post-layout indirect flow should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "in-budget post-layout indirect flow should be byte-identical");
    }
  }

  {
    const std::vector<MachineItem> program = program_with_backward_jump(104);
    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_indirect_flow(program, options);

    require(core::machine_cell_count(result.items) <= core::machine_cell_count(program),
            "post-layout indirect flow should never grow a program");
    require(core::machine_cell_count(result.items) <= 105,
            "post-layout indirect flow should stop once the official window is reached");
  }

  {
    const std::vector<MachineItem> program = super_dark_address_overlay_program();
    const core::PostLayoutIndirectFlowResult baseline =
        core::optimize_post_layout_indirect_flow(program, options, 0);
    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_super_dark_address_overlay(program, options, 0);

    require(core::machine_cell_count(program) == 55 &&
                core::machine_cell_count(baseline.items) == 54 &&
                core::machine_cell_count(result.items) == 53,
            "joint super-dark/address overlay fixture should measure 55 -> 54 -> 53 cells");
    require(core::machine_cell_count(result.items) < core::machine_cell_count(baseline.items),
            "joint super-dark/address overlay should beat indirect flow alone");
    require(std::any_of(result.optimizations.begin(), result.optimizations.end(),
                        [](const core::passes::AppliedOptimization& optimization) {
                          return optimization.name == "address-code-overlay";
                        }),
            "joint super-dark/address overlay should report the address-byte packing");
    require(std::any_of(result.optimizations.begin(), result.optimizations.end(),
                        [](const core::passes::AppliedOptimization& optimization) {
                          return optimization.name == "preloaded-super-dark-flow";
                        }),
            "joint super-dark/address overlay should select FA..FF dispatch");
    require(std::any_of(result.optimizations.begin(), result.optimizations.end(),
                        [](const core::passes::AppliedOptimization& optimization) {
                          return optimization.name == "super-dark-address-code-overlay";
                        }),
            "joint super-dark/address overlay should report the combined tactic");

    std::map<std::string, int> label_addresses;
    int address = 0;
    for (const MachineItem& item : result.items) {
      if (item.kind == MachineItemKind::Label)
        label_addresses[item.name] = address;
      else
        ++address;
    }

    address = 0;
    bool continuation_on_address_operand = false;
    for (std::size_t index = 0; index < result.items.size(); ++index) {
      const MachineItem& item = result.items.at(index);
      if (item.kind == MachineItemKind::Label) {
        if (item.name == "continuation" && index + 1U < result.items.size()) {
          const MachineItem& next = result.items.at(index + 1U);
          const auto* target = std::get_if<std::string>(&next.target);
          const bool physical_jump_opcode =
              (next.formal_opcode.has_value() && *next.formal_opcode == 0x51) ||
              (target != nullptr && label_addresses.contains(*target) &&
               label_addresses.at(*target) == 51);
          continuation_on_address_operand =
              address == 1 && next.kind == MachineItemKind::Address &&
              physical_jump_opcode &&
              std::find(next.roles.begin(), next.roles.end(), "exec") != next.roles.end();
        }
        continue;
      }
      ++address;
    }
    require(continuation_on_address_operand,
            "FA continuation 01 should execute the direct-jump operand as code");

    std::map<std::string, std::string> selector_values;
    for (const PreloadReport& preload : result.preloads)
      selector_values[preload.register_name] = preload.value;
    const LowerLayoutResult lowered =
        lower_ir_to_layout(raise_machine_to_ir(result.items));
    const SuperDarkLayoutProof proof = verify_super_dark_suffix_layout(
        lowered.cells, {.selector_values = std::move(selector_values)});
    require(proof.proved,
            "joint super-dark/address overlay should pass the final physical-layout proof");
    require(std::any_of(proof.pairs.begin(), proof.pairs.end(),
                        [](const SuperDarkLayoutPair& pair) {
                          return pair.formal == 0xfa && pair.continuation_address == 1;
                        }),
            "final FA proof should identify the overlaid address byte as continuation 01");

    std::vector<std::vector<std::string>> snapshots;
    for (const auto* image : {&program, &result.items}) {
      emulator::MK61 calc;
      require(calc.load_program(resolved_opcodes(*image)).diagnostics.empty(),
              "both address/code overlay ROM fixtures must load");
      calc.set_register("x", "11").set_register("y", "13")
          .set_register("z", "17").set_register("t", "19").set_register("x1", "23");
      if (image == &result.items)
        for (const auto& preload : result.preloads)
          calc.set_register(preload.register_name, preload.value);
      calc.press_sequence({"В/О", "С/П"});
      require(calc.run_until_stable(1000, 6).stopped &&
                  calc.program_counter() == (image == &program ? "55" : "53"),
              "the FA overlay must reach the original terminal continuation");
      std::vector<std::string> values;
      for (const auto* reg : {"x", "y", "z", "t", "x1"})
        values.push_back(calc.read_register(reg));
      calc.press(".");
      values.push_back(calc.read_register("x"));
      snapshots.push_back(std::move(values));
    }
    require(snapshots.at(0) == snapshots.at(1),
            "55-to-53 overlay must preserve stack, X1 and dot-observable X2 on the stock ROM");
  }

  {
    // Without the protected direct continuation and with another free selector,
    // indirect flow can shift the overlaid target from 51 to 50.  That trial is
    // smaller, but the address byte would no longer execute the overlaid БП.
    std::vector<MachineItem> program = super_dark_address_overlay_program();
    for (MachineItem& item : program) {
      if (item.kind == MachineItemKind::Op && item.opcode == 0x51 && item.raw)
        item.raw = false;
      if (item.kind == MachineItemKind::Op && item.opcode == 0x48)
        item = MachineItem::op(0x0d, "Cx");
    }
    const core::PostLayoutIndirectFlowResult baseline =
        core::optimize_post_layout_indirect_flow(program, options, 0);
    const core::PostLayoutIndirectFlowResult overlay =
        core::optimize_post_layout_address_code_overlay(program, {}, options);
    const core::PostLayoutIndirectFlowResult unverified_trial =
        core::optimize_post_layout_indirect_flow(overlay.items, options, 0);
    const auto trial_codes = resolved_opcodes(unverified_trial.items);
    std::size_t trial_address = 0;
    std::size_t overlaid_words = 0;
    for (const auto& item : unverified_trial.items) {
      if (item.kind == MachineItemKind::Label)
        continue;
      if (item.kind == MachineItemKind::Address &&
          std::find(item.roles.begin(), item.roles.end(), "exec") != item.roles.end()) {
        ++overlaid_words;
        require(trial_codes.at(trial_address) == 0x51,
                "the early execution proof must preserve the overlaid BP byte, not shrink it to STOP");
      }
      ++trial_address;
    }
    require(overlaid_words == 1U,
            "the rejected shifted-opcode trial must retain its one addressed/executable word");

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_super_dark_address_overlay(program, options, 0);
    require(core::machine_cell_count(result.items) ==
                core::machine_cell_count(baseline.items),
            "joint packing should reject an address byte whose final opcode changed");
    require(std::none_of(result.optimizations.begin(), result.optimizations.end(),
                         [](const core::passes::AppliedOptimization& optimization) {
                           return optimization.name == "super-dark-address-code-overlay";
                         }),
            "rejected shifted-opcode trial must not report joint packing");
  }

  {
    std::vector<MachineItem> program = {MachineItem::label("main")};
    const std::vector<MachineItem> branch = jump("skip");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(digit());
    program.push_back(MachineItem::label("skip"));
    program.push_back(terminal_stop());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_indirect_flow(program, options, 0);

    require(result.applied == 1,
            "post-layout indirect flow should prove shifted forward label targets");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "shifted forward post-layout rewrite should shrink by one cell");
    require(result.preloads.size() == 1 && result.preloads.at(0).register_name == "7" &&
                result.preloads.at(0).value == "B4",
            "shifted forward label target should preload R7=B4");
    const std::optional<core::IndirectAddressEvaluation> decoded =
        core::evaluate_indirect_address("7", "B4", core::IndirectOperationKind::Flow);
    require(decoded.has_value() && decoded->actual_flow_target == 2,
            "shifted forward selector should decode to final address 2");
    const bool has_address =
        std::any_of(result.items.begin(), result.items.end(),
                    [](const MachineItem& item) { return item.kind == MachineItemKind::Address; });
    require(!has_address, "shifted forward post-layout rewrite should remove address cells");
  }

  {
    std::vector<MachineItem> program = {MachineItem::label("main")};
    const std::vector<MachineItem> branch = jump_address(3);
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(terminal_stop());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_indirect_flow(program, options, 0);

    require(result.applied == 1,
            "post-layout indirect flow should recover labels for numeric forward targets");
    require(result.preloads.size() == 1 && result.preloads.at(0).register_name == "7" &&
                result.preloads.at(0).value == "B4",
            "numeric forward target should use the same shifted selector preload");
    const std::optional<core::IndirectAddressEvaluation> decoded =
        core::evaluate_indirect_address("7", "B4", core::IndirectOperationKind::Flow);
    require(decoded.has_value() && decoded->actual_flow_target == 2,
            "numeric shifted selector should decode to final address 2");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> direct_call = call("fractional_target");
    program.insert(program.end(), direct_call.begin(), direct_call.end());
    // Observe the first return instead of falling through the filler and
    // executing an empty-stack return into the original call's address word.
    for (int index = 0; index < 75; ++index)
      program.push_back(index == 0 ? terminal_stop() : digit());
    program.push_back(MachineItem::label("fractional_target"));
    program.push_back(MachineItem::op(0x52, "В/О"));

    CompileOptions fixed_point_options = options;
    fixed_point_options.dual_use_constant_indirect_flow = true;
    fixed_point_options.forward_indirect_flow = true;
    for (const std::string& register_name : {"7", "8", "9", "a", "b", "c", "d"})
      fixed_point_options.preloaded_constant_registers[register_name] = "0";
    fixed_point_options.preloaded_constant_registers["e"] = "4.1200076E-1";

    const core::PostLayoutIndirectFlowResult fixed_point =
        core::optimize_post_layout_indirect_flow(program, fixed_point_options, 0);
    require(fixed_point.applied == 1,
            "post-layout dual-use flow should solve an existing fractional selector against "
            "the target address after deleting the direct call operand");
    require(core::machine_cell_count(fixed_point.items) == core::machine_cell_count(program) - 1,
            "proved fractional fixed-point call should save one program cell");
    require(fixed_point.preloads.empty(),
            "fractional fixed-point call should reuse the delivered constant preload");
    const auto indirect_call = std::find_if(
        fixed_point.items.begin(), fixed_point.items.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Op && item.opcode == 0xae;
        });
    require(indirect_call != fixed_point.items.end() && indirect_call->comment.has_value() &&
                indirect_call->comment->find("indirect-target=76") != std::string::npos,
            "natural 0.41200076 selector should become one-cell К ПП e to final address 76");
    require(std::any_of(fixed_point.optimizations.begin(), fixed_point.optimizations.end(),
                        [](const core::passes::AppliedOptimization& optimization) {
                          return optimization.name == "constants-dual-use";
                        }),
            "fractional fixed-point call should report existing-constant dual use");

    CompileOptions mismatched_options = fixed_point_options;
    mismatched_options.preloaded_constant_registers["e"] = "4.1200075E-1";
    const core::PostLayoutIndirectFlowResult mismatched =
        core::optimize_post_layout_indirect_flow(program, mismatched_options, 0);
    require(mismatched.applied == 0 &&
                core::machine_cell_count(mismatched.items) == core::machine_cell_count(program),
            "fractional fixed-point call should fail closed when the delivered selector misses "
            "the post-deletion target");

    std::vector<MachineItem> overwritten_program = program;
    overwritten_program.at(2) = MachineItem::op(0x4e, "П→x e");
    const core::PostLayoutIndirectFlowResult overwritten =
        core::optimize_post_layout_indirect_flow(overwritten_program, fixed_point_options, 0);
    require(overwritten.applied == 0 && core::machine_cell_count(overwritten.items) ==
                                            core::machine_cell_count(overwritten_program),
            "fractional fixed-point call should fail closed when program code can overwrite "
            "the preloaded selector register");
  }

  {
    CompileOptions expanded_options = options;
    expanded_options.feature_profile = FeatureProfile::Mk61SMiniExpanded;
    std::vector<MachineItem> program = {MachineItem::label("main")};
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    for (int index = 0; index < 104; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(terminal_stop());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_indirect_flow(program, expanded_options, 0);

    require(result.applied == 1,
            "expanded post-layout indirect flow should rewrite a forward target at 105");
    require(result.preloads.size() == 1 && result.preloads.at(0).value == "A5",
            "expanded post-layout selector for final target 105 should be A5");
    const std::optional<core::IndirectAddressEvaluation> decoded = core::evaluate_indirect_address(
        result.preloads.at(0).register_name, result.preloads.at(0).value,
        core::IndirectOperationKind::Flow, AddressSpaceModel::Mk61SMiniExpanded);
    require(decoded.has_value() && decoded->actual_flow_target == 105,
            "expanded A5 selector should decode to official address 105");
  }

  {
    std::vector<MachineItem> program = {MachineItem::label("main")};
    const std::vector<MachineItem> first = cjump("end");
    program.insert(program.end(), first.begin(), first.end());
    program.push_back(digit());
    const std::vector<MachineItem> second = cjump("end");
    program.insert(program.end(), second.begin(), second.end());
    program.push_back(digit());
    program.push_back(MachineItem::label("end"));
    program.push_back(terminal_stop());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_indirect_flow(program, options, 0);

    require(result.applied == 2,
            "post-layout indirect flow should group repeated forward branches");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 2,
            "grouped shifted forward rewrite should remove two address cells");
    require(result.preloads.size() == 1 && result.preloads.at(0).register_name == "7" &&
                result.preloads.at(0).value == "B6",
            "grouped shifted forward target should preload R7=B6");
    const int indirect_conditions = static_cast<int>(
        std::count_if(result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Op && item.opcode == 0xe7;
        }));
    require(indirect_conditions == 2,
            "grouped shifted forward rewrite should emit two indirect conditions");
    const std::optional<core::IndirectAddressEvaluation> decoded =
        core::evaluate_indirect_address("7", "B6", core::IndirectOperationKind::Flow);
    require(decoded.has_value() && decoded->actual_flow_target == 4,
            "grouped shifted selector should decode to final address 4");
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::label("base"),      resumable_stop(),
        stop_tail_loop_back(), digit(),
        MachineItem::label("duplicate"), resumable_stop(),
        stop_tail_loop_back(), digit(),
    };

    const core::PostLayoutIndirectFlowResult result = core::optimize_post_layout_stop_tail_reuse(
        program,
        {PreloadReport{.register_name = "8", .value = "B2", .counts_against_program = false},
         PreloadReport{.register_name = "b", .value = "0"}});

    require(result.applied == 1,
            "post-layout stop-tail reuse should reuse an existing preloaded stop tail");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "post-layout stop-tail reuse should remove one continuation cell");
    const auto duplicate_it =
        std::find_if(result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Label && item.name == "duplicate";
        });
    require(duplicate_it != result.items.end(), "stop-tail test should keep duplicate label");
    const std::size_t duplicate_index =
        static_cast<std::size_t>(std::distance(result.items.begin(), duplicate_it));
    require(result.items.at(duplicate_index + 1).kind == MachineItemKind::Op &&
                result.items.at(duplicate_index + 1).opcode == 0x88,
            "duplicate stop tail should become K BP 8");
    require(!result.optimizations.empty() &&
                result.optimizations.at(0).name == "post-layout-stop-tail-reuse",
            "stop-tail reuse should report the TS optimization name");
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::label("base"),
        resumable_stop(),
        stop_tail_loop_back(),
    };
    for (int index = 0; index < 8; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("zero_tail"));
    program.push_back(digit());
    program.push_back(resumable_stop());
    program.push_back(stop_tail_loop_back());
    program.push_back(MachineItem::label("late_target"));
    program.push_back(resumable_stop());

    const core::PostLayoutIndirectFlowResult result = core::optimize_post_layout_stop_tail_reuse(
        program,
        {PreloadReport{.register_name = "8", .value = "B2", .counts_against_program = false},
         PreloadReport{.register_name = "7", .value = "13", .counts_against_program = false},
         PreloadReport{.register_name = "b", .value = "0"}});

    require(result.applied == 1,
            "post-layout stop-tail reuse should handle zero-prefixed stop tails");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "zero-prefixed stop-tail reuse should remove one continuation cell");
    const auto zero_it =
        std::find_if(result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Label && item.name == "zero_tail";
        });
    require(zero_it != result.items.end(), "zero-tail test should keep zero_tail label");
    const std::size_t zero_index =
        static_cast<std::size_t>(std::distance(result.items.begin(), zero_it));
    require(result.items.at(zero_index + 1).kind == MachineItemKind::Op &&
                result.items.at(zero_index + 1).opcode == 0x00,
            "zero-prefixed stop-tail reuse should keep the leading zero");
    require(result.items.at(zero_index + 2).kind == MachineItemKind::Op &&
                result.items.at(zero_index + 2).opcode == 0x88,
            "zero-prefixed stop-tail reuse should replace the stop with K BP 8");
    require(std::any_of(result.preloads.begin(), result.preloads.end(),
                        [](const PreloadReport& preload) {
                          return preload.register_name == "7" && preload.value == "12" &&
                                 !preload.counts_against_program;
                        }),
            "zero-prefixed stop-tail reuse should keep shifted selector R7 canonical at 12");
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::label("base"),      MachineItem::op(0x50, "С/П"),
        MachineItem::op(0x8b, "К БП b"), MachineItem::op(0x57, "F x!=0"),
        MachineItem::address("shim"),    digit(),
        MachineItem::label("shim"),      MachineItem::op(0x88, "К БП 8"),
    };

    const core::PostLayoutIndirectFlowResult result = core::optimize_post_layout_stop_tail_reuse(
        program,
        {PreloadReport{.register_name = "8", .value = "B2", .counts_against_program = false}});

    require(result.applied == 0 &&
                result.items.size() == program.size() &&
                std::equal(result.items.begin(), result.items.end(), program.begin(),
                           machine_items_equal),
            "an unbound indirect entry must not authorize deletion of a shim operand");
    require(result.preloads.size() == 1 && result.preloads.front().value == "B2",
            "an unproved shim transaction must retain its original selector word");
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::label("main"),
        digit(),
    };
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(terminal_stop());

    auto unknown_stop = program;
    unknown_stop.back().stop_disposition = StopDisposition::Unknown;
    require(core::optimize_post_layout_stop_tail_reuse(
                unknown_stop, {PreloadReport{.register_name = "8", .value = "B6"}}).applied == 0,
            "an unknown stop continuation must not authorize address-cell deletion");

    const core::PostLayoutIndirectFlowResult result = core::optimize_post_layout_stop_tail_reuse(
        program,
        {PreloadReport{.register_name = "8", .value = "B6", .counts_against_program = false}});

    require(result.applied == 1, "post-layout stop-tail reuse should reuse existing selector flow");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "existing selector flow should remove the direct address cell");
    require(std::none_of(result.items.begin(), result.items.end(),
                         [](const MachineItem& item) {
                           return item.kind == MachineItemKind::Address &&
                                  std::get<std::string>(item.target) == "target";
                         }),
            "existing selector flow should remove the direct target address");
    require(std::any_of(result.items.begin(), result.items.end(),
                        [](const MachineItem& item) {
                          return item.kind == MachineItemKind::Op && item.opcode == 0x88;
                        }),
            "existing selector flow should emit K BP 8");
    require(result.preloads.size() == 1 && result.preloads.at(0).register_name == "8" &&
                result.preloads.at(0).value == "B5",
            "existing selector flow should retarget R8 to B5");
    const std::optional<core::IndirectAddressEvaluation> decoded =
        core::evaluate_indirect_address("8", "B5", core::IndirectOperationKind::Flow);
    require(decoded.has_value() && decoded->actual_flow_target == 3,
            "retargeted existing selector should decode to final target address 3");
    require(std::any_of(result.optimizations.begin(), result.optimizations.end(),
                        [](const auto& optimization) {
                          return optimization.name == "post-layout-existing-selector-flow";
                        }),
            "existing selector flow should report the TS optimization name");

    const auto observe = [](const std::vector<MachineItem>& items, const std::string& word) {
      emulator::MK61 calc;
      require(calc.load_program(resolved_opcodes(items)).diagnostics.empty(),
              "selector relocation ROM fixture must load");
      calc.set_register("8", word);
      calc.input_number("19", true);
      calc.press_sequence({"В/О", "С/П"});
      require(calc.run_until_stable(200, 6).stopped,
              "selector relocation ROM fixture must stop");
      std::vector<std::string> state;
      for (const std::string reg : {"X", "Y", "Z", "T", "X1"})
        state.push_back(calc.read_register(reg));
      calc.press("ВП");
      state.push_back(calc.display_text());
      return state;
    };
    require(observe(program, "L6") == observe(result.items, "L5"),
            "retargeting a raw selector must preserve stack, X1 and exponent-entry state");
  }

  {
    const auto pause = [] {
      auto stop = MachineItem::op(0x50, "stop");
      stop.stop_disposition = StopDisposition::Resumable;
      return stop;
    };
    const auto observe = [](const std::vector<MachineItem>& program) {
      emulator::MK61 calc;
      require(calc.load_program(resolved_opcodes(program)).diagnostics.empty(),
              "late tail-call ROM fixture must load");
      calc.set_register("8", "0");
      calc.press_sequence({"В/О", "С/П"});
      std::vector<std::string> observations;
      for (int phase = 0; phase < 3; ++phase) {
        require(calc.run_until_stable(200, 6).stopped,
                "late tail-call fixture must reach each prompt");
        for (const std::string reg : {"X", "Y", "Z", "T", "X1", "0", "2"})
          observations.push_back(calc.read_register(reg));
        if (phase < 2)
          calc.press_sequence({"С/П"});
      }
      calc.press_sequence({"ВП"});
      observations.push_back(calc.display_text());
      return observations;
    };
    for (const bool indirect : {false, true}) {
      auto proc = MachineItem::label("worker");
      proc.procedure_boundary = "start";
      std::vector<MachineItem> program = {
          MachineItem::label("main"), MachineItem::op(0x07, "7"),
          MachineItem::op(0x42, "store 2"), pause(),
          MachineItem::op(0x53, "call"), MachineItem::address("worker"), pause(),
          MachineItem::op(0x53, "call"), MachineItem::address("worker")};
      std::vector<PreloadReport> preloads;
      if (indirect) {
        auto loop = MachineItem::op(0x88, "indirect jump");
        loop.indirect_flow_targets = std::vector<IrTarget>{std::string("main")};
        program.push_back(loop);
        preloads.push_back(PreloadReport{.register_name = "8", .value = "0"});
      } else {
        program.push_back(MachineItem::op(0x51, "jump"));
        program.push_back(MachineItem::address("main"));
      }
      program.push_back(proc);
      program.push_back(MachineItem::op(0x01, "1"));
      program.push_back(MachineItem::op(0x40, "store 0"));
      program.push_back(MachineItem::op(0x52, "return"));
      const auto result = core::optimize_post_layout_stop_tail_reuse(program, preloads);
      require(result.applied == 0,
              "neither a direct nor an indirect loop continuation may become empty return 01");
      require(observe(result.items) == observe(program),
              "late packing must preserve resumptions, data stack, X1 and X2");

      // Reproduce the old natural-fallthrough rewrite independently: deleting
      // both transfers reaches the callee without a frame and skips cell 00.
      auto broken = program;
      broken.erase(broken.begin() + 7, broken.begin() + (indirect ? 10 : 11));
      require(observe(broken) != observe(program),
              "ROM must reject the old call-and-loop-back deletion");
    }
  }

  {
    MachineItem proc = MachineItem::label("finish_turn");
    proc.procedure_boundary = "start";
    std::vector<MachineItem> program = {
        MachineItem::label("main"),
        digit(),
        MachineItem::op(0x53, "ПП"),
        MachineItem::address("finish_turn"),
        MachineItem::op(0x88, "К БП 8"),
        proc,
        digit(),
        MachineItem::op(0x52, "В/О"),
    };
    program.at(2).comment = "proc call finish_turn";

    const core::PostLayoutIndirectFlowResult result = core::optimize_post_layout_stop_tail_reuse(
        program,
        {PreloadReport{.register_name = "8", .value = "B2", .counts_against_program = false}});

    require(result.applied == 0 && result.items.size() == program.size(),
            "post-layout packing must preserve the call frame for continuation 00");
  }

  {
    MachineItem proc = MachineItem::label("finish_turn");
    proc.procedure_boundary = "start";
    std::vector<MachineItem> program = {
        MachineItem::label("main"),
        digit(),
        MachineItem::op(0x53, "ПП"),
        MachineItem::address("finish_turn"),
        MachineItem::label("unreferenced_loop_back_cell"),
        MachineItem::op(0x88, "К БП 8"),
        proc,
        digit(),
        MachineItem::op(0x52, "В/О"),
    };
    program.at(2).comment = "proc call finish_turn";
    const auto result = core::optimize_post_layout_stop_tail_reuse(
        program,
        {PreloadReport{.register_name = "8", .value = "B2", .counts_against_program = false}});
    require(result.applied == 0 && result.items.size() == program.size(),
            "an unreferenced label must not authorize an incorrect empty-stack return");
  }

  {
    MachineItem proc = MachineItem::label("finish_turn");
    proc.procedure_boundary = "start";
    std::vector<MachineItem> program = {
        MachineItem::label("main"),
        MachineItem::op(0x5e, "F x=0"),
        MachineItem::address("loop_back_entry"),
        digit(),
        MachineItem::op(0x53, "ПП"),
        MachineItem::address("finish_turn"),
        MachineItem::label("loop_back_entry"),
        MachineItem::op(0x88, "К БП 8"),
        proc,
        digit(),
        MachineItem::op(0x52, "В/О"),
    };
    program.at(4).comment = "proc call finish_turn";
    const auto result = core::optimize_post_layout_stop_tail_reuse(
        program,
        {PreloadReport{.register_name = "8", .value = "B2", .counts_against_program = false}});
    require(result.applied == 0 && result.items.size() == program.size(),
            "a direct external entry into the removed loop-back cell must reject fallthrough");
  }

  {
    MachineItem proc = MachineItem::label("finish_turn");
    proc.procedure_boundary = "start";
    std::vector<MachineItem> program = {
        MachineItem::label("main"),
        digit(),
        MachineItem::op(0x53, "ПП"),
        MachineItem::address("finish_turn"),
        MachineItem::op(0x51, "БП"),
        MachineItem::address("main"),
        proc,
        digit(),
        MachineItem::op(0x52, "В/О"),
    };
    program.at(2).comment = "proc call finish_turn";

    const core::PostLayoutIndirectFlowResult result = core::optimize_post_layout_stop_tail_reuse(
        program,
        {PreloadReport{.register_name = "8", .value = "B8", .counts_against_program = false}});

    const auto calls = std::count_if(result.items.begin(), result.items.end(),
                                    [](const MachineItem& item) {
      return item.kind == MachineItemKind::Op &&
             (item.opcode == 0x53 || (item.opcode >= 0xa0 && item.opcode <= 0xae));
    });
    require(calls == 1,
            "packing may shorten a call but must retain its real return frame");
    require(std::any_of(result.items.begin(), result.items.end(),
                        [](const MachineItem& item) {
                          return item.kind == MachineItemKind::Op && item.opcode == 0x51;
                        }),
            "the explicit continuation to 00 must remain after a returning call");
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::op(0x00, "0"),
        MachineItem::op(0x0a, "."),
        MachineItem::op(0x05, "5"),
        MachineItem::op(0x40, "X->П 0"),
    };
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    for (int index = 0; index < 94; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_fractional_r0_flow(program);

    require(result.applied == 1,
            "fractional R0 flow should rewrite when the final target is address 99");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "fractional R0 flow should shrink by one cell");
    require(std::any_of(result.items.begin(), result.items.end(),
                        [](const MachineItem& item) {
                          return item.kind == MachineItemKind::Op && item.opcode == 0x80;
                        }),
            "fractional R0 jump should emit K BP 0");
    require(
        std::none_of(result.items.begin(), result.items.end(),
                     [](const MachineItem& item) { return item.kind == MachineItemKind::Address; }),
        "fractional R0 jump should remove the address cell");
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::op(0x00, "0"),
        MachineItem::op(0x0a, "."),
        MachineItem::op(0x05, "5"),
        MachineItem::op(0x40, "X->П 0"),
    };
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    for (int index = 0; index < 93; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_fractional_r0_flow(program);

    require(result.applied == 0,
            "fractional R0 flow should keep code when final target is not address 99");
    require(result.items.size() == program.size(),
            "fractional R0 no-op should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "fractional R0 no-op should be byte-identical");
    }
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::op(0x00, "0"),        MachineItem::op(0x0a, "."),
        MachineItem::op(0x05, "5"),        MachineItem::op(0x40, "X->П 0"),
        MachineItem::op(0xd7, "К П->X 7"),
    };
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    for (int index = 0; index < 93; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_fractional_r0_flow(program);

    require(result.applied == 1,
            "fractional R0 flow should survive unrelated indirect memory access");
    require(std::any_of(result.items.begin(), result.items.end(),
                        [](const MachineItem& item) {
                          return item.kind == MachineItemKind::Op && item.opcode == 0x80;
                        }),
            "fractional R0 flow through unrelated memory should emit K BP 0");
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::op(0x00, "0"),
        MachineItem::op(0x0a, "."),
        MachineItem::op(0x05, "5"),
        MachineItem::op(0x40, "X->П 0"),
    };
    const std::vector<MachineItem> branch = call("target");
    program.insert(program.end(), branch.begin(), branch.end());
    for (int index = 0; index < 94; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x52, "В/О"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_fractional_r0_flow(program);

    require(result.applied == 1,
            "fractional R0 flow should rewrite calls whose target lands at address 99");
    require(std::any_of(result.items.begin(), result.items.end(),
                        [](const MachineItem& item) {
                          return item.kind == MachineItemKind::Op && item.opcode == 0xa0;
                        }),
            "fractional R0 call should emit K PP 0");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x07, "7"));
    for (int index = 0; index < 5; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1, "address/code overlay should apply to a labeled single-cell op");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "address/code overlay should remove the overlaid executable cell");
    require(result.items.at(0).kind == MachineItemKind::Op && result.items.at(0).opcode == 0x51,
            "address/code overlay should keep the direct jump op");
    require(result.items.at(1).kind == MachineItemKind::Label && result.items.at(1).name == "entry",
            "address/code overlay should move the entry label onto the address byte");
    require(result.items.at(2).kind == MachineItemKind::Address &&
                std::get<std::string>(result.items.at(2).target) == "target",
            "address/code overlay should keep the original branch target");
    require(std::none_of(result.items.begin(), result.items.end(),
                         [](const MachineItem& item) {
                           return item.kind == MachineItemKind::Op && item.opcode == 0x07;
                         }),
            "address/code overlay should remove the original executable op");
    require(!result.optimizations.empty() &&
                result.optimizations.at(0).name == "address-code-overlay",
            "address/code overlay should report the TS optimization name");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x01, "1"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1,
            "address/code overlay should apply when the target label lands on its address byte");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "self-target address/code overlay should remove the overlaid executable cell");
    require(result.items.at(0).kind == MachineItemKind::Op && result.items.at(0).opcode == 0x51,
            "self-target address/code overlay should keep the direct jump op");
    require(result.items.at(1).kind == MachineItemKind::Label &&
                result.items.at(1).name == "target",
            "self-target address/code overlay should move the target label onto the address byte");
    require(result.items.at(2).kind == MachineItemKind::Address &&
                std::get<std::string>(result.items.at(2).target) == "target",
            "self-target address/code overlay should keep the original branch target");
    require(std::none_of(result.items.begin(), result.items.end(),
                         [](const MachineItem& item) {
                           return item.kind == MachineItemKind::Op && item.opcode == 0x01;
                         }),
            "self-target address/code overlay should remove the original executable op");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x51, "БП"));
    program.push_back(MachineItem::address("done"));
    for (int index = 0; index < 48; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));
    program.push_back(MachineItem::label("done"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1,
            "address/code overlay should overlay address-taking ops when their operand remains");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "address-taking overlay should remove only the opcode cell");
    require(result.items.at(0).kind == MachineItemKind::Op && result.items.at(0).opcode == 0x51,
            "address-taking overlay should keep the outer direct jump op");
    require(result.items.at(1).kind == MachineItemKind::Label && result.items.at(1).name == "entry",
            "address-taking overlay should move entry onto the outer address byte");
    require(result.items.at(2).kind == MachineItemKind::Address &&
                std::get<std::string>(result.items.at(2).target) == "target",
            "address-taking overlay should keep the outer branch target");
    require(result.items.at(3).kind == MachineItemKind::Address &&
                std::get<std::string>(result.items.at(3).target) == "done",
            "address-taking overlay should keep the overlaid op operand");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::address(7));
    for (int index = 0; index < 5; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1,
            "address/code overlay should overlay orphan address bytes as executable cells");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "orphan address overlay should remove the original address byte");
    require(result.items.at(1).kind == MachineItemKind::Label && result.items.at(1).name == "entry",
            "orphan address overlay should move entry onto the branch address byte");
    require(result.items.at(2).kind == MachineItemKind::Address &&
                std::get<std::string>(result.items.at(2).target) == "target",
            "orphan address overlay should keep the outer branch target");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("entry"));
    MachineItem formal_byte = MachineItem::address(55);
    formal_byte.formal_opcode = 0x55;
    formal_byte.comment = "formal K1 byte";
    program.push_back(formal_byte);
    for (int index = 0; index < 53; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1,
            "address/code overlay should overlay formal address bytes as executable cells");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "formal address-byte overlay should remove the original formal address cell");
    require(result.items.at(1).kind == MachineItemKind::Label && result.items.at(1).name == "entry",
            "formal address-byte overlay should move entry onto the branch address byte");
    require(std::none_of(result.items.begin(), result.items.end(),
                         [](const MachineItem& item) {
                           return item.kind == MachineItemKind::Address &&
                                  item.formal_opcode.has_value() && *item.formal_opcode == 0x55;
                         }),
            "formal address-byte overlay should remove the original formal opcode");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> branch = jump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0xb5, "К X->П 5"));
    program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1,
            "address/code overlay should use a formal alias for the outer address byte");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "formal alias overlay should remove the original executable cell");
    require(result.items.at(2).kind == MachineItemKind::Address &&
                std::get<std::string>(result.items.at(2).target) == "target" &&
                result.items.at(2).formal_opcode.has_value() &&
                *result.items.at(2).formal_opcode == 0xb5,
            "formal alias overlay should preserve the label target through formalOpcode B5");
    require(std::none_of(result.items.begin(), result.items.end(),
                         [](const MachineItem& item) {
                           return item.kind == MachineItemKind::Op && item.opcode == 0xb5;
                         }),
            "formal alias overlay should remove the original executable op");
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::label("top"),
        MachineItem::op(0x51, "БП"),
    };
    MachineItem formal_branch = MachineItem::address(105);
    formal_branch.formal_opcode = 0xa5;
    formal_branch.comment = "short-side formal address to 00";
    program.push_back(formal_branch);
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0xa5, "К ПП 5"));
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1,
            "address/code overlay should allow formal branch addresses whose actual target is "
            "before the removed cell");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "formal branch address overlay should remove the original executable cell");
    require(result.items.at(1).kind == MachineItemKind::Op && result.items.at(1).opcode == 0x51,
            "formal branch address overlay should keep the direct jump op");
    require(result.items.at(2).kind == MachineItemKind::Label && result.items.at(2).name == "entry",
            "formal branch address overlay should move entry onto the formal address byte");
    require(result.items.at(3).kind == MachineItemKind::Address &&
                std::get<int>(result.items.at(3).target) == 105 &&
                result.items.at(3).formal_opcode.has_value() &&
                *result.items.at(3).formal_opcode == 0xa5,
            "formal branch address overlay should preserve the branch formal opcode");
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::op(0x51, "БП"),
        MachineItem::address(7),
        MachineItem::label("entry"),
        MachineItem::op(0x07, "7"),
    };
    for (int index = 0; index < 5; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::op(0x50, "С/П"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 0,
            "address/code overlay should refuse fixed numeric branch targets that would shift");
    require(result.items.size() == program.size(),
            "fixed numeric rejection should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "fixed numeric rejection should preserve items exactly");
    }
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> branch = call("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x07, "7"));
    for (int index = 0; index < 5; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    const std::vector<MachineItem> terminal_loop = jump("target");
    program.insert(program.end(), terminal_loop.begin(), terminal_loop.end());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1,
            "address/code overlay should apply to call continuations with terminal targets");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "terminal-call overlay should remove the overlaid executable cell");
    require(result.items.at(0).kind == MachineItemKind::Op && result.items.at(0).opcode == 0x53,
            "terminal-call overlay should keep the direct call op");
    require(result.items.at(1).kind == MachineItemKind::Label && result.items.at(1).name == "entry",
            "terminal-call overlay should move the continuation label onto the call address byte");
    require(result.items.at(2).kind == MachineItemKind::Address &&
                std::get<std::string>(result.items.at(2).target) == "target",
            "terminal-call overlay should keep the original call target");
    require(std::none_of(result.items.begin(), result.items.end(),
                         [](const MachineItem& item) {
                           return item.kind == MachineItemKind::Op && item.opcode == 0x07;
                         }),
            "terminal-call overlay should remove the original continuation op");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> branch = call("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x07, "7"));
    for (int index = 0; index < 5; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x52, "В/О"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 0,
            "address/code overlay should reject call continuations whose target returns");
    require(result.items.size() == program.size(),
            "returning-call rejection should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "returning-call rejection should preserve items exactly");
    }
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> outer_jump = jump("target");
    program.insert(program.end(), outer_jump.begin(), outer_jump.end());
    const std::vector<MachineItem> skip_entry = jump("after_entry");
    program.insert(program.end(), skip_entry.begin(), skip_entry.end());
    program.push_back(MachineItem::label("entry"));
    MachineItem indirect_jump = MachineItem::op(0x8e, "К БП e");
    indirect_jump.comment = "proved distant overlay indirect-target=0";
    program.push_back(indirect_jump);
    program.push_back(MachineItem::label("after_entry"));
    for (int index = 0; index < 90; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));
    const std::vector<MachineItem> entry_jump = jump("entry");
    program.insert(program.end(), entry_jump.begin(), entry_jump.end());

    std::vector<MachineItem> unproved_program = program;
    const auto unproved_jump =
        std::find_if(unproved_program.begin(), unproved_program.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Op && item.opcode == 0x8e;
        });
    require(unproved_jump != unproved_program.end(),
            "indirect-jump overlay fixture should contain its candidate opcode");
    unproved_jump->comment.reset();
    const core::PostLayoutIndirectFlowResult unproved =
        core::optimize_post_layout_address_code_overlay(unproved_program);
    require(unproved.applied == 0,
            "distant indirect-jump overlay should require a final target artifact");

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1,
            "address/code overlay should move a distant unconditional indirect jump");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "indirect-jump overlay should remove the original executable cell");
    const auto entry =
        std::find_if(result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Label && item.name == "entry";
        });
    require(entry != result.items.end() && std::next(entry) != result.items.end() &&
                std::next(entry)->kind == MachineItemKind::Address &&
                std::next(entry)->formal_opcode.has_value() &&
                *std::next(entry)->formal_opcode == 0x8e,
            "indirect-jump overlay should execute the formal address byte at the moved entry");
    require(std::none_of(result.items.begin(), result.items.end(),
                         [](const MachineItem& item) {
                           return item.kind == MachineItemKind::Op && item.opcode == 0x8e;
                         }),
            "indirect-jump overlay should remove the original indirect jump opcode");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> outer_jump = jump("target");
    program.insert(program.end(), outer_jump.begin(), outer_jump.end());
    const std::vector<MachineItem> relocated_continuation = jump("done");
    program.insert(program.end(), relocated_continuation.begin(), relocated_continuation.end());
    for (int index = 0; index < 3; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));
    const std::vector<MachineItem> skip_entry = jump("after_entry");
    program.insert(program.end(), skip_entry.begin(), skip_entry.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x07, "7"));
    const std::vector<MachineItem> original_continuation = jump("done");
    program.insert(program.end(), original_continuation.begin(), original_continuation.end());
    program.push_back(MachineItem::label("after_entry"));
    program.push_back(MachineItem::op(0x50, "С/П"));
    program.push_back(MachineItem::label("done"));
    program.push_back(MachineItem::op(0x50, "С/П"));
    const std::vector<MachineItem> entry_jump = jump("entry");
    program.insert(program.end(), entry_jump.begin(), entry_jump.end());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 1,
            "address/code overlay should move a distant op across equivalent jump tails");
    require(core::machine_cell_count(result.items) == core::machine_cell_count(program) - 1,
            "equivalent-continuation overlay should remove the original executable cell");
    const auto entry =
        std::find_if(result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Label && item.name == "entry";
        });
    require(entry != result.items.end() && std::next(entry) != result.items.end() &&
                std::next(entry)->kind == MachineItemKind::Address,
            "equivalent-continuation overlay should move the entry label onto the address byte");
    require(std::none_of(result.items.begin(), result.items.end(),
                         [](const MachineItem& item) {
                           return item.kind == MachineItemKind::Op && item.opcode == 0x07;
                         }),
            "equivalent-continuation overlay should remove the original opcode");

    std::vector<MachineItem> mismatched = program;
    const auto old_tail =
        std::find_if(mismatched.begin(), mismatched.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Label && item.name == "entry";
        });
    require(old_tail != mismatched.end(),
            "equivalent-continuation fixture should contain its old entry");
    const auto old_tail_address =
        std::find_if(std::next(old_tail, 2), mismatched.end(),
                     [](const MachineItem& item) { return item.kind == MachineItemKind::Address; });
    require(old_tail_address != mismatched.end(),
            "equivalent-continuation fixture should contain its old jump operand");
    old_tail_address->target = std::string("after_entry");
    const core::PostLayoutIndirectFlowResult rejected =
        core::optimize_post_layout_address_code_overlay(mismatched);
    require(rejected.applied == 0,
            "address/code overlay should reject different old and new jump tails");
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> branch = cjump("target");
    program.insert(program.end(), branch.begin(), branch.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x07, "7"));
    for (int index = 0; index < 5; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x52, "В/О"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 0,
            "address/code overlay should reject conditional branch continuations");
    require(result.items.size() == program.size(),
            "conditional rejection should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "conditional rejection should preserve items exactly");
    }
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> sub_call = call("sub");
    program.insert(program.end(), sub_call.begin(), sub_call.end());
    program.push_back(digit());
    const std::vector<MachineItem> after_jump = jump("after");
    program.insert(program.end(), after_jump.begin(), after_jump.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x07, "7"));
    program.push_back(digit());
    program.push_back(digit());
    program.push_back(MachineItem::label("sub"));
    program.push_back(MachineItem::op(0x52, "В/О"));
    program.push_back(MachineItem::label("after"));
    program.push_back(MachineItem::op(0x50, "С/П"));
    const std::vector<MachineItem> entry_jump = jump("entry");
    program.insert(program.end(), entry_jump.begin(), entry_jump.end());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 0,
            "address/code overlay should keep separate entries off returning-call flows");
    require(result.items.size() == program.size(),
            "returning-call separate-entry rejection should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "returning-call separate-entry rejection should preserve items exactly");
    }
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> target_jump = jump("target");
    program.insert(program.end(), target_jump.begin(), target_jump.end());
    program.push_back(MachineItem::op(0x02, "2"));
    const std::vector<MachineItem> after_jump = jump("after");
    program.insert(program.end(), after_jump.begin(), after_jump.end());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x00, "0"));
    program.push_back(MachineItem::op(0x50, "С/П"));
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x50, "С/П"));
    program.push_back(MachineItem::label("after"));
    program.push_back(MachineItem::op(0x50, "С/П"));
    const std::vector<MachineItem> entry_jump = jump("entry");
    program.insert(program.end(), entry_jump.begin(), entry_jump.end());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 0,
            "address/code overlay should not move digits into numeric-entry continuations");
    require(result.items.size() == program.size(),
            "numeric-entry rejection should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "numeric-entry rejection should preserve items exactly");
    }
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> sub_call = call("sub");
    program.insert(program.end(), sub_call.begin(), sub_call.end());
    program.push_back(digit());
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x07, "7"));
    program.push_back(digit());
    program.push_back(digit());
    program.push_back(digit());
    program.push_back(MachineItem::label("sub"));
    program.push_back(MachineItem::op(0x52, "В/О"));
    const std::vector<MachineItem> entry_jump = jump("entry");
    program.insert(program.end(), entry_jump.begin(), entry_jump.end());

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 0,
            "address/code overlay should keep labeled entries reached by ordinary fallthrough");
    require(result.items.size() == program.size(),
            "ordinary-fallthrough rejection should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "ordinary-fallthrough rejection should preserve items exactly");
    }
  }

  {
    std::vector<MachineItem> program;
    const std::vector<MachineItem> entry_call = call("entry");
    program.insert(program.end(), entry_call.begin(), entry_call.end());
    program.push_back(digit());
    program.push_back(MachineItem::op(0x50, "С/П"));
    program.push_back(MachineItem::label("entry"));
    program.push_back(MachineItem::op(0x07, "7"));
    program.push_back(digit());
    program.push_back(MachineItem::op(0x52, "В/О"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 0,
            "address/code overlay should keep returning call targets off their own address byte");
    require(result.items.size() == program.size(),
            "returning target rejection should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "returning target rejection should preserve items exactly");
    }
  }

  {
    std::vector<MachineItem> program = {
        MachineItem::op(0x57, "F x!=0"),
        MachineItem::address("target"),
        MachineItem::label("entry"),
        MachineItem::op(0x07, "7"),
    };
    for (int index = 0; index < 5; ++index)
      program.push_back(digit());
    program.push_back(MachineItem::label("target"));
    program.push_back(MachineItem::op(0x52, "В/О"));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_address_code_overlay(program);

    require(result.applied == 0,
            "address/code overlay should reject conditional x!=0 continuations");
    require(result.items.size() == program.size(),
            "x!=0 conditional rejection should preserve item count");
    for (std::size_t index = 0; index < program.size(); ++index) {
      require(machine_items_equal(result.items.at(index), program.at(index)),
              "x!=0 conditional rejection should preserve items exactly");
    }
  }

  // Runtime-charged selector reuse: a direct backward call to an address that
  // a stable register provably holds on every path becomes a one-cell
  // indirect call.
  {
    const auto charged_program = [](bool clobber) {
      std::vector<MachineItem> program = {
          MachineItem::op(0x51, "БП"),
          MachineItem::address("charged_start"),
          MachineItem::label("charged_helper"),
          MachineItem::op(0x22, "F x²"),
          MachineItem::op(0x52, "В/О"),
          MachineItem::label("charged_start"),
          MachineItem::op(0x00, "0"),
          MachineItem::op(0x02, "2"),
          MachineItem::op(0x48, "X→П 8"),
      };
      if (clobber) {
        program.push_back(MachineItem::op(0x10, "+"));
        program.push_back(MachineItem::op(0x48, "X→П 8"));
      }
      program.push_back(MachineItem::op(0x53, "ПП"));
      program.push_back(MachineItem::address("charged_helper"));
      MachineItem stop = MachineItem::op(0x50, "С/П");
      stop.stop_disposition = StopDisposition::Terminal;
      program.push_back(std::move(stop));
      return program;
    };

    const std::vector<MachineItem> program = charged_program(false);
    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_stop_tail_reuse(program, {});
    require(result.applied == 1 &&
                core::machine_cell_count(result.items) ==
                    core::machine_cell_count(program) - 1,
            "a runtime-charged stable register should shorten a backward direct call");
    require(std::any_of(result.items.begin(), result.items.end(),
                        [](const MachineItem& item) {
                          return item.kind == MachineItemKind::Op && item.opcode == 0xa8 &&
                                 std::find(item.roles.begin(), item.roles.end(),
                                           "runtime-charged-selector-consumer") !=
                                     item.roles.end();
                        }),
            "the charged rewrite should emit К ПП 8 with its relayout proof role");
    require(std::any_of(result.optimizations.begin(), result.optimizations.end(),
                        [](const core::passes::AppliedOptimization& optimization) {
                          return optimization.name == "post-layout-charged-selector-flow";
                        }),
            "the charged rewrite should report its own optimization name");

    // The machine may re-deliver the selector in its raw zero-padded BCD form
    // (2 -> 00000002); that spelling is numerically identical and cannot be
    // distinguished by any machine operation, so states are compared after
    // numeric canonicalization.
    const auto canonical_number = [](std::string text) {
      std::erase(text, ' ');
      std::replace(text.begin(), text.end(), ',', '.');
      if (!text.empty() && text.back() == '.')
        text.pop_back();
      const std::size_t sign = !text.empty() && text.front() == '-' ? 1U : 0U;
      std::size_t nonzero = sign;
      while (nonzero + 1U < text.size() && text.at(nonzero) == '0' &&
             std::isdigit(static_cast<unsigned char>(text.at(nonzero + 1U))) != 0) {
        ++nonzero;
      }
      return text.substr(0, sign) + text.substr(nonzero);
    };
    std::vector<std::pair<std::string, std::string>> observed;
    for (const std::vector<MachineItem>* variant : {&program, &result.items}) {
      emulator::MK61 calc;
      calc.load_program(resolved_opcodes(*variant));
      calc.press("В/О");
      calc.press("С/П");
      const emulator::RunResult run = calc.run_until_stable(300, 5);
      require(run.stopped, "both charged-selector layouts should stop");
      observed.emplace_back(canonical_number(calc.read_register("x")),
                            canonical_number(calc.read_register("8")));
    }
    require(observed.at(0) == observed.at(1),
            "the charged-selector rewrite should preserve the numeric X and R8 state");

    const std::vector<MachineItem> clobbered = charged_program(true);
    const core::PostLayoutIndirectFlowResult rejected =
        core::optimize_post_layout_stop_tail_reuse(clobbered, {});
    require(rejected.applied == 0,
            "an unknown overwrite between the charge and the call must reject the rewrite");
    require(std::none_of(rejected.items.begin(), rejected.items.end(),
                         [](const MachineItem& item) {
                           return std::find(item.roles.begin(), item.roles.end(),
                                            "runtime-charged-selector-consumer") !=
                                  item.roles.end();
                         }),
            "a rejected charged rewrite must not manufacture a relayout proof role");

    // All four ordinary X-condition families may reuse the same proved
    // runtime selector. Their direct fallthrough updates hidden X2 whereas
    // the indirect form preserves it, so the conversion is legal only when
    // every fallthrough path overwrites X2 before observation.
    const auto charged_conditional_program = [](int condition_opcode,
                                                 const std::string& mnemonic,
                                                 int condition_value,
                                                 bool restore_x2) {
      std::vector<MachineItem> conditional = {
          MachineItem::op(0x51, "БП"),
          MachineItem::address("conditional_start"),
          MachineItem::label("conditional_target"),
      };
      MachineItem target_stop = MachineItem::op(0x50, "С/П");
      target_stop.stop_disposition = StopDisposition::Terminal;
      conditional.push_back(std::move(target_stop));
      conditional.push_back(MachineItem::label("conditional_start"));
      conditional.push_back(MachineItem::op(0x00, "0"));
      conditional.push_back(MachineItem::op(0x02, "2"));
      conditional.push_back(MachineItem::op(0x48, "X->П 8"));
      conditional.push_back(MachineItem::op(condition_value, std::to_string(condition_value)));
      conditional.push_back(MachineItem::op(condition_opcode, mnemonic));
      conditional.push_back(MachineItem::address("conditional_target"));
      conditional.push_back(MachineItem::op(restore_x2 ? 0x0a : 0x0d,
                                             restore_x2 ? "." : "Cx"));
      MachineItem fallthrough_stop = MachineItem::op(0x50, "С/П");
      fallthrough_stop.stop_disposition = StopDisposition::Terminal;
      conditional.push_back(std::move(fallthrough_stop));
      return conditional;
    };

    const std::vector<std::tuple<int, std::string, int>> conditional_families = {
        {0x57, "F x!=0", 0x78},
        {0x59, "F x>=0", 0x98},
        {0x5c, "F x<0", 0xc8},
        {0x5e, "F x=0", 0xe8},
    };
    for (const auto& [direct_opcode, mnemonic, indirect_opcode] :
         conditional_families) {
      for (const int condition_value : {0, 1}) {
        const std::vector<MachineItem> direct = charged_conditional_program(
            direct_opcode, mnemonic, condition_value, false);
        const core::PostLayoutIndirectFlowResult conditional_result =
            core::optimize_post_layout_charged_selector_flow(direct, {});
        require(conditional_result.applied == 1 &&
                    core::machine_cell_count(conditional_result.items) ==
                        core::machine_cell_count(direct) - 1,
                "a runtime-charged selector should shorten a conditional after "
                "proved X2 reconvergence");
        require(std::any_of(conditional_result.items.begin(),
                            conditional_result.items.end(),
                            [&](const MachineItem& item) {
                              return item.kind == MachineItemKind::Op &&
                                     item.opcode == indirect_opcode;
                            }),
                "charged conditional rewrite should emit the matching K family through R8");

        std::vector<std::pair<std::string, std::string>> conditional_observed;
        for (const std::vector<MachineItem>* variant :
             {&direct, &conditional_result.items}) {
          emulator::MK61 calc;
          calc.load_program(resolved_opcodes(*variant));
          calc.press("В/О");
          calc.press("С/П");
          const emulator::RunResult run = calc.run_until_stable(100, 5);
          require(run.stopped, "both charged conditional layouts should stop");
          conditional_observed.emplace_back(
              canonical_number(calc.read_register("x")),
              canonical_number(calc.read_register("8")));
        }
        require(conditional_observed.at(0) == conditional_observed.at(1),
                "charged conditional rewrite should preserve observable state");
      }
    }

    const std::vector<MachineItem> x2_observer = charged_conditional_program(
        0x5e, "F x=0", 0, true);
    const core::PostLayoutIndirectFlowResult x2_rejected =
        core::optimize_post_layout_charged_selector_flow(x2_observer, {});
    require(x2_rejected.applied == 0,
            "a fallthrough X2 restore before reconvergence must reject charged conditional "
            "reuse");
  }

  // Deleting a direct-flow operand may move a compiler-marked runtime
  // selector target. The transaction must rebind the decimal charge and then
  // independently prove that the charged register reaches the same typed
  // target. An unmarked or data-dependent charge remains immovable.
  {
    const auto late_bound_program = [](bool poison_selector) {
      std::vector<MachineItem> program = {
          MachineItem::op(0x51, "БП"),
          MachineItem::address("main"),
          MachineItem::label("helper"),
          MachineItem::op(0x01, "1"),
          MachineItem::op(0x52, "В/О"),
          MachineItem::label("main"),
          MachineItem::op(0x02, "2"),
          MachineItem::op(0x48, "X->П 8"),
          MachineItem::op(0x53, "ПП"),
          MachineItem::address("helper"),
      };
      MachineItem high = MachineItem::op(0x00, "0");
      high.roles.push_back(core::make_late_bound_decimal_selector_role(
          core::LateBoundDecimalSelectorPart::High, "late_helper"));
      MachineItem low = MachineItem::op(0x00, "0");
      low.roles.push_back(core::make_late_bound_decimal_selector_role(
          core::LateBoundDecimalSelectorPart::Low, "late_helper"));
      program.push_back(std::move(high));
      program.push_back(std::move(low));
      if (poison_selector)
        program.push_back(MachineItem::op(0x10, "+"));
      program.push_back(MachineItem::op(0x49, "X->П 9"));
      MachineItem late_call = MachineItem::op(0xa9, "К ПП 9");
      late_call.indirect_flow_targets = std::vector<IrTarget>{"late_helper"};
      program.push_back(std::move(late_call));
      MachineItem stop = MachineItem::op(0x50, "С/П");
      stop.stop_disposition = StopDisposition::Terminal;
      program.push_back(std::move(stop));
      program.push_back(MachineItem::label("late_helper"));
      program.push_back(MachineItem::op(0x51, "БП"));
      MachineItem numeric_return = MachineItem::address("late_return");
      numeric_return.comment = "numeric relocation fixture";
      program.push_back(std::move(numeric_return));
      program.push_back(MachineItem::op(0x00, "0"));
      program.push_back(MachineItem::label("late_return"));
      program.push_back(MachineItem::op(0x02, "2"));
      program.push_back(MachineItem::op(0x52, "В/О"));

      const core::LateBoundDecimalSelectorResult bound =
          core::bind_late_bound_decimal_selectors(
              program, core::LateBoundDecimalSelectorOptions{
                           .minimum_target_address = 0,
                           .maximum_target_address = 99,
                       });
      require(bound.diagnostics.empty() && bound.applied == 1,
              "late-bound relocation fixture should bind one selector charge");
      std::vector<MachineItem> result = bound.items;
      int address = 0;
      std::optional<int> late_return_address;
      for (const MachineItem& item : result) {
        if (item.kind == MachineItemKind::Label) {
          if (item.name == "late_return")
            late_return_address = address;
        } else {
          ++address;
        }
      }
      require(late_return_address.has_value(),
              "numeric relocation fixture should contain its target label");
      const auto numeric_operand = std::find_if(
          result.begin(), result.end(), [](const MachineItem& item) {
            return item.kind == MachineItemKind::Address &&
                   item.comment == "numeric relocation fixture";
          });
      require(numeric_operand != result.end(),
              "numeric relocation fixture should contain its direct operand");
      numeric_operand->target = *late_return_address;
      return result;
    };

    const std::vector<MachineItem> program = late_bound_program(false);
    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_charged_selector_flow(program, {});
    require(result.applied == 1 &&
                core::machine_cell_count(result.items) ==
                    core::machine_cell_count(program) - 1,
            "a marked runtime selector should follow a profitable operand deletion");
    const auto rebound_high = std::find_if(
        result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return std::ranges::find(item.roles,
                                   "late-decimal-selector-high:late_helper") !=
                 item.roles.end();
        });
    const auto rebound_low = std::find_if(
        result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return std::ranges::find(item.roles,
                                   "late-decimal-selector-low:late_helper") !=
                 item.roles.end();
        });
    require(rebound_high != result.items.end() && rebound_low != result.items.end() &&
                rebound_high->opcode == 1 && rebound_low->opcode == 2,
            "the moved late helper should rebind from address 13 to 12");
    const auto rebound_numeric = std::find_if(
        result.items.begin(), result.items.end(), [](const MachineItem& item) {
          return item.kind == MachineItemKind::Address &&
                 item.comment == "numeric relocation fixture";
        });
    require(rebound_numeric != result.items.end() &&
                std::holds_alternative<int>(rebound_numeric->target) &&
                std::get<int>(rebound_numeric->target) == 15,
            "a numeric direct operand should follow its target command from 16 to 15");

    const auto canonical_number = [](std::string text) {
      std::erase(text, ' ');
      std::replace(text.begin(), text.end(), ',', '.');
      if (!text.empty() && text.back() == '.')
        text.pop_back();
      const std::size_t sign = !text.empty() && text.front() == '-' ? 1U : 0U;
      std::size_t nonzero = sign;
      while (nonzero + 1U < text.size() && text.at(nonzero) == '0' &&
             std::isdigit(static_cast<unsigned char>(text.at(nonzero + 1U))) != 0) {
        ++nonzero;
      }
      return text.substr(0, sign) + text.substr(nonzero);
    };
    std::vector<std::string> observed;
    for (const std::vector<MachineItem>* variant : {&program, &result.items}) {
      emulator::MK61 calc;
      calc.load_program(resolved_opcodes(*variant));
      calc.press("В/О");
      calc.press("С/П");
      const emulator::RunResult run = calc.run_until_stable(300, 5);
      require(run.stopped, "both late-bound selector layouts should stop");
      observed.push_back(canonical_number(calc.read_register("x")) + "|" +
                         canonical_number(calc.read_register("8")));
    }
    require(observed.at(0) == observed.at(1),
            "late-bound selector relocation should preserve observable execution: baseline=" +
                observed.at(0) + " candidate=" + observed.at(1));

    auto wrong_initial_digit = program;
    const auto wrong_low = std::find_if(
        wrong_initial_digit.begin(), wrong_initial_digit.end(), [](const MachineItem& item) {
          return std::ranges::find(item.roles, "late-decimal-selector-low:late_helper") !=
                 item.roles.end();
        });
    require(wrong_low != wrong_initial_digit.end(), "the initial charge must have a low digit");
    wrong_low->opcode = 0;
    wrong_low->mnemonic = "0";
    require(core::optimize_post_layout_charged_selector_flow(wrong_initial_digit, {}).applied == 0,
            "address markers must not repair an input whose real selector word was already wrong");

    const std::vector<MachineItem> poisoned = late_bound_program(true);
    const core::PostLayoutIndirectFlowResult rejected =
        core::optimize_post_layout_charged_selector_flow(poisoned, {});
    require(rejected.applied == 0,
            "a marked charge with an unproved runtime value must fail closed");
  }

  // A join of two different charged values must not prove either one, and a
  // forward flow (target after the operand cell) stays direct even when the
  // value is known.
  {
    std::vector<MachineItem> ambiguous = {
        MachineItem::op(0x51, "БП"),
        MachineItem::address("ambiguous_start"),
        MachineItem::label("ambiguous_helper"),
        MachineItem::op(0x22, "F x²"),
        MachineItem::op(0x52, "В/О"),
        MachineItem::label("ambiguous_start"),
        MachineItem::op(0x5e, "F x=0"),
        MachineItem::address("ambiguous_other"),
        MachineItem::op(0x00, "0"),
        MachineItem::op(0x02, "2"),
        MachineItem::op(0x48, "X→П 8"),
        MachineItem::op(0x51, "БП"),
        MachineItem::address("ambiguous_join"),
        MachineItem::label("ambiguous_other"),
        MachineItem::op(0x00, "0"),
        MachineItem::op(0x03, "3"),
        MachineItem::op(0x48, "X→П 8"),
        MachineItem::label("ambiguous_join"),
        MachineItem::op(0x53, "ПП"),
        MachineItem::address("ambiguous_helper"),
    };
    MachineItem stop = MachineItem::op(0x50, "С/П");
    stop.stop_disposition = StopDisposition::Terminal;
    ambiguous.push_back(std::move(stop));

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_stop_tail_reuse(ambiguous, {});
    require(std::none_of(result.optimizations.begin(), result.optimizations.end(),
                         [](const core::passes::AppliedOptimization& optimization) {
                           return optimization.name == "post-layout-charged-selector-flow";
                         }),
            "joining two different charged values must not prove a selector");

    std::vector<MachineItem> forward = {
        MachineItem::op(0x00, "0"),
        MachineItem::op(0x05, "5"),
        MachineItem::op(0x48, "X→П 8"),
        MachineItem::op(0x53, "ПП"),
        MachineItem::address("forward_helper"),
        MachineItem::label("forward_helper"),
        MachineItem::op(0x22, "F x²"),
        MachineItem::op(0x52, "В/О"),
    };
    MachineItem forward_stop = MachineItem::op(0x50, "С/П");
    forward_stop.stop_disposition = StopDisposition::Terminal;
    forward.push_back(std::move(forward_stop));

    const core::PostLayoutIndirectFlowResult forward_result =
        core::optimize_post_layout_stop_tail_reuse(forward, {});
    require(std::none_of(forward_result.optimizations.begin(),
                         forward_result.optimizations.end(),
                         [](const core::passes::AppliedOptimization& optimization) {
                           return optimization.name == "post-layout-charged-selector-flow";
                         }),
            "a forward direct flow must stay direct even when the charged value is known");
  }

  // Empty-stack loop return: a direct БП to physical 01 with a provably empty
  // return stack becomes a one-cell В/О (the machine continues at 01 after an
  // empty-stack В/О; pinned by emulator_vo_empty_continuation_facts).
  {
    const std::vector<MachineItem> loop_program = [] {
      std::vector<MachineItem> program = {
          MachineItem::op(0x54, "К НОП"),
          MachineItem::label("loop_head"),
          MachineItem::op(0x60, "П→X 0"),
          [] {
            MachineItem stop = MachineItem::op(0x50, "С/П");
            stop.stop_disposition = StopDisposition::Resumable;
            return stop;
          }(),
          MachineItem::op(0x40, "X→П 0"),
          MachineItem::op(0x5e, "F x=0"),
          MachineItem::address("loop_other"),
          MachineItem::op(0x53, "ПП"),
          MachineItem::address("loop_helper"),
          MachineItem::op(0x51, "БП"),
          MachineItem::address("loop_head"),
          MachineItem::label("loop_other"),
          MachineItem::op(0x01, "1"),
          MachineItem::op(0x41, "X→П 1"),
          MachineItem::op(0x51, "БП"),
          MachineItem::address("loop_head"),
          MachineItem::label("loop_helper"),
          MachineItem::op(0x22, "F x²"),
          MachineItem::op(0x52, "В/О"),
      };
      return program;
    }();

    const core::PostLayoutIndirectFlowResult result =
        core::optimize_post_layout_empty_stack_loop_return(loop_program, {});
    require(result.applied == 2,
            "both main-level jumps to physical 01 should become one-cell В/О");
    require(core::machine_cell_count(result.items) ==
                core::machine_cell_count(loop_program) - 2,
            "each converted loop return should save exactly one cell");
    int converted = 0;
    for (const MachineItem& item : result.items) {
      if (item.kind == MachineItemKind::Op && item.opcode == 0x52 &&
          item.comment == "optimized БП 01") {
        ++converted;
      }
    }
    require(converted == 2, "converted loop returns should carry the shared В/О marker");
    require(std::any_of(result.optimizations.begin(), result.optimizations.end(),
                        [](const core::passes::AppliedOptimization& optimization) {
                          return optimization.name == "post-layout-empty-stack-loop-return";
                        }),
            "the loop-return rewrite should report its own optimization name");

    // Behavioral equivalence over one full loop iteration on the emulator.
    std::vector<std::string> observed;
    for (const std::vector<MachineItem>* variant : {&loop_program, &result.items}) {
      emulator::MK61 calc;
      calc.load_program(resolved_opcodes(*variant));
      calc.press("В/О");
      calc.press("С/П");
      const emulator::RunResult first = calc.run_until_stable(300, 5);
      require(first.stopped, "both loop-return layouts should reach the first stop");
      calc.press("С/П");
      const emulator::RunResult second = calc.run_until_stable(300, 5);
      require(second.stopped, "both loop-return layouts should loop back to the stop");
      observed.push_back(calc.read_register("x") + "|" + calc.read_register("0"));
    }
    require(observed.at(0) == observed.at(1),
            "the loop-return rewrite should preserve the observable loop behavior");
  }

  // The loop-return rewrite must fail closed for every unproved shape: a jump
  // to a head that is not physical 01, a jump reachable with a non-empty
  // return stack, and a deletion that would break a numeric operand encoding.
  {
    // Head at physical 02: the empty-stack В/О continuation is pinned to 01.
    std::vector<MachineItem> wrong_head = {
        MachineItem::op(0x54, "К НОП"),
        MachineItem::op(0x54, "К НОП"),
        MachineItem::label("wrong_head"),
        MachineItem::op(0x60, "П→X 0"),
        [] {
          MachineItem stop = MachineItem::op(0x50, "С/П");
          stop.stop_disposition = StopDisposition::Resumable;
          return stop;
        }(),
        MachineItem::op(0x40, "X→П 0"),
        MachineItem::op(0x51, "БП"),
        MachineItem::address("wrong_head"),
    };
    const core::PostLayoutIndirectFlowResult wrong_head_result =
        core::optimize_post_layout_empty_stack_loop_return(wrong_head, {});
    require(wrong_head_result.applied == 0,
            "a loop head away from physical 01 must not be converted");

    // The jump to 01 sits inside a called helper: its execution state carries
    // a return frame, and В/О would pop that frame instead of looping.
    std::vector<MachineItem> framed = {
        MachineItem::op(0x54, "К НОП"),
        MachineItem::label("framed_head"),
        MachineItem::op(0x60, "П→X 0"),
        [] {
          MachineItem stop = MachineItem::op(0x50, "С/П");
          stop.stop_disposition = StopDisposition::Resumable;
          return stop;
        }(),
        MachineItem::op(0x53, "ПП"),
        MachineItem::address("framed_helper"),
        MachineItem::op(0x51, "БП"),
        MachineItem::address("framed_head"),
        MachineItem::label("framed_helper"),
        MachineItem::op(0x22, "F x²"),
        MachineItem::op(0x5e, "F x=0"),
        MachineItem::address("framed_exit"),
        MachineItem::op(0x51, "БП"),
        MachineItem::address("framed_head"),
        MachineItem::label("framed_exit"),
        MachineItem::op(0x52, "В/О"),
    };
    const core::PostLayoutIndirectFlowResult framed_result =
        core::optimize_post_layout_empty_stack_loop_return(framed, {});
    for (const core::passes::AppliedOptimization& optimization :
         framed_result.optimizations) {
      require(optimization.name != "post-layout-empty-stack-loop-return" ||
                  framed_result.applied <= 1,
              "only the empty-stack jump may be converted in the framed program");
    }
    // The main-level jump converts; the in-helper jump must survive as БП.
    int framed_direct_jumps = 0;
    for (const MachineItem& item : framed_result.items) {
      if (item.kind == MachineItemKind::Op && item.opcode == 0x51)
        ++framed_direct_jumps;
    }
    require(framed_direct_jumps >= 1,
            "the helper's jump to 01 must stay direct because its return stack is not empty");

    // A numeric operand beyond the deleted cell pins every later address.
    std::vector<MachineItem> pinned = {
        MachineItem::op(0x54, "К НОП"),
        MachineItem::label("pinned_head"),
        MachineItem::op(0x60, "П→X 0"),
        [] {
          MachineItem stop = MachineItem::op(0x50, "С/П");
          stop.stop_disposition = StopDisposition::Resumable;
          return stop;
        }(),
        MachineItem::op(0x40, "X→П 0"),
        MachineItem::op(0x51, "БП"),
        MachineItem::address("pinned_head"),
        MachineItem::op(0x5e, "F x=0"),
        MachineItem::address(8),
        [] {
          MachineItem stop = MachineItem::op(0x50, "С/П");
          stop.stop_disposition = StopDisposition::Terminal;
          return stop;
        }(),
    };
    const core::PostLayoutIndirectFlowResult pinned_result =
        core::optimize_post_layout_empty_stack_loop_return(pinned, {});
    require(pinned_result.applied == 0,
            "a numeric operand beyond the deleted cell must reject the loop-return rewrite");
  }
}

} // namespace mkpro::tests
