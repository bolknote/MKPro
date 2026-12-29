#include "mkpro/core/passes/hardware_domains.hpp"
#include "mkpro/core/passes/finite_domain.hpp"

#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <variant>

namespace mkpro::core::passes {

std::optional<std::string> terminal_word_integer(std::string_view display) {
  // 5F shows sign, eight mantissa nibbles, order sign and two digits.
  // Non-canonical leading/trailing digits would not survive numeric entry.
  if (display.size() != 15U || (display[0] != '0' && display[0] != '9') ||
      display[1] != ',' || display.substr(10, 3) != "00," ||
      display[13] < '0' || display[13] > '7' || display[14] != ',') return {};
  const auto mantissa = display.substr(2, 8);
  const auto width = static_cast<std::size_t>(display[13] - '0') + 1U;
  if (mantissa.find_first_not_of("0123456789") != std::string_view::npos ||
      mantissa.find_first_not_of('0', width) != std::string_view::npos ||
      (mantissa.front() == '0' && (width != 1U || display.front() == '9'))) return {};
  std::string number(mantissa.substr(0, width));
  if (display.front() == '9') number.insert(number.begin(), '-');
  return number;
}

namespace {
using Items = std::vector<MachineItem>;
using Index = std::size_t;
using Bytes = std::vector<int>;
using Domain = std::vector<int>;

int code(const Items& items, Index i) {
  return i < items.size() && items[i].kind == MachineItemKind::Op ? items[i].opcode : -1;
}

bool recall(int op) { return op >= 0x60 && op < 0x6f; }

bool condition(int op) {
  return op == 0x57 || op == 0x59 || op == 0x5c || op == 0x5e;
}

bool truth(int op, std::int64_t x) {
  switch (op) {
    case 0x57: return x != 0;
    case 0x59: return x >= 0;
    case 0x5c: return x < 0;
    default: return x == 0;
  }
}

// No transfers through a numeric operand, hidden page, callee or register.
// Therefore a consecutive run of ops between two labels has no side entry,
// and a register with no direct definition is immutable.
bool direct_region(const Items& items) {
  for (const auto& cell : items) {
    if (cell.raw || cell.manual_interaction || cell.hidden) return false;
    if (cell.kind == MachineItemKind::Label) continue;
    if (cell.kind == MachineItemKind::Address) {
      if (!std::holds_alternative<std::string>(cell.target)) return false;
      continue;
    }
    const int op = cell.opcode;
    if (op == 0x50 && cell.stop_disposition == StopDisposition::Terminal) continue;
    if (!cell.roles.empty()) return false;
    if ((op >= 0 && op <= 11) || op == 0x0d || op == 0x0e ||
        (op >= 0x10 && op <= 0x12) || op == 0x14 || op == 0x20 ||
        (op >= 0x31 && op <= 0x39) || (op >= 0x40 && op <= 0x4e) ||
        op == 0x51 || condition(op) || recall(op) || op == 0x54) continue;
    return false;
  }
  return true;
}

Index command(const Items& items, Index i) {
  while (i < items.size() && items[i].kind == MachineItemKind::Label) ++i;
  return i;
}

// Prove that both the stack and the entry/last-X shadows are replaced
// before any observation. A store of the already proved X is harmless.
// No jump through a stop or a guessed successor is allowed.
bool discarded(const Items& items, Index i, bool same_x = false) {
  int clean = same_x ? 1 : 0;
  for (; i < items.size(); ++i) {
    if (items[i].kind == MachineItemKind::Label) continue;
    const int op = code(items, i);
    if (recall(op)) clean = std::min(clean + 1, 4);
    else if (clean && op >= 0x40 && op <= 0x4e) continue;
    else if (clean && (op == 0x31 || op == 0x32 || op == 0x34 || op == 0x35)) {
      if (clean == 4) return true;
    } else if (clean >= 2 && op >= 0x10 && op <= 0x12) {
      if (clean == 4) return true;
      --clean;
    } else return false;
  }
  return false;
}

bool dead_on_both_edges(const Items& items, Index branch) {
  if (!condition(code(items, branch)) || branch + 1 >= items.size() ||
      items[branch + 1].kind != MachineItemKind::Address || !discarded(items, branch + 2))
    return false;
  const auto& label = std::get<std::string>(items[branch + 1].target);
  for (Index i = 0; i < items.size(); ++i)
    if (items[i].kind == MachineItemKind::Label && items[i].name == label)
      return discarded(items, i);
  return false;
}

std::map<int, Domain> constants(const CompileResult& program) {
  auto words = evaluate_exact_finite_setup_preload_values(program.preloads);
  std::array<int, 15> counts{};
  for (const auto& p : program.preloads) {
    if (p.register_name.size() != 1) continue;
    const auto reg = std::string_view("0123456789abcde").find(p.register_name.front());
    if (reg >= counts.size()) continue;
    ++counts[reg];
    if (!p.setup_expression && p.setup_input_values.empty() && !p.setup_target_name)
      words[static_cast<int>(reg)] = {p.value};
  }
  std::map<int, Domain> domains;
  for (const auto& [reg, values] : words) {
    if (reg < 0 || reg > 14 || counts[static_cast<Index>(reg)] != 1 ||
        values.empty() || values.size() > 100) continue;
    Domain numbers;
    for (const auto& word : values) {
      int n = 0;
      const auto end = word.data() + word.size();
      const auto parsed = std::from_chars(word.data(), end, n);
      if (parsed.ec != std::errc{} || parsed.ptr != end || n < 0 || n > 99999999 ||
          std::to_string(n) != word) break;
      numbers.push_back(n);
    }
    if (numbers.size() == values.size()) domains.emplace(reg + 0x60, std::move(numbers));
  }
  for (const auto& cell : program.items)
    if (cell.kind == MachineItemKind::Op && cell.opcode >= 0x40 && cell.opcode <= 0x4e)
      domains.erase(cell.opcode + 0x20);
  return domains;
}

// Small exact evaluator for ordinary integral predicates. Every arithmetic
// intermediate must fit the eight significant digits of the machine. Do
// not treat a rounded result, a raw word or a partially evaluated path as
// evidence of equivalence.
std::optional<int> evaluate(const Items& items, Index begin, Index end, int y, int x) {
  std::array<int, 4> stack{y, x};
  Index depth = 2;
  for (auto i = begin; i < end; ++i) {
    const int op = code(items, i);
    if (op >= 0 && op <= 9) {
      if (depth == stack.size()) return {};
      int literal = op;
      while (i + 1 < end && code(items, i + 1) >= 0 && code(items, i + 1) <= 9) {
        if (literal == 0 || literal > 9999999) return {};
        literal = 10 * literal + code(items, ++i);
      }
      stack[depth++] = literal;
    } else if (op == 0x31 || op == 0x32) {
      int& v = stack[depth - 1];
      v = op == 0x31 ? (v < 0 ? -v : v) : (v > 0) - (v < 0);
    } else if (depth >= 2 && op >= 0x10 && op <= 0x12) {
      const auto right = static_cast<long long>(stack[--depth]);
      const auto left = static_cast<long long>(stack[depth - 1]);
      const auto value = op == 0x10 ? left + right : op == 0x11 ? left - right : left * right;
      if (value < -99999999 || value > 99999999) return {};
      stack[depth - 1] = static_cast<int>(value);
    } else return {};
  }
  return depth == 1 ? std::optional<int>{stack[0]} : std::nullopt;
}

std::optional<Bytes> predicate(const Items& items, Index begin, Index end,
                               const Domain& y_values, const Domain& x_values) {
  const int branch = code(items, end);
  std::array<bool, 4> valid{true, true, true, true};
  bool any = false, all = true;
  for (int y : y_values) for (int x : x_values) {
    const auto answer = evaluate(items, begin, end, y, x);
    if (!answer) return {};
    const bool wanted = truth(branch, *answer);
    any |= wanted;
    all &= wanted;
    // K max orders zero above every ordinary value. The three logic
    // projections align normalized mantissas, not integer units. K{x}
    // discards the leading 8. Check every other nibble, including zeros.
    valid[0] &= truth(branch, !y || !x ? 0 : std::max(y, x)) == wanted;
    const auto tail = [](int v) {
      if (!v) return 0;
      while (v < 10000000) v *= 10;
      return v % 10000000;
    };
    int a = tail(y), b = tail(x);
    std::array<bool, 3> nonzero{};
    while (a || b) {
      const auto left = a % 10, right = b % 10;
      const std::array projected{left & right, left | right, left ^ right};
      for (Index n = 0; n < projected.size(); ++n) {
        valid[n + 1U] &= projected[n] < 10;
        nonzero[n] |= projected[n] != 0;
      }
      a /= 10;
      b /= 10;
    }
    for (Index n = 0; n < nonzero.size(); ++n)
      valid[n + 1U] &= truth(branch, nonzero[n] ? 1 : 0) == wanted;
    if (std::none_of(valid.begin(), valid.end(), [](bool ok) { return ok; })) return {};
  }
  if (!any || all) return {};
  if (valid[0]) return Bytes{0x36};
  if (valid[1]) return Bytes{0x37, 0x35};
  if (valid[2]) return Bytes{0x38, 0x35};
  if (valid[3]) return Bytes{0x39, 0x35};
  return {};
}

// Compare at the exact scale of a canonical literal. The replacement
// need not have the same value: only the partition of the input domain
// is observable, and both residuals have independently proved kills.
std::optional<int> shorter_threshold(const Items& items, Index first, Index last,
                                     const Domain& inputs,
                                     const std::map<int, Domain>& domains) {
  if (last < first + 2 || code(items, last) != 0x11) return {};
  std::int64_t threshold = 0, scale = 1;
  bool point = false;
  Index digits = 0;
  for (auto i = first; i < last; ++i) {
    const auto c = code(items, i);
    if (c == 0x0a && !point && digits && i + 1 < last) {
      point = true;
      continue;
    }
    if (c < 0 || c > 9 || ++digits > 8 ||
        (!point && digits > 1 && code(items, first) == 0)) return {};
    threshold = threshold * 10 + c;
    if (point) scale *= 10;
  }
  const int branch = code(items, last + 1);
  const auto preserves = [&](std::int64_t numerator, std::int64_t denominator) {
    bool any = false, all = true;
    for (int x : inputs) {
      const bool answer = truth(branch, x * scale - threshold);
      if (answer != truth(branch, x * denominator - numerator)) return false;
      any |= answer;
      all &= answer;
    }
    return any && !all;
  };
  for (int n = 0; n <= 9; ++n) if (preserves(n, 1)) return n;
  // Strictly between 3 and 4: any interior point has the same partition
  // on integers. No comparison depends on a host approximation of pi.
  if (preserves(7, 2)) return 0x20;
  for (const auto& [opcode, values] : domains)
    if (values.size() == 1 && preserves(values.front(), 1)) return opcode;
  return {};
}

void offer(const Items& items, Index begin, Index end, const Bytes& replacement,
           std::string name, std::string detail, std::vector<HardwareRewrite>& out,
           std::optional<ManualStartupSequenceReport> startup = {}, Index entry = 0) {
  if (end <= begin + replacement.size()) return;
  Items rewritten;
  rewritten.reserve(items.size() - end + begin + replacement.size());
  for (Index i = 0; i < items.size(); ++i) {
    if (i == begin)
      for (int byte : replacement)
        rewritten.push_back(MachineItem::op(byte, opcode_by_code(byte).name));
    if (i < begin || i >= end) rewritten.push_back(items[i]);
  }
  if (!build_post_layout_control_flow(rewritten, {.main_entry = static_cast<int>(entry)}).proved)
    return;
  out.push_back({std::move(name), std::move(detail), std::move(rewritten),
                 end - begin - replacement.size(), std::move(startup)});
}

void order_projection(const Items& items, const AuthoritativePostLayoutControlFlow& flow,
                      Index first, std::vector<HardwareRewrite>& out) {
  // Couple the startup PC and an ordinary value. For 2*10^p, F 1/x
  // creates the complementary long order. ROM F lg before leaving
  // automatic mode returns p + log10(2) (strictly inside (p,p+1)).
  // The integer projection is delayed until the first program cell.
  if (code(items, first) != 0x51 || first + 1 >= items.size() ||
      items[first + 1].kind != MachineItemKind::Address) return;
  const auto& target = std::get<std::string>(items[first + 1].target);
  Index pc = 0;
  for (Index i = first + 2; i < items.size(); ++i) {
    if (items[i].kind != MachineItemKind::Label) { ++pc; continue; }
    if (items[i].name != target) continue;
    const auto start = command(items, i);
    int order = 0;
    for (Index k = start; k < start + 3; ++k) {
      const int digit = code(items, k);
      if (digit < 0 || digit > 9) return;
      order = 10 * order + digit;
    }
    if (order < 200 || order > 297 || pc != static_cast<Index>(99 - order / 10)) return;
    Index end = start + 3;
    while (code(items, end) == 0 && end < start + 8) ++end;
    if (!discarded(items, end, true)) return;
    Bytes projection{0x34};
    // Keep the order projection exact while allowing an independent
    // decimal scale. 3 significant digits plus at most 5 zeroes fit.
    if (end > start + 3)
      projection.insert(projection.end(), {static_cast<int>(end - start - 3), 0x15, 0x12});
    if (projection.size() >= end - start) return;
    // No edge may enter the original PC=00 or re-enter the one-shot
    // producer. Only the initial jump is allowed to supply its input.
    if (flow.external_entries.size() != 1U) return;
    for (Index from = 0; from < flow.execution_states.size(); ++from) {
      const auto site = flow.execution_states[from].item_index;
      for (auto next : flow.execution_successors[from]) {
        const auto dest = flow.execution_states[next].item_index;
        if (dest == first || (dest == start && site != first)) return;
      }
    }
    std::vector<std::string> keys{"Сx", "1", "ВП"};
    for (char c : std::to_string(order - 198)) keys.emplace_back(1, c);
    keys.insert(keys.end(), {"В↑", "2", "ВП", "9", "9", "В↑", "1", "ВП", "9", "9",
                              "*", "*", "F", "/", "F", "2", "F", ","});
    Items shifted = items;
    shifted.erase(shifted.begin() + static_cast<std::ptrdiff_t>(first),
                  shifted.begin() + static_cast<std::ptrdiff_t>(first + 2));
    const auto before = out.size();
    offer(shifted, start - 2, end - 2, projection, "long-order-integer-projection",
          "A reciprocal supplies the entry PC; F lg and a delayed integer projection supply data.",
          out, ManualStartupSequenceReport{.steps = std::move(keys),
                .reason = "Normalize the long reciprocal with F lg before running from the charged PC."}, pc);
    if (out.size() != before) out.back().saved += 2;
    return;
  }
}
} // namespace

void append_domain_representations(const CompileResult& program, const CompileOptions& options,
                                   std::vector<HardwareRewrite>& candidates) {
  const auto& items = program.items;
  if (program.feature_profile != FeatureProfile::Standard || items.empty() ||
      program.manual_startup_sequence) return;
  auto projection = finite_predicate_stores(items);
  if (projection.saved)
    candidates.push_back({"finite-word-predicate", std::move(projection.reason),
                          std::move(projection.items), projection.saved, {}});
  auto monotone = finite_monotone_tests(items, program.preloads);
  if (monotone.saved)
    candidates.push_back({"monotone-zero-branch", std::move(monotone.reason),
                          std::move(monotone.items), monotone.saved, {}});
  if (!direct_region(items)) return;
  const auto first = command(items, 0);
  if (first >= items.size()) return;
  if (!options.return_stack_script &&
      std::none_of(items.begin(), items.end(), [](const auto& cell) {
        return cell.kind == MachineItemKind::Op && condition(cell.opcode);
      })) return;
  const auto flow = build_post_layout_control_flow(items);
  if (!flow.proved) return;
  if (program.manual_setup_inputs.empty() &&
      (options.output == OutputFormat::Json || options.output == OutputFormat::All ||
       options.output == OutputFormat::Listing)) {
    if (options.return_stack_script && !options.disable_return_stack_script)
      order_projection(items, flow, first, candidates);
  }
  const auto domains = constants(program);
  if (domains.empty()) return;
  for (Index branch = 1; branch < items.size(); ++branch) {
    if (!dead_on_both_edges(items, branch)) continue;
    for (Index len = 2; len <= 9 && branch >= len + 2; ++len) {
      const auto begin = branch - 1 - len;
      const auto input = domains.find(code(items, begin - 1));
      if (input == domains.end()) continue;
      if (const auto reduced = shorter_threshold(items, begin, branch - 1, input->second, domains))
        offer(items, begin, branch - 1, {*reduced}, "observed-comparison-threshold",
              "An exact finite input domain preserves both outcomes; the residual is dead.",
              candidates);
    }
    for (Index len = 2; len <= 10 && branch >= len + 2; ++len) {
      const auto begin = branch - len;
      const auto x = domains.find(code(items, begin - 1));
      const auto y = domains.find(code(items, begin - 2));
      if (x == domains.end() || y == domains.end()) continue;
      if (const auto reduced = predicate(items, begin, branch, y->second, x->second))
        offer(items, begin, branch, *reduced, "finite-word-predicate",
              "Enumerated the full operand product; both branch continuations kill the residual.",
              candidates);
    }
  }
}

} // namespace mkpro::core::passes
