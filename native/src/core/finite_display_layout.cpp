#include "finite_display.hpp"
#include "ms_affine.hpp"

#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/format.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/optimization_controls.hpp"
#include "mkpro/core/runtime_cost.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace mkpro::core::finite_display {
namespace {

// A row acts simultaneously on all decimal columns. Each unary Boolean
// function is (input & keep) ^ flip. Unobserved rows are don't-cares.
struct Masks {
  int keep;
  int flip;
};
struct Encoding {
  int base;
  int scale;
  int plane;
  bool zero_exit;
  std::vector<Masks> rows;
};

int power10(int exponent) {
  int result = 1;
  for (int i = 0; i < exponent; ++i) result *= 10;
  return result;
}

int column_bits(int word, int plane, int width) {
  int bits = 0;
  for (int col = 0; col < width; ++col, word /= 10)
    if ((word % 10 & plane) != 0) bits |= 1 << col;
  return bits;
}

int decimal_mask(int bits, int plane) {
  int word = 0;
  for (int place = 1; bits != 0; bits >>= 1, place *= 10)
    if (bits & 1) word += plane * place;
  return word;
}

// The duplicated word fits in the eight-digit mantissa. Adding the
// alignment nibble may round the tail. Require both truncation and
// rounding to leave the complete observed window unchanged.
std::optional<int> decimal_window(const Transition& row, int width) {
  if (row.input < 1 || row.input > width) return std::nullopt;
  const int modulus = power10(width);
  const int shift = power10(row.input);
  const int product = row.previous * (modulus + 1);
  const int fraction = product % (modulus * shift);
  const int window = fraction / shift;
  if (width + row.input == 8 && ((fraction + 5) / 10 * 10) / shift != window)
    return std::nullopt;
  return window;
}

std::vector<Masks> solve_row(const std::vector<Transition>& stage, int width,
                               const Encoding& encoding) {
  std::vector<Masks> choices;
  for (int keep = 0; keep < (1 << width); ++keep) {
    std::optional<int> flip;
    bool valid = true;
    for (const auto& step : stage) {
      const auto window = decimal_window(step, width);
      if (!window) return {};
      const int kept = column_bits(*window, encoding.plane, width) & keep;
      const int output = column_bits(step.display, encoding.plane, width);
      // Skipping the second read changes the cursor and the branch
      // register. Neither may be consumed on the skipped path.
      const bool skip = encoding.zero_exit && kept == 0;
      const int required = kept ^ output;
      if ((skip && (!step.terminal || output != 0)) ||
          (!skip && flip && *flip != required)) {
        valid = false;
        break;
      }
      if (!skip) flip = required;
      const int value = skip ? 0 : (kept ^ *flip);
      const int scaled = decimal_mask(value, encoding.plane) * encoding.scale;
      if (scaled % power10(width) || encoding.base + scaled / power10(width) != step.display) {
        valid = false;
        break;
      }
    }
    if (valid) choices.push_back({keep, flip.value_or(0)});
  }
  return choices;
}

// The same decimal word may be read as a truncated address. Restrict
// that use to positive, ordinary targets, without wrapping or dark aliases.
bool delivers_address(std::string_view word, int target) {
  return target > 0 && target <= 99 && word.substr(0, word.find('.')) == std::to_string(target);
}

// K operations consume aligned mantissas, not the decimal order. The high
// nibble drops out under frac; all other observed nibbles must match.
bool delivers_mask(std::string_view word, int bits, int plane, int width, int target) {
  if (word.empty() || (word.front() == '0' && word != "0") ||
      word.front() < '0' || word.front() > '9') return false;
  if (target && !delivers_address(word, target)) return false;
  word.remove_prefix(1);
  // Compare every nibble below the leading one, including trailing zeros.
  // Advancing the point can encode a second address digit without changing
  // any observed bit of the mantissa.
  for (int i = width - 1; i >= 0; --i) {
    if (word.starts_with('.')) word.remove_prefix(1);
    const int expected = (bits & (1 << i)) ? plane : 0;
    if ((word.empty() ? 0 : word.front() - '0') != expected) return false;
    if (!word.empty()) word.remove_prefix(1);
  }
  return word.find_first_not_of('0') == std::string_view::npos;
}

std::vector<Encoding> encodings(const Observations& trace) {
  std::set<int> alphabet;
  for (const auto& start : trace.openings)
    for (int n = start.display, i = 0; i < trace.width; ++i, n /= 10) alphabet.insert(n % 10);
  for (const auto& stage : trace.stages)
    for (const auto& step : stage)
      for (int n = step.display, i = 0; i < trace.width; ++i, n /= 10) alphabet.insert(n % 10);
  if (alphabet.size() != 2U) return {};
  std::vector<Encoding> result;
  const int places = power10(trace.width);
  for (int plane = 1; plane <= 8; plane <<= 1) {
    int a = *alphabet.begin(), b = *alphabet.rbegin();
    if ((a & plane) == (b & plane)) continue;
    if (a & plane) std::swap(a, b);
    if (((b - a) * places) % plane != 0) continue;
    for (bool guarded : {false, true}) {
      Encoding encoding{a * ((places - 1) / 9), (b - a) * places / plane, plane, guarded, {}};
      // Keep equivalent masks live until register allocation. An extra
      // don't-care bit can make the entire word reusable in setup.
      constexpr std::size_t max_layouts = 128;
      std::vector<Encoding> partial{encoding};
      for (const auto& stage : trace.stages) {
        auto choices = solve_row(stage, trace.width, encoding);
        std::stable_partition(choices.begin(), choices.end(),
                              [](Masks mask) { return mask.flip == 0; });
        std::vector<Encoding> next;
        for (const auto& row : choices) {
          for (const auto& prefix : partial) {
            if (next.size() == max_layouts) break;
            next.push_back(prefix);
            next.back().rows.push_back(row);
          }
        }
        partial = std::move(next);
        if (partial.empty()) break;
      }
      for (auto& candidate : partial) result.push_back(std::move(candidate));
    }
  }
  return result;
}

struct Affine {
  int offset;
  std::vector<std::pair<int, int>> terms; // weight, stack slot
};

// Infer the opening from finite differences; validate it on the full
// product, including all interactions not visible along a single axis.
std::optional<Affine> affine_opening(const Observations& trace) {
  const auto& origin = trace.openings.front();
  Affine out{origin.display, {}};
  for (std::size_t i = 0; i < trace.inputs.size(); ++i) {
    const auto& axis = trace.openings.at(1U << i);
    const int delta = axis.display - origin.display;
    const int distance = axis.inputs[i] - origin.inputs[i];
    if (!distance || delta % distance || delta < 0) return std::nullopt;
    const int weight = delta / distance;
    if (!weight) continue;
    out.terms.emplace_back(weight, static_cast<int>(i));
    out.offset -= weight * origin.inputs[i];
  }
  if (out.offset < 0 || out.terms.empty()) return std::nullopt;
  std::sort(out.terms.rbegin(), out.terms.rend());
  for (const auto& row : trace.openings) {
    int value = out.offset;
    for (const auto& [weight, slot] : out.terms)
      value += weight * row.inputs.at(static_cast<std::size_t>(slot));
    if (value != row.display) return std::nullopt;
  }
  return out;
}

// A constant is a resource, not necessarily an affine intercept. Solve
// each inverse exactly on every input row. In particular U/x is ordinary
// division AFTER a plain read: displaced division can destroy the stack.
struct LiteralOpening {
  int slot;
  int value;
  int opcode;
  bool reversed;
  bool in_ms = false;
};

using Seed = std::variant<Affine, MsAffine, LiteralOpening>;

std::vector<LiteralOpening> literal_openings(const Observations& trace) {
  std::vector<LiteralOpening> out;
  const int limit = power10(trace.width);
  for (std::size_t slot = 0; slot < trace.inputs.size(); ++slot) {
    for (int op : {0x10, 0x11, 0x12, 0x13}) {
      for (bool reverse : {false, true}) {
        if (reverse && (op == 0x10 || op == 0x12)) continue;
        int word = 0;
        for (const auto& row : trace.openings) {
          const int x = row.inputs[slot];
          const int y = row.display;
          if (x < 0 || x > 9 || y <= 0 || y >= limit) { word = 0; break; }
          int required = 0;
          switch (op) {
            case 0x10: required = y - x; break;
            case 0x11: required = reverse ? y + x : x - y; break;
            case 0x12: if (x && y % x == 0) required = y / x; break;
            case 0x13:
              if (reverse && x) required = y * x;
              if (!reverse && x % y == 0) required = x / y;
              break;
          }
          if (required <= 0 || (word && word != required)) { word = 0; break; }
          word = required;
        }
        if (word) out.push_back({static_cast<int>(slot), word, op, reverse});
      }
    }
  }
  return out;
}

void emit(MachineEmitter& m, int code, const std::string& purpose) {
  m.emit_op(code, opcode_by_code(code).name, purpose);
}

// Search the actual small stack permutation group. -1 in the requested
// image is a slot whose producer and contents have been proved dead.
bool permute(MachineEmitter& m, Slots source, const Slots& wanted) {
  using Path = std::vector<int>;
  std::map<Slots, Path> seen{{source, {}}};
  std::vector<Slots> queue{source};
  for (std::size_t i = 0; i < queue.size(); ++i) {
    const Slots current = queue[i];
    const auto& path = seen.at(current);
    if (std::equal(current.begin(), current.end(), wanted.begin(),
                   [](int x, int target) { return target < 0 || x == target; })) {
      for (int code : path) emit(m, code, "align live stack operands");
      return true;
    }
    for (const int code : {0x14, 0x25}) {
      auto next = current;
      if (code == 0x14) std::swap(next[0], next[1]);
      else std::rotate(next.begin(), next.begin() + 1, next.end());
      if (seen.emplace(next, path).second) {
        seen.at(next).push_back(code);
        queue.push_back(next);
      }
    }
  }
  return false;
}

constexpr int last_register = 14; // stock MK-61: R0..Re
using Registers = std::map<int, std::string>;

std::string reg_name(int index) {
  return std::string(1, "0123456789abcde"[index]);
}

std::string mask_word(int bits, int plane, int width, int anchor) {
  std::string digits;
  for (int i = width - 1; i >= 0; --i)
    digits += static_cast<char>('0' + ((bits & (1 << i)) ? plane : 0));
  const auto prefix = std::to_string(anchor);
  if (anchor) {
    if (!digits.starts_with(prefix.substr(1))) return {};
    digits.erase(0, prefix.size() - 1U);
  }
  while (!digits.empty() && digits.back() == '0') digits.pop_back();
  if (anchor) return prefix + (digits.empty() ? "" : "." + digits);
  return digits.empty() ? "0" : "1" + digits;
}

struct LiteralUse {
  std::string value;
  std::vector<std::size_t> sites;
};

struct Layout {
  std::optional<MsConstant> ms;
  Slots wanted{-1, -1, -1, -1};
  MachineEmitter code;
  Registers charges;
  std::vector<LiteralUse> literals;
  int anchor = -1;
  int shared_literals = 0;
  std::size_t join = 0;
  int cursor = -1;
  int exit = -1;
  int stride = 0;
  int table_begin = 0;
  int table_top = last_register;

  int reserve(int low, int high) {
    for (int i = low; i <= high; ++i) {
      if ((!ms || i != MsConstant::marker) && !charges.contains(i)) {
        charges.emplace(i, "");
        return i;
      }
    }
    return -1;
  }

  // Bind recalls only after the join and exit addresses are known.
  void constant(const std::string& word) {
    const auto site = code.items.size();
    emit(code, 0x60, "unbound constant");
    for (auto& use : literals) {
      if (use.value != word) continue;
      use.sites.push_back(site);
      return;
    }
    literals.push_back({word, {site}});
  }

  void read_column(int column) {
    emit(code, 0xd0 + cursor, column ? "fetch inversion plane" : "fetch projection plane");
    std::vector<int> targets;
    for (int r = table_top - column; r >= table_begin; r -= stride) targets.push_back(r);
    code.items.back().indirect_memory_targets = std::move(targets);
  }

  // Phase-sensitive: the marker load is at 01 and there is no edge
  // back to this prefix. Setup has already placed the live operands.
  void enter_ms(const MsConstant& word, int operation) {
    ms = word;
    emit(code, 0x14, "align live operand for Ms");
    emit(code, 0x60 + MsConstant::marker, "recall timed F marker");
    emit(code, operation, operation == 0x25 ? "Ms: load U above input" :
                                            "Ms: subtract input from U, retain addend");
  }

  void seed_ms(const MsAffine& form) {
    wanted[0] = form.addend;
    wanted[2] = form.variable;
    enter_ms(form, 0x11);
    constant(std::to_string(form.multiplier));
    emit(code, 0x12, "scale displaced difference");
    if (form.addend >= 0) emit(code, 0x10, "add retained input");
    if (form.scale != 1) {
      constant(std::to_string(form.scale));
      emit(code, 0x12, "apply common factor");
    }
  }

  bool seed_literal(const LiteralOpening& form) {
    if (form.in_ms) {
      wanted[0] = form.slot;
      enter_ms(MsConstant{std::to_string(form.value)}, 0x25);
    } else {
      wanted.at(static_cast<std::size_t>(form.slot)) = form.slot;
      if (!permute(code, {0, 1, 2, 3}, {form.slot, -1, -1, -1})) return false;
      constant(std::to_string(form.value));
    }
    if (form.reversed) emit(code, 0x14, "orient literal and input");
    emit(code, form.opcode, "evaluate opening with proved literal");
    return true;
  }

  bool seed_ordinary(const Affine& form) {
    Slots order{-1, -1, -1, -1};
    for (std::size_t i = 0; i < form.terms.size(); ++i) order[i] = form.terms[i].second;
    for (int slot : order)
      if (slot >= 0) wanted.at(static_cast<std::size_t>(slot)) = slot;
    if (!permute(code, {0, 1, 2, 3}, order)) return false;
    for (std::size_t i = 0; i < form.terms.size(); ++i) {
      const auto weight = form.terms[i].first;
      const auto next = i + 1 < form.terms.size() ? form.terms[i + 1].first : 1;
      if (weight % next != 0 || (weight != next && i == 0 && form.terms.size() == 4U))
        return false;
      if (weight != next) {
        constant(std::to_string(weight / next));
        emit(code, 0x12, "scale input column");
      }
      if (i + 1 < form.terms.size()) emit(code, 0x10, "append input column");
    }
    if (form.offset) {
      constant(std::to_string(form.offset));
      emit(code, 0x10, "add display origin");
    }
    return true;
  }

  bool build(const Seed& seed, const Encoding& encoding, int width) {
    if (const auto* bias = std::get_if<MsAffine>(&seed)) {
      seed_ms(*bias);
    } else if (const auto* literal = std::get_if<LiteralOpening>(&seed)) {
      if (!seed_literal(*literal)) return false;
    } else if (!seed_ordinary(std::get<Affine>(seed))) {
      return false;
    }
    join = code.items.size();
    const bool shared_sum = join && code.items.back().opcode == 0x10;
    if (shared_sum) --join;
    const bool invert = std::any_of(encoding.rows.begin(), encoding.rows.end(),
                                    [](const Masks& row) { return row.flip != 0; });
    if (encoding.zero_exit && !invert) return false;
    stride = invert ? 2 : 1;
    table_begin = table_top + 1 - static_cast<int>(encoding.rows.size()) * stride;
    if (table_begin <= 0 || (ms && table_begin <= MsConstant::marker)) return false;
    for (int r = table_begin; r <= table_top; ++r) charges[r] = "";
    cursor = reserve(0, 3);
    if (cursor < 0) return false;
    charges[cursor] = std::to_string(table_top + 1);
    if (encoding.zero_exit) {
      // Prefer an incrementing home. It is touched only on a terminal edge.
      for (int i = 6; i >= 4 && exit < 0; --i) exit = reserve(i, i);
      if (exit < 0) return false;
    }
    code.emit_stop(StopDisposition::Resumable, opcode_by_code(0x50).name, "display and await input");

    // On resumption k is in X and the visible state is already in Y.
    // 1 <= k <= width <= 4. Dividing a width-digit integer by 10^k
    // displaces the decimal point exactly, without materializing -k.
    emit(code, 0x15, "decimal displacement divisor");
    emit(code, 0x13, "displace visible word");
    constant("1." + std::string(static_cast<std::size_t>(width - 1), '0') + "1");
    emit(code, 0x12, "duplicate decimal word");
    emit(code, 0x35, "take cyclic window");
    emit(code, 0x08, "mantissa anchor");
    emit(code, 0x10, "align projected columns");
    read_column(0);
    emit(code, 0x37, "project retained columns");
    std::size_t branch = 0;
    if (encoding.zero_exit) {
      emit(code, 0x35, "empty projection");
      branch = code.items.size();
      emit(code, 0x70 + exit, "zero projection bypasses inversion");
      emit(code, 0x0f, "recover aligned projection");
    }
    if (invert) {
      read_column(1);
      emit(code, 0x39, "invert selected columns");
    }
    emit(code, 0x35, "discard unobserved high nibble");
    if (encoding.scale != 1) {
      constant(std::to_string(encoding.scale));
      emit(code, 0x12, "decode digit difference");
    }
    const auto decode_base = static_cast<int>(code.items.size());
    if (encoding.zero_exit) {
      charges[exit] = std::to_string(decode_base - 1);
      code.items[branch].indirect_flow_targets = std::vector<IrTarget>{decode_base};
    }
    if (encoding.base) {
      constant(std::to_string(encoding.base));
      if (!shared_sum) emit(code, 0x10, "add display origin");
    } else if (shared_sum) {
      ++join; // return directly to the shared stop
    }

    // R4..R6 increment only on the taken edge. solve_row permits that
    // edge only at a terminal observation. No other instruction may
    // write the charge, either directly or via the table cursor.
    if (exit >= 0) {
      if (exit < 4 || exit > 6 || exit >= table_begin || decode_base > static_cast<int>(code.items.size()) ||
          code.items.at(branch).opcode != 0x70 + exit ||
          code.items.at(branch).indirect_flow_targets != std::vector<IrTarget>{decode_base} ||
          charges.at(exit) != std::to_string(decode_base - 1))
        return false;
    }
    return !ms || join >= 3;
  }

  // Solve the read-only register constraints together. A table word may
  // also be a numeric literal and/or the stable branch selector. Neither
  // the mutating cursor nor the incrementing terminal selector can alias.
  bool bind(const Encoding& encoding, int width, int selected, bool share) {
    anchor = selected;
    if (anchor >= 0 && (anchor < 7 || anchor < table_begin || join == 0 || join > 99))
      return false;
    std::map<std::string, int> pool;
    for (int reg = table_top; reg >= table_begin; --reg) {
      const auto index = table_top - reg;
      const auto& row = encoding.rows.at(static_cast<std::size_t>(index / stride));
      const int bits = index % stride ? row.flip : row.keep;
      const int address = reg == anchor ? static_cast<int>(join) : 0;
      auto word = mask_word(bits, encoding.plane, width, address);
      if (share) {
        for (const auto& use : literals) {
          if (pool.contains(use.value) ||
              !delivers_mask(use.value, bits, encoding.plane, width, address)) continue;
          word = use.value;
          pool.emplace(word, reg);
          ++shared_literals;
          break;
        }
      }
      if (!delivers_mask(word, bits, encoding.plane, width, address)) return false;
      charges[reg] = std::move(word);
    }
    if (share && !shared_literals) return false;
    for (const auto& use : literals) {
      if (!pool.contains(use.value)) {
        const int home = reserve(0, last_register);
        if (home < 0) return false;
        charges[home] = use.value;
        pool.emplace(use.value, home);
      }
      const int reg = pool.at(use.value);
      if (charges.at(reg) != use.value) return false;
      for (auto site : use.sites) {
        const int op = 0x60 + reg;
        auto& item = code.items.at(site);
        item = MachineItem::op(op, opcode_by_code(op).name);
        item.comment = "constant " + use.value;
      }
    }
    if (anchor >= 0) {
      if (!delivers_address(charges.at(anchor), static_cast<int>(join))) return false;
      emit(code, 0x80 + anchor, "preloaded R" + reg_name(anchor) + "=" +
          charges.at(anchor) + " indirect-target=" + std::to_string(join));
      code.items.back().indirect_flow_targets = std::vector<IrTarget>{static_cast<int>(join)};
    } else {
      code.emit_jump(0x51, opcode_by_code(0x51).name, static_cast<int>(join), "shared display");
    }
    for (auto& item : code.items) item.compiler_scheduled = true;
    return true;
  }
};


// Decimal input literals that do not lift any additional stack levels.
// In particular an independent power of ten needs no preloaded register.
void literal(MachineEmitter& m, const std::string& value) {
  const bool negative = value.starts_with('-');
  const std::string digits = value.substr(negative ? 1U : 0U);
  if (digits.size() >= 3U && digits.size() <= 8U &&
      digits.front() >= '1' && digits.front() <= '9' &&
      digits.find_first_not_of('0', 1U) == std::string::npos) {
    const auto exponent = static_cast<int>(digits.size() - 1U);
    if (digits.front() == '1') {
      emit(m, exponent, "decimal order");
      emit(m, 0x15, "power of ten");
    } else {
      emit(m, digits.front() - '0', "significand");
      emit(m, 0x0c, "enter order");
      emit(m, exponent, "decimal order");
    }
    if (negative) emit(m, 0x0b, "negative coefficient");
  } else {
    m.emit_number(value);
  }
}

// All slots share a checked digit domain. Check each, including the ones
// proved dead in Main. As in scalar setup, rewrite hits to canonical digits
// and trap bad inputs behind a resumable-error padding cell.
void validate_inputs(MachineEmitter& m, const Observations& trace, bool preserve_marker) {
  const int count = static_cast<int>(trace.inputs.size());
  // Captures occupy [R4, R4+count). R0 and R2 walk the bank.
  // If the marker lives in R1, use FL3 and move the comparison spill
  // immediately beyond the captures, before any table data is live.
  const int loop = preserve_marker ? 3 : 1;
  const int spill = preserve_marker ? 4 + count : 3;
  for (int i = 0; i < count; ++i) {
    if (i) emit(m, 0x25, "next input slot");
    emit(m, 0x44 + i, "capture input");
  }
  emit(m, 4 + count, "end of captured bank");
  emit(m, 0x40, "input cursor");
  emit(m, 0x42, "canonical output cursor");
  emit(m, count, "number of input slots");
  emit(m, 0x40 + loop, "setup loop count");
  m.emit_label("check");
  emit(m, 0xd0, "fetch captured input");
  emit(m, 0x40 + spill, "retain for next comparison");
  emit(m, trace.input_digits.front(), "first allowed value");
  emit(m, 0x11, "compare");
  emit(m, 0x54, "comparison error padding");
  m.emit_jump(0x57, opcode_by_code(0x57).name, std::string("first"));
  emit(m, 0x60 + spill, "captured input");
  emit(m, trace.input_digits.back(), "second allowed value");
  emit(m, 0x11, "compare");
  emit(m, 0x54, "comparison error padding");
  m.emit_jump(0x5e, opcode_by_code(0x5e).name, std::string("invalid"));
  emit(m, trace.input_digits.back(), "canonical second value");
  m.emit_jump(0x51, opcode_by_code(0x51).name, std::string("save"));
  m.emit_label("first");
  emit(m, trace.input_digits.front(), "canonical first value");
  m.emit_label("save");
  emit(m, 0xb2, "commit checked digit");
  const int loop_op = loop == 3 ? 0x5a : 0x5b;
  m.emit_jump(loop_op, opcode_by_code(loop_op).name, std::string("check"));
}

std::optional<SetupProgramReport> setup(const Observations& trace,
                                         const Layout& layout, const CompileOptions& options) {
  MachineEmitter m;
  validate_inputs(m, trace, layout.ms.has_value());
  // Capture storage and the constant pool have disjoint lifetimes. If
  // a live input overlaps a constant, reload it just before filling that
  // register. Account for the extra stack lift caused by the constant.
  const auto& wanted = layout.wanted;
  std::map<int, int> homes;
  std::set<int> occupied;
  if (layout.ms) occupied.insert(MsConstant::marker);
  for (const auto& [reg, value] : layout.charges) {
    if (value.empty()) return std::nullopt;
    occupied.insert(reg);
  }
  for (const int slot : wanted) {
    if (slot < 0) continue;
    homes[slot] = 4 + slot;
    occupied.insert(4 + slot);
  }
  for (auto& [slot, home] : homes) {
    if (!layout.charges.contains(home)) continue;
    for (int free = 0; free <= last_register; ++free) {
      if (occupied.contains(free)) continue;
      emit(m, 0x60 + home, "move checked input");
      emit(m, 0x40 + free, "keep across initialization");
      occupied.insert(free);
      home = free;
      break;
    }
  }

  std::map<std::string, std::vector<int>> groups;
  for (const auto& [reg, value] : layout.charges) {
    if (std::none_of(homes.begin(), homes.end(),
                     [reg](const auto& input) { return input.second == reg; }))
      groups[value].push_back(reg);
  }
  for (const auto& [value, registers] : groups) {
    literal(m, value);
    for (int reg : registers) emit(m, 0x40 + reg, "load R" + reg_name(reg));
  }
  Slots delivered{-1, -1, -1, -1};
  const auto lift = [&](int slot) {
    std::rotate(delivered.rbegin(), delivered.rbegin() + 1, delivered.rend());
    delivered.front() = slot;
  };
  for (auto it = homes.rbegin(); it != homes.rend(); ++it) {
    const int reg = it->second;
    emit(m, 0x60 + reg, "recover live input");
    lift(it->first);
    if (layout.charges.contains(reg)) {
      literal(m, layout.charges.at(reg));
      lift(-1);
      emit(m, 0x40 + reg, "reuse capture slot R" + reg_name(reg));
    }
  }
  if (!permute(m, delivered, wanted)) return std::nullopt;
  m.emit_stop(StopDisposition::Terminal, opcode_by_code(0x50).name, "setup complete");
  m.emit_label("invalid");
  emit(m, 0x29, "invalid setup input");
  emit(m, 0x54, "setup error padding");
  m.emit_jump(0x51, opcode_by_code(0x51).name, std::string("invalid"));
  auto resolved = resolve_machine_items(m.items, options);
  if (!resolved.diagnostics.empty() || resolved.steps.size() > 105U) return std::nullopt;
  return SetupProgramReport{.steps = std::move(resolved.steps),
                            .reason = "Check finite inputs, load shared masks and restore live slots."};
}

} // namespace

std::optional<CompileResult> synthesize(const Observations& trace, const CompileOptions& options) {
  if (trace.width < 1 || trace.width > 4 || trace.inputs.empty() ||
      trace.inputs.size() > 4U || trace.input_digits.size() != 2U ||
      trace.openings.size() != (1U << trace.inputs.size()) || trace.stages.empty() ||
      trace.stages.size() > 15U)
    return std::nullopt;
  std::vector<Seed> ordinary;
  std::vector<Seed> timed;
  const bool allow_ms = options.allow_ms && options.feature_profile == FeatureProfile::Standard;
  if (const auto form = affine_opening(trace)) {
    ordinary.emplace_back(*form);
    if (allow_ms && !optimization_disabled(options, "ms-affine-origin")) {
      Slots weights{};
      for (const auto& [weight, slot] : form->terms)
        weights.at(static_cast<std::size_t>(slot)) = weight;
      if (auto bias = plan_ms_affine(form->offset, weights)) timed.emplace_back(*bias);
    }
  }
  for (auto projection : literal_openings(trace)) {
    ordinary.emplace_back(projection);
    if (allow_ms && !optimization_disabled(options, "ms-entry-literal")) {
      projection.in_ms = true;
      timed.emplace_back(projection);
    }
  }
  if (ordinary.empty()) return std::nullopt;

  std::optional<CompileResult> best;
  const auto alternatives = encodings(trace);
  const auto consider = [&](Layout layout, const Encoding& encoding, const Seed& seed) {
    const auto& ms = layout.ms;
    // A timed startup must buy a strict saving over the best ordinary
    // image, including any independently synthesized literal plan.
    if (best && (layout.code.items.size() > best->steps.size() ||
        (ms && !best->manual_startup_sequence && layout.code.items.size() == best->steps.size())))
      return;
    auto resolved = resolve_machine_items(layout.code.items, options);
    if (!resolved.diagnostics.empty() || resolved.steps.size() > 105U) return;
    auto init = setup(trace, layout, options);
    if (!init) return;
    CompileResult result;
    result.implemented = true;
    result.feature_profile = options.feature_profile;
    result.budget = options.budget;
    result.items = std::move(layout.code.items);
    result.steps = std::move(resolved.steps);
    result.manual_setup_inputs = trace.inputs;
    result.setup_program = std::move(init);
    for (const auto& [reg, word] : layout.charges) {
      // The table is lowered data, including the jointly chosen order of
      // its first word. Only the optional exit charge is flow-only.
      PreloadReport charge{.register_name = reg_name(reg), .value = word};
      if (reg != layout.exit) charge.lowered_data_value = word;
      result.preloads.push_back(std::move(charge));
    }
    if (ms && best && !best->manual_startup_sequence &&
        best->steps.size() <= result.steps.size()) return;
    result.runtime_cost = estimate_runtime_cost(result.items);
    if (best && !runtime_cost_candidate_is_better(result.steps.size(), result.runtime_cost,
                                                  best->steps.size(), best->runtime_cost)) {
      if (runtime_cost_candidate_is_better(best->steps.size(), best->runtime_cost,
                                           result.steps.size(), result.runtime_cost) ||
          result.setup_program->steps.size() >= best->setup_program->steps.size())
        return;
    }

    std::size_t observations = trace.openings.size();
    for (const auto& stage : trace.stages) observations += stage.size();
    result.optimizations = {
        {"finite-product-domain", "Checked " + std::to_string(observations) +
             " observations through every declared input up to terminal stops."},
        {"packed-state-representation", "Reused the " + std::to_string(trace.width) +
             "-digit display as the next input's Y operand."},
        {"decimal-window-permutation", "Proved the observed decimal rotation window including "
             "the mantissa rounding boundary."},
        {"boolean-lane-synthesis", "Selected plane " + std::to_string(encoding.plane) +
             " and proved every stage against its reachable input relation."},
        {"parametric-block-folding", "Shared one transition across " +
             std::to_string(trace.stages.size()) + " stages using a descending table cursor."}};
    if (layout.anchor >= 0)
      result.optimizations.push_back({"joint-data-address-allocation",
          "Bound a mask's unobserved high digit to the shared continuation at " +
              std::to_string(layout.join) + "."});
    if (layout.shared_literals) {
      result.optimizations.push_back({"joint-literal-mask-allocation",
          "Bound " + std::to_string(layout.shared_literals) +
          " scalar literal(s) to exact words in the mask table."});
    }
    if (ms) {
      auto& startup = result.manual_startup_sequence.emplace();
      startup.reason = "Experimental Ms: fresh MK-61, setup loaded, phase 1. Before stack input, "
                       "press each key for one frame and release for two; @N waits N extra frames.";
      startup.steps = ms->startup_keys();
      if (const auto* bias = std::get_if<MsAffine>(&seed)) {
        result.optimizations.push_back({"ms-affine-origin",
            "Bound U=" + ms->u + " to the entry subtraction at 00..02; multiplier " +
            std::to_string(bias->multiplier) + ", outer scale " + std::to_string(bias->scale) +
            ". R1 holds the timed marker through checked setup."});
      } else {
        result.optimizations.push_back({"ms-entry-literal",
            "Loaded U=" + ms->u + " above the checked input at 00..02; "
            "only X and Y survive the timed read."});
      }
    }
    result.optimizer.automatic = true;
    result.optimizer.active = static_cast<int>(result.optimizations.size());
    result.optimizer.considered = result.optimizer.active;
    result.hex = format_hex_steps(result.steps);
    result.listing = format_listing_steps(result.steps);
    result.setup_hex = format_hex_steps(result.setup_program->steps);
    result.setup_listing = format_setup_listing_steps(result.manual_setup_inputs,
                                                       result.setup_program->steps);
    best = std::move(result);
  };
  const auto search = [&](const std::vector<Seed>& seeds) {
    for (const auto& seed : seeds) {
      for (const auto& encoding : alternatives) {
        Layout base;
        if (!base.build(seed, encoding, trace.width)) continue;
        // The direct form does not need a compatible projected address.
        // Keep it when all shorter placements fail, including setup capacity.
        for (bool share : {false, true}) {
          if (share && optimization_disabled(options, "joint-literal-mask-allocation")) continue;
          for (int reg = base.table_top; reg >= std::max(7, base.table_begin); --reg) {
            if (optimization_disabled(options, "joint-data-address-allocation")) break;
            auto layout = base;
            if (layout.bind(encoding, trace.width, reg, share))
              consider(std::move(layout), encoding, seed);
          }
          if (best && best->steps.size() < base.code.items.size() + 2U) continue;
          auto direct = base;
          if (direct.bind(encoding, trace.width, -1, share))
            consider(std::move(direct), encoding, seed);
        }
      }
    }
  };
  search(ordinary);
  if (best && !timed.empty()) search(timed);
  return best;
}

} // namespace mkpro::core::finite_display
