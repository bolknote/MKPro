#include "mkpro/core/compiler.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/passes/hardware_representations.hpp"
#include "mkpro/emulator/mk61.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace mkpro;
using namespace mkpro::core;
using namespace mkpro::core::passes;
using Items = std::vector<MachineItem>;
using Calc = emulator::MK61;

void check(bool ok, const std::string& reason) {
  if (!ok) throw std::runtime_error(reason);
}

MachineItem op(int byte) {
  auto m = MachineItem::op(byte, opcode_by_code(byte).name);
  if (byte == 0x50) m.stop_disposition = StopDisposition::Terminal;
  return m;
}

MachineItem address(const std::string& target) { return MachineItem::address(target); }

void append(Items& out, const std::vector<int>& bytes) {
  for (const int byte : bytes) out.push_back(op(byte));
}

std::vector<int> bytes(const Items& code) {
  const auto linked = resolve_machine_items(code);
  check(linked.diagnostics.empty(), "link the complete symbolic test image");
  std::vector<int> result;
  for (const auto& step : linked.steps) result.push_back(step.opcode);
  return result;
}

CompileResult image(Items items, const std::map<std::string, std::string>& words = {}) {
  CompileResult result;
  result.feature_profile = FeatureProfile::Standard;
  result.items = std::move(items);
  result.steps = resolve_machine_items(result.items).steps;
  for (const auto& [reg, value] : words)
    result.preloads.push_back({.register_name = reg, .value = value, .lowered_data_value = value});
  return result;
}

HardwareRewrite pick(const CompileResult& before, const std::string& name,
                     const CompileOptions& options = {}) {
  const auto plans = hardware_representations(before, options);
  for (const auto& plan : plans) {
    if (plan.name != name) continue;
    check(plan.saved > 0 && bytes(plan.items).size() + plan.saved == bytes(before.items).size(),
          "charge all emitted bytes in " + name);
    return plan;
  }
  throw std::runtime_error("missing candidate: " + name);
}

void reject(const CompileResult& before, const std::string& name,
            const CompileOptions& options = {}) {
  for (const auto& plan : hardware_representations(before, options))
    check(plan.name != name, "unsafe candidate: " + name);
}

void compare_rom(const CompileResult& before, const HardwareRewrite& plan) {
  const auto execute = [&](const Items& items, bool changed) {
    Calc calc;
    const auto code = bytes(items);
    check(calc.load_program(code).diagnostics.empty(), "ROM load");
    for (const auto& p : before.preloads) calc.set_register(p.register_name, p.value);
    const bool timed = plan.startup && plan.name.starts_with("ms-");
    if (changed && plan.startup) {
      for (const auto& key : plan.startup->steps) {
        if (key.starts_with('@')) calc.run_frames(std::stoi(key.substr(1)));
        else {
          calc.press(key);
          if (timed) calc.frame();
        }
      }
    }
    if (!changed || !plan.startup || timed) calc.press_sequence({"В/О", "С/П"});
    check(calc.run_until_stable(3000, 6).stopped, "ROM stop in " + plan.name);
    std::vector<std::string> seen{calc.display_text()};
    for (const auto* reg : {"X", "Y", "Z", "T", "X1", "0", "1", "2", "3", "4", "5",
                            "6", "7", "8", "9", "a", "b", "c", "d", "e"}) {
      if (timed && (std::string(reg) == "1" || std::string(reg) == "7")) continue;
      seen.push_back(calc.read_register(reg));
    }
    check(calc.read_program_codes(static_cast<int>(code.size())) == code,
          "program cells survive " + plan.name);
    return seen;
  };
  const auto original = execute(before.items, false);
  const auto changed = execute(plan.items, true);
  for (std::size_t i = 0; i < original.size(); ++i)
    check(original[i] == changed[i], plan.name + " observation " + std::to_string(i) +
          ": expected " + original[i] + ", got " + changed[i]);
}

void clear_stack(Items& code, int last = 0x6b) {
  append(code, {0x68, 0x69, 0x6a, last, 0x10});
}

void signed_carrier() {
  const std::vector<SignPackedStatePlan> plan{{.state = "bit", .carrier = "magnitude"}};
  auto tree = [](std::string rhs) {
    V2Program p;
    V2StateField field;
    field.name = "magnitude";
    field.initial = "13";
    p.state.push_back(field);
    V2Statement branch;
    branch.kind = "v2_if";
    branch.predicate = V2Predicate{.kind = "v2_compare", .left = "3 - sign(magnitude)",
                                   .op = ">", .right = "3"};
    p.body.push_back(branch);
    V2Statement update;
    update.kind = "v2_assign";
    update.target = "magnitude";
    update.expr = std::move(rhs);
    p.body.push_back(update);
    return p;
  };
  auto positive = tree("abs(magnitude) * (0 - sign(magnitude))");
  reduce_sign_projections(positive, plan);
  check(positive.body[0].predicate->left == "magnitude" &&
        positive.body[0].predicate->op == "<" && positive.body[1].expr == "-magnitude",
        "project the full sign truth table");
  for (const auto* rhs : {"0", "unknown", "magnitude / 3", "magnitude + 1"}) {
    auto negative = tree(rhs);
    reduce_sign_projections(negative, plan);
    check(negative.body[0].predicate->left != "magnitude", "do not trust an open domain");
  }

  auto compound = tree("-1");
  compound.body[1].kind = "v2_update";
  compound.body[1].op = "*=";
  reduce_sign_projections(compound, plan);
  check(compound.body[1].kind == "v2_assign" && !compound.body[1].op &&
        compound.body[1].expr == "-magnitude", "compound update reads its old value once");
  auto force = tree("abs(magnitude) * (1 + 0)");
  reduce_sign_projections(force, plan);
  check(force.body[1].expr == "abs(magnitude)", "project both polarities");
  auto unstable = tree("-1");
  unstable.body[1].kind = "v2_update";
  unstable.body[1].op = "+=";
  reduce_sign_projections(unstable, plan);
  check(unstable.body[1].kind == "v2_update", "do not replace an update reaching zero");

  const std::string source = R"mk(program Alternate {
  state {
    bit: counter 0..1 = 1
    magnitude: counter 1..9 = 3
    score: counter 0..99 = 0
  }
  loop {
    if bit == 0 {
      score = magnitude
    }
    else {
      score = 7
    }
    bit = 1 - bit
    pause(score)
  }
})mk";
  CompileOptions base;
  base.disable_candidate_search = true;
  auto packed = base;
  packed.sign_pack_state = true;
  packed.sign_packed_state_plans = plan;
  const auto reference = compile_source(source, base);
  const auto reduced = compile_source(source, packed);
  check(reference.implemented && reduced.implemented && !reduced.registers.contains("bit") &&
        reduced.steps.size() < 30, "compile a sign carrier, not two arithmetic decoders");
  const auto drive = [](const CompileResult& result) {
    Calc m;
    for (const auto& p : result.preloads) m.set_register(p.register_name, p.value);
    std::vector<int> code;
    for (const auto& step : result.steps) code.push_back(step.opcode);
    m.load_program(code);
    m.press("В/О");
    std::vector<std::string> trace;
    for (int i = 0; i < 6; ++i) {
      m.press("С/П");
      check(m.run_until_stable(500, 5).stopped, "alternating state stops");
      trace.push_back(m.display_text());
    }
    return trace;
  };
  const auto original = drive(reference);
  check(original[0] != original[1] && original == drive(reduced), "signed toggles on ROM");
}

void repeated_operand() {
  for (const int operand : {0x69, 0x6c}) {
    Items code{op(0x64), op(0x68)};
    for (const int action : {0x10, 0x12, 0x10, 0x10, 0x12}) append(code, {operand, action});
    append(code, {0x46});
    auto bad = code;
    bad.push_back(op(0x50));
    clear_stack(code);
    code.push_back(op(0x50));
    const std::map<std::string, std::string> words{
        {"8", "3"}, {"9", "2"}, {"a", "2"}, {"b", "5"}, {"c", "7"}};
    const auto before = image(code, words);
    auto plan = pick(before, "stack-t-broadcast");
    check(plan.saved == 2, "three seed copies amortized over five pops");
    compare_rom(before, plan);
    reject(image(bad, words), "stack-t-broadcast");
    reject(image(code), "stack-t-broadcast");
    auto overflow = words;
    overflow["8"] = "99999999";
    reject(image(code, overflow), "stack-t-broadcast");
  }
}

void signed_fl() {
  const std::array family{0x5d, 0x5b, 0x58, 0x5a};
  for (int reg = 0; reg < 4; ++reg) {
    for (const auto* seed : {"-10000001", "-87654321", "-99999999", "12340001"}) {
      Items code;
      append(code, {0x60 + reg, 1, seed[0] == '-' ? 0x10 : 0x11, 0x40 + reg, 0x51});
      code.push_back(address("dest"));
      code.push_back(op(0x50));
      code.push_back(MachineItem::label("dest"));
      const auto home = std::to_string(reg);
      auto live = code;
      append(live, {0x0f, 0x50});
      clear_stack(code);
      code.push_back(op(0x50));
      auto before = image(code, {{home, seed}});
      const auto plan = pick(before, "fl-signed-mantissa-step");
      check(plan.items.front().opcode == family.at(static_cast<std::size_t>(reg)),
            "hardware counter mapping");
      compare_rom(before, plan);
      reject(image(live, {{home, seed}}), "fl-signed-mantissa-step");
      for (const auto* invalid : {"-10000000", "-1", "0", "0.5", "1", "9999999"})
        reject(image(code, {{home, invalid}}), "fl-signed-mantissa-step");
    }
  }
}

void monotone_guard() {
  for (const int branch : {0x57, 0x59, 0x5c, 0x5e}) {
    for (const int scale : {1, 2, 4, 5, 8}) {
      Items code{op(0x68)};
      if (scale != 1) append(code, {scale, 0x13});
      append(code, {1, 0x11, branch});
      code.push_back(address("alternate"));
      clear_stack(code);
      code.push_back(op(0x50));
      code.push_back(MachineItem::label("alternate"));
      auto observed = code;
      append(observed, {0x44, 0x50});
      clear_stack(code, 0x6c);
      code.push_back(op(0x50));
      for (const int n : {1, scale, scale + 1, 99}) {
        const auto before = image(code, {{"8", std::to_string(n)}, {"b", "5"}, {"c", "9"}});
        compare_rom(before, pick(before, "monotone-zero-branch"));
      }
      reject(image(observed, {{"8", "3"}}), "monotone-zero-branch");
      reject(image(code, {{"8", "0"}}), "monotone-zero-branch");
      reject(image(code), "monotone-zero-branch");
    }
  }
}

void scalar_pool() {
  CompileOptions timed;
  timed.allow_ms = true;
  for (const std::string value : {"83291648", "2437813"}) {
    const auto body = [&](int uses) {
      Items code{MachineItem::label("again")};
      for (int i = 0; i < uses; ++i) {
        clear_stack(code);
        for (const char digit : value) code.push_back(op(digit - '0'));
        code.push_back(op(0x42 + i));
      }
      clear_stack(code);
      code.push_back(op(0x5d));
      code.push_back(address("again"));
      code.push_back(op(0x50));
      return image(code, {{"0", "3"}, {"8", "1"}, {"9", "2"}, {"a", "3"}, {"b", "4"}});
    };
    const auto before = body(3);
    const auto plan = pick(before, "ms-repeated-scalar", timed);
    check(plan.startup && plan.saved == (value.size() - 2) * 3 - 13,
          "pay for the scalar reader, calls, jump and alignment");
    compare_rom(before, plan);
    reject(before, "ms-repeated-scalar");
    reject(body(2), "ms-repeated-scalar", timed);
    auto collision = before;
    collision.preloads.push_back({.register_name = "7", .value = "10"});
    reject(collision, "ms-repeated-scalar", timed);
    auto unsafe = before;
    const auto first = std::find_if(unsafe.items.begin(), unsafe.items.end(),
                                    [](const auto& m) { return m.opcode == 0x42; });
    unsafe.items.insert(first + 1, op(0x0f));
    reject(unsafe, "ms-repeated-scalar", timed);
  }
}

void exponent_entry() {
  CompileOptions manual;
  manual.return_stack_script = true;
  for (int pc = 20; pc < 30; ++pc) {
    for (const int start : {pc, 99 - pc}) {
      Items code{op(0x51), address("entry"), MachineItem::label("result")};
      append(code, {0x44, 0x50});
      while (code.size() < static_cast<std::size_t>(start + 3)) code.push_back(op(0x54));
      code.push_back(MachineItem::label("entry"));
      auto bad = code;
      append(bad, {0x44, 0x50});
      clear_stack(code);
      code.push_back(op(0x51));
      code.push_back(address("result"));
      const auto before = image(code, {{"8", "7"}, {"9", "2"}, {"a", "4"}, {"b", "8"}});
      const std::string name = start < 30 ? "zggog-entry" : "long-monster-entry";
      const auto plan = pick(before, name, manual);
      check(plan.saved == 2 && plan.startup, "eliminate the initial jump only");
      compare_rom(before, plan);
      reject(before, name);
      reject(image(bad), name, manual);
      code.back() = address("entry");
      code[3] = op(0x52);
      reject(image(code), name, manual);
    }
  }
}

void matched_returns_on_rom() {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  std::ifstream input(root / "examples" / "game-100-pig.mkpro");
  check(bool(input), "game-100-pig source");
  const std::string source(std::istreambuf_iterator<char>{input}, {});
  CompileOptions control;
  control.disabled_optimization = "monotone-zero-branch";
  const auto reference = compile_source(source, control);
  const auto compiled = compile_source(source);
  check(reference.implemented && compiled.implemented &&
        compiled.steps.size() + 2U <= reference.steps.size() &&
        compiled.setup_hex == reference.setup_hex && compiled.preloads == reference.preloads,
        "both post-call comparisons must shrink without a setup tradeoff");
  const auto play = [](const CompileResult& r) {
    Calc calc({.extended = true, .angle_mode = "grad"});
    const auto load = [&](const auto& steps) {
      std::vector<int> program;
      for (const auto& step : steps) program.push_back(step.opcode);
      check(calc.load_program(program).diagnostics.empty(), "load comparison image");
      calc.press("В/О");
    };
    if (r.setup_program) {
      load(r.setup_program->steps);
      calc.press("С/П");
      check(calc.run_until_stable(3000, 6).stopped, "comparison setup stop");
    } else {
      for (const auto& p : r.preloads) calc.set_register(p.register_name, p.value);
    }
    load(r.steps);
    std::vector<std::string> seen;
    for (int i = 0; i < 32; ++i) {
      if (i) calc.press(i % 3 == 0 ? "0" : "1");
      calc.press("С/П");
      check(calc.run_until_stable(5000, 6).stopped, "comparison game stop");
      seen.push_back(calc.display_text());
      seen.push_back(std::to_string(calc.random_draws()));
      for (const auto* reg : {"X", "Y", "Z", "T", "X1", "0", "1", "2", "3", "4", "5",
                              "6", "7", "8", "9", "a", "b", "c", "d", "e"})
        seen.push_back(calc.read_register(reg));
    }
    return seen;
  };
  check(play(reference) == play(compiled), "matched-return ROM trace differs");
}

void interleaved_broadcast() {
  Items seq{op(0x64), op(0x68)};
  for (int i = 0; i < 5; ++i) {
    append(seq, {0x69, 0x12});
    if (i != 4) append(seq, {0x6a, i % 2 ? 0x11 : 0x10});
  }
  seq.push_back(op(0x46));
  clear_stack(seq);
  seq.push_back(op(0x50));
  const auto before = image(seq, {{"8","3"}, {"9","2"}, {"a","4"}, {"b","5"}});
  const auto plan = pick(before, "stack-t-broadcast");
  check(plan.saved == 2, "charge interleaved pushes");
  compare_rom(before, plan);
  reject(image(seq, {{"8","87654321"}, {"9","2"}, {"a","4"}}), plan.name);
}

void fallthrough_counter() {
  for (int r = 0; r < 4; ++r) {
    Items seq;
    append(seq, {0x60 + r, 1, r % 2 ? 0x11 : 0x10, 0x40 + r});
    clear_stack(seq);
    seq.push_back(op(0x50));
    const auto key = std::to_string(r);
    const auto before = image(seq, {{key, r % 2 ? "31234567" : "-65781234"},
                                    {"8","3"}, {"9","2"}, {"a","4"}, {"b","5"}});
    const auto plan = pick(before, "fl-signed-mantissa-step");
    check(plan.saved == 2, "both exits target the following instruction");
    compare_rom(before, plan);
    reject(image(seq, {{key, r % 2 ? "10000000" : "-10000000"}}), plan.name);
  }
}

void runtime_storage() {
  CompileOptions options;
  options.allow_ms = true;
  const auto repeated = [](int times, int final_home, bool mutate) {
    Items seq;
    for (int i = 0; i < times; ++i) {
      append(seq, {0x68, 0x6a, 0x10, 0x6b, 0x10, 0x62, 0x10, 0x6a, 0x10,
                   0x62, 0x10, 0x6b, 0x10, 0x49});
      clear_stack(seq);
      seq.push_back(op(i == times - 1 ? final_home : mutate ? 0x42 : 0x49));
    }
    seq.push_back(op(0x50));
    return image(seq, {{"2","6"}, {"8","3"}, {"a","4"}, {"b","5"}});
  };
  const auto full = repeated(5, 0x49, false);
  const auto spill = pick(full, "ms-repeated-scalar", options);
  check(spill.saved == 9 && !spill.startup, "charge the complete runtime writer and reader");
  compare_rom(full, spill);
  reject(full, spill.name);
  reject(repeated(4, 0x49, false), spill.name, options);
  reject(repeated(5, 0x49, true), spill.name, options);
  const auto spare = repeated(5, 0x45, false);
  const auto plain = pick(spare, spill.name, options);
  check(plain.saved > spill.saved && !plain.startup, "prefer a dead register to a spill");
  compare_rom(spare, plain);
}
} // namespace

int main() {
  int failed = 0;
  const auto run = [&](const char* name, auto test) {
    try {
      test();
      std::cout << "PASS " << name << '\n';
    } catch (const std::exception& e) {
      std::cerr << "FAIL " << name << ": " << e.what() << '\n';
      ++failed;
    }
  };
  run("signed projection", signed_carrier);
  run("T broadcast", repeated_operand);
  run("FL mantissa", signed_fl);
  run("monotone branch", monotone_guard);
  run("repeated Ms", scalar_pool);
  run("matched returns on ROM", matched_returns_on_rom);
  run("exponent PC", exponent_entry);
  run("T with independent operands", interleaved_broadcast);
  run("FL common exit", fallthrough_counter);
  run("runtime register versus U", runtime_storage);
  return failed ? 1 : 0;
}
