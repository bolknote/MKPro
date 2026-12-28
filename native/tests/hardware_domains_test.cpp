#include "mkpro/compiler.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/passes/hardware_domains.hpp"
#include "mkpro/emulator/mk61.hpp"
#include "../src/core/ms_affine.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace mkpro;
using namespace mkpro::core;
using namespace mkpro::core::passes;
using Calc = emulator::MK61;
using Items = std::vector<MachineItem>;

void require(bool ok, const std::string& why) {
  if (!ok) throw std::runtime_error(why);
}

MachineItem op(int byte) {
  auto cell = MachineItem::op(byte, opcode_by_code(byte).name);
  if (byte == 0x50) cell.stop_disposition = StopDisposition::Terminal;
  return cell;
}

std::vector<int> bytes(const Items& items) {
  const auto linked = resolve_machine_items(items);
  require(linked.diagnostics.empty(), "unresolved test artifact");
  std::vector<int> result;
  for (const auto& step : linked.steps) result.push_back(step.opcode);
  return result;
}

void run(Calc& calc) {
  calc.press("С/П");
  require(calc.run_until_stable(3000, 6).stopped, "ROM did not stop");
}

std::vector<HardwareRewrite> plans(const CompileResult& r, CompileOptions options = {}) {
  std::vector<HardwareRewrite> result;
  append_domain_representations(r, options, result);
  return result;
}

void overwrite(Items& out, int reg) {
  for (int c : {0x68, 0x69, 0x6a, reg, 0x32, 0x50}) out.push_back(op(c));
}

void conditional(const std::vector<int>& body, const std::vector<int>& values, int expected,
                 bool unary = false) {
  CompileResult r;
  r.preloads = {{.register_name = "2", .value = "X", .setup_input_values = values},
                {.register_name = "3", .value = "Y", .setup_input_values = values}};
  auto& v = r.items;
  v.push_back(op(0x62));
  if (!unary) v.push_back(op(0x63));
  for (int c : body) v.push_back(op(c));
  const auto branch = v.size();
  v.push_back(op(unary ? 0x59 : 0x57));
  v.push_back(MachineItem::address(std::string("zero")));
  overwrite(v, 0x64);
  v.push_back(MachineItem::label("zero"));
  overwrite(v, 0x65);
  const auto choices = plans(r);
  require(!choices.empty(), "missing finite predicate " + std::to_string(expected));
  const auto& best = choices.front();
  const auto a = bytes(v);
  const auto b = bytes(best.items);
  require(b.size() < a.size() && b.at(unary ? 1U : 2U) == expected, "wrong or unprofitable predicate");
  for (int x : values) for (int y : values) {
    auto show = [&](const auto& listing) {
      Calc calc;
      calc.load_program(listing);
      calc.set_register("2", std::to_string(x));
      calc.set_register("3", std::to_string(y));
      calc.set_register("4", "1");
      calc.set_register("5", "-1");
      calc.press("В/О");
      run(calc);
      return std::vector{calc.display_text(), calc.read_register("Y"), calc.read_register("X1")};
    };
    require(show(a) == show(b), "ROM predicate mismatch");
  }
  auto unknown = r;
  unknown.preloads.front().setup_input_values.clear();
  require(plans(unknown).empty(), "unproved input must not become finite");
  auto alias = r;
  alias.items.insert(alias.items.begin(), op(0x42));
  require(plans(alias).empty(), "mutable register cannot be treated as a preload");
  auto entry = r;
  entry.items.insert(entry.items.begin() + 2, MachineItem::label("escape"));
  require(plans(entry).empty(), "a possible side entry must block the rewrite");
  v[branch + 2] = op(0x50);
  require(plans(r).empty(), "a visible residual forbids comparison-only equivalence");
}

void predicates() {
  conditional({0x12, 0x32}, {0, 1, 2}, 0x36);
  // x+y-20 is nonzero iff at least one of the tenths nibbles is set.
  conditional({0x10, 2, 0, 0x11}, {10, 11}, 0x38);
  // sign(x+y-22)+1 is nonzero only when both bits are set.
  conditional({0x10, 2, 2, 0x11, 0x32, 1, 0x10}, {10, 11}, 0x37);
  conditional({3, 0x0a, 7, 0x11}, {0, 1, 2, 3, 4, 5, 6}, 4, true);
}

void countdowns() {
  auto source = [](std::string seed, std::string work, std::string output) {
    return "program Nested {\n state {\n left: counter 0..15 = 2\n total: counter 0..99 = 0\n }\n"
           " loop {\n left = " + seed + "\n while left {\n left--\n " + work +
           "\n }\n halt(" + output + ")\n }\n}\n";
  };
  auto changed = [&](const std::string& text) {
    auto ast = parse_program(text);
    return normalize_private_countdowns(*ast.v2);
  };
  require(changed(source("6", "total++", "total")) == 1, "independent decrement not moved");
  require(!changed(source("0", "total++", "total")), "zero is not a positive FL seed");
  require(!changed(source("7", "total += left", "total")), "old counter is read in the body");
  require(!changed(source("5", "total++", "left")), "exit counter is observable");
  require(!changed(source("2", "continue", "total")), "continue can bypass the moved decrement");
  for (const auto* seed : {"1", "3", "12"}) {
    const auto text = source(seed, "total++", "total");
    const auto compiled = compile_source(text);
    require(compiled.implemented && compiled.diagnostics.empty(), "counter source did not compile");
    Calc calc;
    if (compiled.setup_program) {
      std::vector<int> install;
      for (const auto& step : compiled.setup_program->steps) install.push_back(step.opcode);
      calc.load_program(install);
      calc.press("В/О");
      run(calc);
    } else {
      for (const auto& word : compiled.preloads) calc.set_register(word.register_name, word.value);
    }
    calc.load_program(bytes(compiled.items));
    calc.press("В/О");
    run(calc);
    require(calc.display_text() == std::string(seed) + ",", "wrong number of iterations");
  }
}

void terminal_word() {
  require(!terminal_word_integer("0,1000000000,8,") &&
          !terminal_word_integer("9,0000000000,0,") &&
          !terminal_word_integer("0,0120000000,2,"), "noncanonical diagnostic screen");
  for (const std::string text : {"0,1200000000,1,", "0,0000000000,0,", "9,8300000000,1,"}) {
    CompileOptions options;
    options.delivery = DeliveryMode::Loader;
    const auto compiled = compile_source(
        "program Screen {\n loop {\n halt(\"" + text + "\")\n }\n}\n", options);
    require(compiled.implemented && compiled.diagnostics.empty(),
            "5F display did not compile: " + (compiled.diagnostics.empty() ?
                text : compiled.diagnostics.front().message));
    std::vector<int> listing;
    for (const auto& step : compiled.steps) listing.push_back(step.opcode);
    require(std::find(listing.begin(), listing.end(), 0x5f) != listing.end(),
            "terminal diagnostic screen should use 5F");
    Calc calc;
    calc.load_program(listing);
    calc.press("В/О");
    run(calc);
    require(calc.display_text() == text, "wrong 5F display: " + calc.display_text());
  }
}

void charge(Calc& calc, const std::vector<std::string>& keys) {
  for (const auto& key : keys) {
    if (key.starts_with('@')) calc.run_frames(std::stoi(key.substr(1)));
    else calc.press(key).frame();
  }
}

void ms() {
  CompileOptions options;
  options.allow_ms = true;
  auto clear = [](Items& cells) {
    for (int c : {0x68, 0x69, 0x6a, 0x6b, 0x10}) cells.push_back(op(c));
  };
  auto reader = [&](std::string value) {
    CompileResult source;
    auto& cells = source.items;
    cells.push_back(MachineItem::label("repeat"));
    for (int reg = 2; reg <= 5; ++reg) {
      clear(cells);
      for (char c : value) {
        if (c != '-') cells.push_back(op(c == '.' ? 0x0a : c - '0'));
      }
      if (value.starts_with('-')) cells.push_back(op(0x0b));
      cells.push_back(op(0x40 + reg));
    }
    clear(cells);
    cells.push_back(op(0x5d));
    cells.push_back(MachineItem::address(std::string("repeat")));
    cells.push_back(op(0x50));
    for (const int home : {0, 8, 9, 10, 11}) {
      const auto number = std::to_string(home ? home - 7 : 3);
      source.preloads.push_back({.register_name = std::string(1, "0123456789ab"[home]),
          .value = number, .lowered_data_value = number});
    }
    source.steps = resolve_machine_items(cells).steps;
    return source;
  };
  auto choose = [](const CompileResult& r, CompileOptions opts) -> std::optional<HardwareRewrite> {
    for (const auto& plan : hardware_representations(r, opts))
      if (plan.name == "ms-repeated-scalar") return plan;
    return std::nullopt;
  };
  for (const std::string literal : {"-35.25", "14271.25", "-7430.25", "0.3126197", "-962871"}) {
    auto source = reader(literal);
    require(!choose(source, {}), "timed charge requires opt-in");
    auto plan = choose(source, options);
    require(plan && plan->startup && plan->saved > 0 &&
            plan->saved + bytes(plan->items).size() == source.steps.size(),
            "reader, alignment and calls must all be charged: " + literal);
    auto observe = [&](const Items& cells, const std::string& input, bool captured) {
      Calc calc;
      const auto code = bytes(cells);
      require(calc.load_program(code).diagnostics.empty(), "load decimal pool");
      for (const auto& word : source.preloads) calc.set_register(word.register_name, word.value);
      std::string expected;
      if (captured) {
        calc.input_number(input.substr(input.starts_with('-') ? 1U : 0U), true);
        if (input.starts_with('-')) calc.press("/-/");
        expected = calc.read_register("X");
        calc.run_frames((4 - calc.memory_phase()) % 3);
        require(calc.memory_phase() == 1, "timed transfer requires phase one");
        charge(calc, MsConstant::startup_keys_from_x());
      } else if (!input.empty()) {
        charge(calc, plan->startup->steps);
      }
      calc.press("В/О");
      run(calc);
      require(calc.read_program_codes(static_cast<int>(code.size())) == code,
              "Ms must not modify program cells");
      std::vector<std::string> seen{calc.display_text()};
      for (const auto* reg : {"X", "Y", "Z", "T", "X1", "0", "2", "3", "4", "5",
                              "6", "8", "9", "a", "b", "c", "d", "e"})
        seen.push_back(calc.read_register(reg));
      if (captured)
        for (const auto* reg : {"2", "3", "4", "5"})
          require(calc.read_register(reg) == expected, "Ms altered the input " + input);
      return seen;
    };
    require(observe(source.items, "", false) == observe(plan->items, literal, false),
            "signed decimal pool changed the original result " + literal);
    if (literal == "-35.25") {
      require(plan->saved == 3, "net signed literal saving after helper cost");
      for (const auto* value : {"0", "-23.5", "0.01", "-0.1234567", "12345678", "-3000.142"})
        observe(plan->items, value, true);
    }
    source.preloads.push_back({.register_name = "7", .value = "8"});
    require(!choose(source, options), "live marker scratch must block a charge");
  }
  require(!choose(reader("3.25"), options), "do not charge when the helper costs more");
}

void long_orders() {
  CompileOptions options;
  options.return_stack_script = true;
  for (const int p : {200, 201, 209, 210, 219, 239, 251, 265, 280, 297}) {
    CompileResult r;
    auto& cells = r.items;
    cells.push_back(op(0x51));
    cells.push_back(MachineItem::address(std::string("enter")));
    cells.insert(cells.end(), static_cast<std::size_t>(99 - p / 10), op(0x54));
    cells.push_back(MachineItem::label("enter"));
    for (char c : std::to_string(p)) cells.push_back(op(c - '0'));
    cells.push_back(op(0x43));
    overwrite(cells, 0x63);
    const auto candidates = plans(r, options);
    require(candidates.size() == 1 && candidates.front().saved == 4 &&
            candidates.front().startup, "expected a coupled PC and integer producer");
    Calc plain;
    plain.load_program(bytes(cells));
    plain.press("В/О");
    run(plain);
    Calc calc;
    calc.load_program(bytes(candidates.front().items));
    calc.press_sequence(candidates.front().startup->steps);
    run(calc);
    require(calc.read_register("3") == std::to_string(p) + "," &&
            plain.read_register("3") == calc.read_register("3") &&
            plain.display_text() == calc.display_text(), "long order mismatch " + std::to_string(p));
    cells.insert(cells.begin() + 2, op(0x54));
    require(plans(r, options).empty(), "moving the charged PC must invalidate the plan");
  }
}
} // namespace

int main() {
  try {
    countdowns();
    predicates();
    ms();
    long_orders();
    terminal_word();
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
