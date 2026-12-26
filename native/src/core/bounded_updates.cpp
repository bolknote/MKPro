#include "mkpro/core/bounded_updates.hpp"

#include "mkpro/core/constant_folder.hpp"
#include "mkpro/core/flow_sensitive_call_domains.hpp"
#include "mkpro/core/integer_bounds.hpp"
#include "mkpro/core/mk61_trig.hpp"
#include "mkpro/core/parser.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core {
namespace {

using Block = std::vector<V2Statement>;

std::optional<Expression> scalar(const std::string& text, int line) {
  try {
    return parse_expression(text, line);
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::optional<int> small_integer(const std::string& text) {
  int value = 0;
  const auto end = text.data() + text.size();
  const auto parsed = std::from_chars(text.data(), end, value);
  if (parsed.ec != std::errc{} || parsed.ptr != end || value < -9999999 || value > 9999999)
    return std::nullopt;
  return value;
}

std::string reversed(const std::string& op) {
  if (op == "<" || op == "<=")
    return op == "<" ? ">" : ">=";
  if (op == ">" || op == ">=")
    return op == ">" ? "<" : "<=";
  return op;
}

std::optional<V2Predicate> comparison(const V2Statement& s) {
  if (!s.predicate || !s.body.empty() || s.predicate->kind != "v2_compare")
    return std::nullopt; // Never skip or speculate a condition prelude.
  auto p = *s.predicate;
  if (small_integer(p.left) && !small_integer(p.right)) {
    std::swap(p.left, p.right);
    p.op = reversed(p.op);
  }
  if (s.negated) {
    if (p.op == "==" || p.op == "!=")
      p.op = p.op == "==" ? "!=" : "==";
    else if (p.op == ">" || p.op == "<")
      p.op = reversed(p.op) + "=";
    else if (p.op == ">=" || p.op == "<=")
      p.op = reversed(p.op).substr(0, 1);
    else
      return std::nullopt;
  }
  return p;
}

struct Limit {
  int value;
  bool lower;
};

std::optional<Limit> clamp(const V2Statement& s, const std::string& target) {
  if (s.kind != "v2_if" || !s.else_body.empty() || s.then_body.size() != 1)
    return std::nullopt;
  const auto p = comparison(s);
  const auto& store = s.then_body.front();
  if (!p || p->left != target || store.kind != "v2_assign" || store.target != target ||
      !store.expr || (*store.expr != p->right))
    return std::nullopt;
  const auto value = small_integer(p->right);
  if (!value || (p->op != "<" && p->op != ">" && p->op != "<=" && p->op != ">="))
    return std::nullopt;
  return Limit{*value, p->op.front() == '<'};
}

bool unit_step(const Expression& e, const ScalarSiteBounds& bounds) {
  if (e.kind == "call" && e.callee == "sign" && e.args.size() == 1)
    return true;
  if (e.kind == "identifier") {
    const auto it = bounds.integers.find(e.name);
    return it != bounds.integers.end() && it->second.minimum >= -1 && it->second.maximum <= 1;
  }
  const auto n = small_integer(expression_source(e));
  return n && *n >= -1 && *n <= 1;
}

// A mode-dependent step is a function on three inputs. Keep the hardware
// switch live: choose a different trigonometric sample, not a startup mode.
// Model the target's BCD trig, never the host's sin/cos or a table of keys.
using ModeValues = std::array<std::int64_t, 3>;
constexpr std::int64_t mode_scale = 100000000;

ModeValues sample_modes(mk61_trig::Function fn, int angle) {
  using mk61_trig::AngleMode;
  constexpr std::array modes{AngleMode::Rad, AngleMode::Deg, AngleMode::Grad};
  ModeValues result{};
  for (std::size_t i = 0; i < modes.size(); ++i)
    result[i] = std::llround(mk61_trig::calculate(modes[i], fn, angle) * mode_scale);
  return result;
}

struct ModeSample {
  mk61_trig::Function fn;
  int angle;
  ModeValues values;
};

const std::vector<ModeSample>& short_mode_samples() {
  static const auto samples = [] {
    std::vector<ModeSample> out;
    for (int angle = 1; angle < 1000; ++angle)
      for (const auto fn : {mk61_trig::Function::Sin, mk61_trig::Function::Cos})
        out.push_back({fn, angle, sample_modes(fn, angle)});
    return out;
  }();
  return samples;
}

// For each possible divisor q, intersect the intervals on the scaled
// sample t for which trunc((t - x) / q) produces the required displacement.
// Use open intervals even at an inclusive end. The error guard below also
// excludes signed-zero ambiguity at a nonzero truncation boundary.
struct StepWindow {
  ModeValues lower;
  ModeValues upper;
};

std::optional<StepWindow> step_window(const ModeValues& directions, int low, int high, int q) {
  StepWindow w{};
  for (std::size_t i = 0; i < directions.size(); ++i) {
    int lo = low - 2 * q, hi = high + 2 * q;
    for (int x = low; x <= high; ++x) {
      const int y = std::clamp(x + static_cast<int>(directions[i]), low, high) - x;
      lo = std::max(lo, x + (y == 0 ? -1 : y > 0 ? 1 : -2) * q);
      hi = std::min(hi, x + (y == 0 ? 1 : y > 0 ? 2 : -1) * q);
      if (lo >= hi)
        return std::nullopt;
    }
    w.lower[i] = lo * mode_scale;
    w.upper[i] = hi * mode_scale;
  }
  return w;
}

std::optional<std::string> quantized_mode_step(const Expression& step, bool reverse,
                                                const std::string& base, int low, int high) {
  using mk61_trig::Function;
  // With digit multipliers and divisors |t| <= 9 and |t - x| < 2q.
  if (low <= -27 || high >= 27 || step.kind != "call" || step.callee != "sign" ||
      step.args.size() != 1)
    return std::nullopt;
  const auto& trig = step.args.front();
  if (trig.kind != "call" || (trig.callee != "sin" && trig.callee != "cos") ||
      trig.args.size() != 1 || trig.args.front().kind != "number")
    return std::nullopt;
  const auto arg = small_integer(expression_source(trig.args.front()));
  if (!arg || *arg < 1 || *arg > 999)
    return std::nullopt;
  const bool sine = trig.callee == "sin";
  auto directions = sample_modes(sine ? Function::Sin : Function::Cos, *arg);
  constexpr auto guard = mode_scale / 10000;
  for (std::size_t i = 0; i < directions.size(); ++i) {
    auto& value = directions[i];
    if (std::abs(value) < guard) {
      // Only a true quarter-turn zero can stand for a stationary control.
      if (value != 0 || i == 0)
        return std::nullopt;
      const int half_turn = i == 1 ? 180 : 200;
      if (*arg % half_turn != (sine ? 0 : half_turn / 2))
        return std::nullopt;
    }
    value = ((value > 0) - (value < 0)) * (reverse ? -1 : 1);
  }

  // A BCD multiply, subtraction and division here have magnitudes below
  // 36. Even allowing one last-place unit per operation and quantization
  // of the trig sample, 1e-4 in the quotient dominates the total error.
  int cost = 10 + static_cast<int>(std::to_string(*arg).size()) + (low == 1 ? 0 : 2);
  std::int64_t slack = 0;
  std::optional<std::string> best;
  for (int q = 1; q <= 9; ++q) {
    const auto window = step_window(directions, low, high, q);
    if (!window)
      continue;
    for (const auto& sample : short_mode_samples()) {
      const int digits = sample.angle < 10 ? 1 : sample.angle < 100 ? 2 : 3;
      for (int k = 1; k <= 9; ++k) {
        const int cells = digits + 4 + (k == 1 ? 0 : 2) + (q == 1 ? 0 : 2);
        if (cells > cost || (cells == cost && !best))
          continue;
        auto margin = mode_scale;
        for (std::size_t i = 0; i < directions.size(); ++i) {
          const auto t = sample.values[i] * k;
          margin = std::min({margin, t - window->lower[i], window->upper[i] - t});
        }
        margin /= q;
        if (margin < guard || (cells == cost && margin <= slack))
          continue;
        std::string x = sample.fn == Function::Sin ? "sin(" : "cos(";
        x += std::to_string(sample.angle) + ")";
        if (k != 1)
          x += " * " + std::to_string(k);
        x = "(" + x + " - " + base + ")";
        if (q != 1)
          x += " / " + std::to_string(q);
        best = "int(" + x + ")";
        cost = cells;
        slack = margin;
      }
    }
  }
  return best;
}

// A value clamped after a unit step, and its actual displacement. For b in
// [L,H] and s in {-1,0,1}, t = b + s - L + 1 lies in [0,H-L+2]. Only
// the two overshoots have an integral quotient. Keep the step in its own
// destination, evaluating it once even when it depends on the angle mode.
bool fold_step(Block& block, std::size_t i, const ScalarSiteBounds& bounds, bool mode_builtins,
               std::vector<OptimizationReport>& reports) {
  auto& update = block[i];
  auto& delta = block[i + 3];
  if (update.kind != "v2_assign" || !update.target || !update.expr ||
      delta.kind != "v2_assign" || !delta.target || !delta.expr || delta.target == update.target)
    return false;
  const auto destination = scalar(*delta.target, delta.line);
  if (!destination || destination->kind != "identifier")
    return false;
  auto lo = clamp(block[i + 1], *update.target);
  auto hi = clamp(block[i + 2], *update.target);
  if (!lo || !hi || lo->lower == hi->lower)
    return false;
  if (!lo->lower)
    std::swap(lo, hi);
  if (lo->value >= hi->value)
    return false;
  const auto change = scalar(*delta.expr, delta.line);
  const auto sum = scalar(*update.expr, update.line);
  if (!change || change->kind != "binary" || change->op != "-" ||
      !change->left || !change->right || change->left->kind != "identifier" ||
      change->left->name != update.target || change->right->kind != "identifier" ||
      !sum || sum->kind != "binary" || (sum->op != "+" && sum->op != "-") ||
      !sum->left || !sum->right)
    return false;
  const auto& base = change->right->name;
  auto range = bounds.integers.find(base);
  if (range == bounds.integers.end() || base == *delta.target || base == *update.target ||
      range->second.minimum < lo->value || range->second.maximum > hi->value)
    return false;
  const Expression* operand = sum->left.get();
  const Expression* step = sum->right.get();
  if (sum->op == "+" && step->kind == "identifier" && step->name == base)
    std::swap(operand, step);
  if (operand->kind != "identifier" || operand->name != base || !unit_step(*step, bounds))
    return false;
  const auto& diff = *delta.target;
  const auto tail = block.begin() + static_cast<std::ptrdiff_t>(i + 4);
  if (const auto literal = small_integer(expression_source(*step))) {
    // A known direction can only cross one endpoint. Its signed distance
    // gives the displacement directly, including zero at that endpoint.
    const int direction = sum->op == "+" ? *literal : -*literal;
    const int endpoint = direction > 0 ? hi->value : lo->value;
    delta.expr = direction == 0 ? "0" : "sign(" + std::to_string(endpoint) + " - " + base + ")";
    delta.line = update.line;
    update.expr = base + " + " + diff;
    block[i + 1] = std::move(update);
    block[i] = std::move(delta);
    block.erase(tail - 2, tail);
    return true;
  }
  const auto projection = mode_builtins
      ? quantized_mode_step(*step, sum->op == "-", base, lo->value, hi->value)
      : std::nullopt;
  const int span = hi->value - lo->value + 2;
  if (!projection && !exact_decimal_division(span, static_cast<double>(span)))
    return false;
  V2Statement initial = delta;
  initial.line = update.line;
  update.expr = base + " + " + diff;
  // When the proposal is copied straight back to the original scalar,
  // write the result there first. Keep the reverse copy for any other
  // observers; normal dead-state elimination can then free a scratch slot.
  if (i + 4 < block.size()) {
    auto& copy = block[i + 4];
    if (copy.kind == "v2_assign" && copy.target == base && copy.expr == update.target) {
      copy.expr = base;
      copy.target = update.target;
      update.target = base;
    }
  }
  if (projection) {
    initial.expr = *projection;
    reports.push_back({"quantized-mode-step",
                       "Proved the bounded displacement on every integer and angle mode: " +
                           *projection + "."});
    block[i + 1] = std::move(update);
  } else {
    const int offset = 1 - lo->value;
    const std::string shift = offset == 0 ? "" : (offset > 0 ? " + " : " - ") +
                                                    std::to_string(offset > 0 ? offset : -offset);
    initial.expr = sum->op == "+" ? expression_source(*step) : "-(" + expression_source(*step) + ")";
    V2Statement mask = delta;
    mask.kind = "v2_update";
    mask.op = "*=";
    mask.expr = "sign(frac((" + diff + " + " + base + shift + ") / " + std::to_string(span) + "))";
    block[i + 2] = std::move(update);
    block[i + 1] = std::move(mask);
  }
  block[i] = std::move(initial);
  block.erase(tail - (projection ? 2 : 1), tail);
  return true;
}

// Exact, common fixed-point units. The two endpoints and their difference
// must all fit in eight digits, without any floating-point conversion.
std::optional<int> fraction_units(const std::string& text) {
  if (text == "0")
    return 0;
  if (!text.starts_with("0.") || text.size() < 3 || text.size() > 10 ||
      text.find_first_not_of("0123456789", 2) != std::string::npos)
    return std::nullopt;
  int units = 0;
  for (std::size_t i = 2; i < 10; ++i)
    units = units * 10 + (i < text.size() ? text[i] - '0' : 0);
  return units;
}

std::string format_fraction(int n) {
  std::string digits = std::to_string(100000000 + n);
  digits[0] = '0';
  digits.insert(1, ".");
  while (digits.back() == '0')
    digits.pop_back();
  return digits;
}

bool single_call(const Block& block) {
  return block.size() == 1 && block.front().kind == "v2_invoke" && block.front().name &&
         block.front().args.size() == 1;
}

// The integer distance and the fractional cut can share a private
// parameter. For x above k, compare f < x - (k - cut); for the opposite
// order compare f < (k + cut) - x. Never round f by adding k to it.
struct ThresholdOffset {
  std::string fraction;
  std::string index;
  ExactIntegralDomain range;
  int pivot;
  bool above;
};

std::optional<std::string> shifted_cut(const ThresholdOffset& offset, const std::string& value) {
  const auto units = fraction_units(value);
  if (!units || *units == 0)
    return std::nullopt;
  std::int64_t scale = 100000000;
  int cut = *units;
  while (cut % 10 == 0) {
    scale /= 10;
    cut /= 10;
  }
  // The cut has a nonzero last digit. Test both the new literal and
  // every possible subtraction against the ROM's eight-digit mantissa.
  const auto shifted = offset.pivot * scale + (offset.above ? -cut : cut);
  if (shifted <= 0 || shifted > 99999999 ||
      offset.range.minimum * scale - shifted < -99999999 ||
      offset.range.maximum * scale - shifted > 99999999)
    return std::nullopt;
  std::string digits = std::to_string(shifted);
  const auto places = std::to_string(scale).size() - 1;
  if (digits.size() <= places)
    digits.insert(0, places + 1 - digits.size(), '0');
  digits.insert(digits.size() - places, ".");
  return digits;
}

bool absorb_offset(const ThresholdOffset& offset, const std::vector<std::string*>& stores,
                   V2Predicate& test, const std::string& slot) {
  std::vector<std::string> shifted;
  for (const auto* store : stores) {
    const auto value = shifted_cut(offset, *store);
    if (!value)
      return false;
    shifted.push_back(*value);
  }
  for (std::size_t i = 0; i < stores.size(); ++i)
    *stores[i] = std::move(shifted[i]);
  // Put the selected value first. C - i is the exact negation of
  // i - C (proved in shifted_cut); add the fraction last, never to i.
  // This order can consume the operand directly from a guard's stack.
  test.left = "(" + slot + " - " + offset.index + ")";
  if (offset.above) {
    test.left += " + (" + offset.fraction + ")";
    test.right = "0";
  } else {
    test.right = offset.fraction;
    test.op = reversed(test.op);
  }
  return true;
}

struct UpdatePlan {
  const BoundedUpdateOptions& options;
  std::map<std::string, int> staged_calls;
  std::map<std::string, ThresholdOffset> offsets;
  const V2Statement* entry = nullptr;
  bool reflect_caps = false;
  bool mode_builtins = false;
};

// P ? f(a) : (Q ? f(b) : skip) can share the entire continuation. The
// nonzero selector is a proved numeric field, not a second evaluation of P.
// Q stays short-circuited; its evaluation must not change the selector.
bool share_guarded_call(V2Statement& s, const ScalarSiteBounds& bounds, UpdatePlan& plan,
                        const std::string& caller) {
  if (s.kind != "v2_if" || s.then_body.size() != 1 || s.else_body.size() != 1)
    return false;
  const auto p = comparison(s);
  if (!p || p->right != "0" || (p->op != "==" && p->op != "!="))
    return false;
  const auto it = bounds.integers.find(p->left);
  if (it == bounds.integers.end())
    return false;
  const bool direct = single_call(s.then_body);
  const auto& first = direct ? s.then_body : s.else_body;
  const auto& nested = (direct ? s.else_body : s.then_body).front();
  if (!single_call(first) || nested.kind != "v2_if" || !nested.else_body.empty() ||
      !single_call(nested.then_body) || first.front().name != nested.then_body.front().name)
    return false;
  const auto q = comparison(nested);
  if (!q || !bounds.integers.contains(q->left) ||
      (!small_integer(q->right) && !bounds.integers.contains(q->right)))
    return false;
  const bool nonzero = direct == (p->op == "!=");
  const auto& a = first.front().args.front();
  const auto& b = nested.then_body.front().args.front();
  const auto at_zero = fraction_units(nonzero ? b : a);
  const auto at_nonzero = fraction_units(nonzero ? a : b);
  if (!at_zero || !at_nonzero)
    return false;
  V2Statement shared = first.front();
  const int difference = *at_nonzero - *at_zero;
  const auto& callee = *shared.name;
  const auto slot = plan.options.private_arguments.find(callee);
  const bool stage = difference != 0 && callee != caller &&
                     slot != plan.options.private_arguments.end();
  if (difference != 0 && !stage) {
    const auto& x = p->left;
    std::string select = it->second.minimum >= -1 && it->second.maximum <= 1 ? x : "sign(" + x + ")";
    if (it->second.minimum < 0)
      select = "abs(" + select + ")";
    const auto coefficient = format_fraction(difference < 0 ? -difference : difference);
    const auto op = difference < 0 ? " - " : " + ";
    const int magnitude = difference < 0 ? -difference : difference;
    // A one-digit multiplier can share the scale for both endpoints.
    // The integer quotient is exact, as are both possible products.
    if (*at_zero % magnitude == 0 && *at_zero / magnitude <= 9 && *at_zero != 0) {
      shared.args.front() = coefficient + " * (" + std::to_string(*at_zero / magnitude) +
                            op + select + ")";
    } else {
      shared.args.front() = (nonzero ? b : a) + op + coefficient + " * " + select;
    }
  }
  V2Statement lhs;
  lhs.kind = "v2_condition";
  lhs.predicate = s.predicate;
  lhs.negated = s.negated != !direct;
  lhs.line = s.line;
  V2Statement rhs;
  rhs.kind = "v2_condition";
  rhs.predicate = nested.predicate;
  rhs.negated = nested.negated;
  rhs.line = nested.line;
  if (stage) {
    // The first guard always runs. Only its false edge can execute the
    // second prelude. If both guards fail, the unused store is private.
    const auto& param = slot->second.slot;
    const auto assignment = [&](const std::string& literal, int line) {
      V2Statement store;
      store.kind = "v2_assign";
      store.target = param;
      store.expr = literal;
      store.line = line;
      return store;
    };
    lhs.body.push_back(assignment(a, lhs.line));
    rhs.body.push_back(assignment(b, rhs.line));
    shared.args.front() = param;
    plan.staged_calls[callee] += 2;
  }
  V2Statement either;
  either.kind = "v2_condition";
  either.line = s.line;
  either.op = "||";
  either.body = {std::move(lhs), std::move(rhs)};
  s.kind = "v2_logical_if";
  s.predicate.reset();
  s.negated = false;
  s.body = {std::move(either)};
  s.then_body = {std::move(shared)};
  s.else_body.clear();
  s.has_else_body = false;
  return true;
}

bool proper_fraction(const std::string& text, int line, const ScalarSiteBounds& bounds) {
  if (fraction_units(text))
    return true;
  const auto& truncated = bounds.nonnegative_truncations;
  if (const auto it = truncated.find(text); it != truncated.end())
    return it->second.valid() && it->second.minimum == 0 && it->second.maximum == 0;
  auto e = scalar(text, line);
  if (!e || e->kind != "call" || e->callee != "frac" || e->args.size() != 1 ||
      e->args.front().kind != "identifier")
    return false;
  const auto& name = e->args.front().name;
  if (const auto it = bounds.integers.find(name); it != bounds.integers.end())
    return it->second.minimum >= 0;
  const auto it = truncated.find(name);
  return it != truncated.end() && it->second.valid() && it->second.minimum >= 0;
}

// A lexicographic comparison has a unit gap away from its tie. Comparing
// differences, rather than adding the fractional key to a large integer,
// preserves *all* its digits at equality.
bool fold_order(V2Statement& s, const ScalarSiteBounds& bounds, UpdatePlan& plan,
                const std::string& caller) {
  if (s.kind != "v2_logical_if" || s.negated || s.body.size() != 1)
    return false;
  const auto& either = s.body.front();
  if (either.op != "||" || either.negated || either.body.size() != 2)
    return false;
  const auto& both = either.body[either.body.front().op == "&&" ? 0U : 1U];
  const auto& strict = either.body[either.body.front().op == "&&" ? 1U : 0U];
  if (both.op != "&&" || both.negated || both.body.size() != 2)
    return false;
  auto main = comparison(strict);
  auto equal = comparison(both.body.front());
  auto tie = comparison(both.body.back());
  if (!main || !equal || !tie)
    return false;
  if (tie->op == "==")
    std::swap(tie, equal);
  if (equal->op != "==" || main->left != equal->left ||
      !bounds.integers.contains(main->left))
    return false;
  const auto k = small_integer(equal->right);
  const auto bound = small_integer(main->right);
  if (!k || !bound)
    return false;
  const bool above = (main->op == ">" && *bound == *k) ||
                     (main->op == ">=" && *bound == *k + 1);
  const bool below = (main->op == "<" && *bound == *k) ||
                     (main->op == "<=" && *bound == *k - 1);
  if ((!above && !below) || !proper_fraction(tie->left, s.line, bounds) ||
      !proper_fraction(tie->right, s.line, bounds))
    return false;
  if (tie->op == ">" || tie->op == ">=") {
    std::swap(tie->left, tie->right);
    tie->op = reversed(tie->op);
  }
  if (tie->op != "<" && tie->op != "<=")
    return false;
  // Only an entry test sees the caller's unmodified value. Record the
  // alternative now, but commit it only after accounting for every call.
  const auto parameter = plan.options.private_arguments.find(caller);
  if (plan.entry == &s && parameter != plan.options.private_arguments.end() &&
      parameter->second.single_read && parameter->second.slot == tie->right) {
    plan.offsets.emplace(caller, ThresholdOffset{tie->left, main->left,
                                                bounds.integers.at(main->left), *k, above});
  }
  tie->left = "(" + tie->left + " - " + tie->right + ")";
  tie->right = above ? "(" + equal->left + " - " + equal->right + ")"
                     : "(" + equal->right + " - " + equal->left + ")";
  s.kind = "v2_if";
  s.body.clear();
  s.predicate = std::move(tie);
  return true;
}

// Follow one dependency without reassociating arithmetic. Only literal
// siblings may move, and only across commutative operators. No second
// state read, callback, indexed operand or implicit stack access is allowed.
bool start_with(Expression& value, const std::string& name) {
  if (value.kind == "identifier")
    return value.name == name;
  if (value.kind == "unary" && value.op == "-" && value.expr)
    return start_with(*value.expr, name);
  if (value.kind == "call" && value.args.size() == 1) {
    if (value.callee != "int" && value.callee != "frac" && value.callee != "abs" &&
        value.callee != "sign" && value.callee != "pow10" && value.callee != "sqr")
      return false;
    return start_with(value.args.front(), name);
  }
  if (value.kind != "binary" || !value.left || !value.right)
    return false;
  const bool commutative = value.op == "+" || value.op == "*";
  if (!commutative && value.op != "-" && value.op != "/")
    return false;
  if (value.right->kind == "number")
    return start_with(*value.left, name);
  if (!commutative || value.left->kind != "number" || !start_with(*value.right, name))
    return false;
  std::swap(value.left, value.right);
  return true;
}

bool sink_accumulator(const V2Statement& producer, V2Statement& update) {
  if (producer.kind != "v2_assign" || !producer.target || update.kind != "v2_update" ||
      !update.expr || !update.target || producer.target == update.target ||
      (update.op != "+=" && update.op != "*="))
    return false;
  const auto target = scalar(*update.target, update.line);
  auto rhs = scalar(*update.expr, update.line);
  if (!target || target->kind != "identifier" || !rhs || rhs->kind == "identifier" ||
      !start_with(*rhs, *producer.target))
    return false;
  update.expr = "(" + expression_source(*rhs) + ") " +
                (*update.op == "+=" ? "+" : "*") + " " + *update.target;
  update.kind = "v2_assign";
  update.op.reset();
  return true;
}

// After a scalar write the new value may still be in X. For integer x,
// x > k and x <= k can compare x - (k + 1) instead of loading k before
// x. Both differences must be exact; ties subtract positive equals (+0).
bool compare_successor(const V2Statement& previous, V2Statement& branch,
                       const ScalarSiteBounds& bounds) {
  if (branch.kind != "v2_if" || !previous.target ||
      (previous.kind != "v2_update" && previous.kind != "v2_assign"))
    return false;
  auto p = comparison(branch);
  if (!p || p->left != *previous.target || (p->op != ">" && p->op != "<=") ||
      clamp(branch, p->left))
    return false;
  const auto k = small_integer(p->right);
  const auto it = bounds.integers.find(p->left);
  if (!k || *k <= 0 || it == bounds.integers.end() ||
      it->second.minimum < *k + 1 - 99999999 || it->second.maximum > 99999999)
    return false;
  const auto successor = std::to_string(*k + 1);
  if (successor.size() > p->right.size())
    return false;
  p->op = p->op == ">" ? ">=" : "<";
  p->right = successor;
  branch.predicate = std::move(p);
  branch.negated = false;
  return true;
}

bool distance_builtin(const std::string& name) {
  return name == "int" || name == "sqr" || name == "frac" || name == "abs" ||
         name == "sign" || name == "sin" || name == "cos";
}

// Reflect an exact accumulated difference before an upper bound:
//   v += a - b; v = min(v, k)  ->  v = -max((b - a) - v, -k)
//   v -= b;     v = min(v, k)  ->  v = -max(b - v, -k)
// No change of association through a rounded operation. The pre-update
// value is positive, so cancellation in the reflected subtraction is
// between positive equals. Only pure, directly addressed operands move.
bool pure_distance(const Expression& e, const ScalarSiteBounds& bounds) {
  if (e.kind == "number")
    return true;
  if (e.kind == "identifier")
    return bounds.integers.contains(e.name);
  if (e.kind == "unary" && e.op == "-" && e.expr)
    return pure_distance(*e.expr, bounds);
  if (e.kind == "binary" && e.left && e.right &&
      (e.op == "+" || e.op == "-" || e.op == "*" || e.op == "/"))
    return pure_distance(*e.left, bounds) && pure_distance(*e.right, bounds);
  // The reflected update moves the entire extremum, not its operands:
  // the absorbing zero of K max must stay inside the expression.
  if (e.kind == "call" && e.callee == "max0" && e.args.size() == 2U)
    return pure_distance(e.args[0], bounds) && pure_distance(e.args[1], bounds);
  return e.kind == "call" && e.args.size() == 1 && distance_builtin(e.callee) &&
         pure_distance(e.args.front(), bounds);
}

bool reflect_capped_update(V2Statement& update, const V2Statement& cap,
                           const ScalarSiteDomains& sites, const ScalarSiteBounds& after) {
  if (cap.kind != "v2_assign" || !cap.expr || !cap.target || update.target != cap.target ||
      update.kind != "v2_update" || !update.expr || !cap.body.empty() || !update.body.empty() ||
      (update.op != "+=" && update.op != "-="))
    return false;
  const auto& target = *cap.target;
  const auto before = sites.find(&update);
  if (before == sites.end() || !after.integers.contains(target))
    return false;
  const auto input = before->second.integers.find(target);
  if (input == before->second.integers.end() || input->second.minimum <= 0)
    return false;
  const auto bound = scalar(*cap.expr, cap.line);
  if (!bound || bound->kind != "call" || bound->args.size() != 2 ||
      (bound->callee != "min" && bound->callee != "min0"))
    return false;
  const auto& a = bound->args[0];
  const auto& b = bound->args[1];
  const bool first = a.kind == "identifier" && a.name == target;
  if (!first && (b.kind != "identifier" || b.name != target))
    return false;
  const auto limit = small_integer(expression_source(first ? b : a));
  if (!limit || *limit <= 0)
    return false;
  const auto term = scalar(*update.expr, update.line);
  if (!term || !pure_distance(*term, before->second))
    return false;
  std::string distance;
  if (update.op == "-=")
    distance = expression_source(*term);
  else if (term->kind == "binary" && term->op == "-")
    distance = "(" + expression_source(*term->right) + ") - (" +
               expression_source(*term->left) + ")";
  else if (term->kind == "unary" && term->op == "-")
    distance = expression_source(*term->expr);
  else
    return false;
  const std::string maximum = bound->callee == "min" ? "max" : "max0";
  update.kind = "v2_assign";
  update.expr = "-" + maximum + "((" + distance + ") - " + target +
                ", -" + std::to_string(*limit) + ")";
  update.op.reset();
  return true;
}

void rewrite(Block& block, const ScalarSiteDomains& sites, std::vector<OptimizationReport>& reports,
             UpdatePlan& plan, const std::string& caller) {
  // Process children first. Erasing a tail statement cannot invalidate the
  // identities of the remaining prefix for the next (earlier) proof.
  for (std::size_t n = block.size(); n > 0; --n) {
    const auto i = n - 1;
    auto& s = block[i];
    rewrite(s.body, sites, reports, plan, caller);
    rewrite(s.then_body, sites, reports, plan, caller);
    rewrite(s.else_body, sites, reports, plan, caller);
    if (plan.options.sink_accumulators && i > 0 && sink_accumulator(block[i - 1], s)) {
      reports.push_back({"late-accumulator-load",
                         "Evaluated the previous scalar's arithmetic chain before loading the accumulator."});
      continue;
    }
    const auto facts = sites.find(&s);
    if (facts == sites.end())
      continue;
    if (plan.reflect_caps && i > 0 &&
        reflect_capped_update(block[i - 1], s, sites, facts->second)) {
      block.erase(block.begin() + static_cast<std::ptrdiff_t>(i));
      reports.push_back({"reflected-capped-update",
                         "Absorbed the upper-bound negation into an exact accumulated difference."});
      continue;
    }
    if (i + 3 < block.size() && fold_step(block, i, facts->second, plan.mode_builtins, reports)) {
      reports.push_back({"bounded-unit-step",
                         "Computed the actual displacement including both clamped endpoints."});
    } else if (share_guarded_call(s, facts->second, plan, caller)) {
      reports.push_back({"guarded-call-selection",
                         "Shared mutually exclusive calls with an exact argument selection."});
    } else if (plan.options.sink_accumulators && i > 0 &&
               compare_successor(block[i - 1], s, facts->second)) {
      reports.push_back({"integer-successor-compare",
                         "Used the integer successor threshold to compare the last result in X."});
    } else if (fold_order(s, facts->second, plan, caller)) {
      reports.push_back({"fractional-tie-break",
                         "Compared a unit-bounded residual with the signed integer distance."});
    }
  }
}

// Walk the same blocks as rewrite. No pointers into the original vectors
// survive its erasures. Calls from expressions and match actions are counted
// by the caller census but cannot be staged, so they block signature changes.
void drop_staged_arguments(Block& block, const std::string& callee, const std::string& slot,
                           std::vector<std::string*>& stores) {
  for (auto& s : block) {
    if (s.kind == "v2_invoke" && s.name == callee)
      s.args.clear();
    if (s.kind == "v2_assign" && s.target == slot && s.expr)
      stores.push_back(&*s.expr);
    drop_staged_arguments(s.body, callee, slot, stores);
    drop_staged_arguments(s.then_body, callee, slot, stores);
    drop_staged_arguments(s.else_body, callee, slot, stores);
  }
}

} // namespace

void fold_bounded_updates(V2Program& program, std::vector<OptimizationReport>& reports,
                          const BoundedUpdateOptions& options) {
  const auto inferred = options.input_sites ? ScalarSiteDomains{} : prove_scalar_site_domains(program);
  const auto& facts = options.input_sites ? *options.input_sites : inferred;
  if (facts.empty())
    return;
  UpdatePlan plan{options, {}, {}};
  plan.mode_builtins = std::none_of(program.rules.begin(), program.rules.end(), [](const auto& r) {
    return r.name == "sign" || r.name == "sin" || r.name == "cos" || r.name == "int";
  });
  plan.reflect_caps = options.sink_accumulators &&
      std::none_of(program.rules.begin(), program.rules.end(), [](const auto& rule) {
        const auto& name = rule.name;
        return name == "min" || name == "min0" || name == "max" || name == "max0" ||
               distance_builtin(name);
      });
  for (auto& rule : program.rules) {
    plan.entry = rule.body.empty() ? nullptr : &rule.body.front();
    rewrite(rule.body, facts, reports, plan, rule.name);
  }
  plan.entry = nullptr;
  rewrite(program.body, facts, reports, plan, {});
  for (auto& rule : program.rules) {
    const auto staged = plan.staged_calls.find(rule.name);
    if (staged == plan.staged_calls.end())
      continue;
    reports.push_back({"guarded-argument-staging",
                       "Staged literal arguments in the private parameter of " + rule.name + "."});
    if (staged->second != options.private_arguments.at(rule.name).calls)
      continue;
    const auto& argument = options.private_arguments.at(rule.name);
    std::vector<std::string*> stores;
    rule.params.clear();
    drop_staged_arguments(program.body, rule.name, argument.slot, stores);
    for (auto& caller : program.rules)
      drop_staged_arguments(caller.body, rule.name, argument.slot, stores);
    const auto offset = plan.offsets.find(rule.name);
    if (offset != plan.offsets.end() && stores.size() == static_cast<std::size_t>(argument.calls) &&
        absorb_offset(offset->second, stores, *rule.body.front().predicate, argument.slot)) {
      reports.push_back({"staged-threshold-offset",
                         "Absorbed an integer distance into all exact fractional arguments of " +
                             rule.name + "."});
    }
    reports.push_back({"staged-argument-elision",
                       "All calls prepare the argument before entering " + rule.name + "."});
  }
}

} // namespace mkpro::core
