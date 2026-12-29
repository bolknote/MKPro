#include "mkpro/core/post_layout_packed_sign.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"
#include "mkpro/core/post_layout_progress_bounds.hpp"

#include "mkpro/core/detail/dense_ordered_worklist.hpp"
#include "numeric_proof_cache.hpp"
#include "numeric_progress_screen.hpp"
#include "numeric_progress_reuse.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/int128.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/layout_search_artifact.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/stable_register_value_flow.hpp"
#include "mkpro/core/passes/liveness_analysis.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <deque>
#include <functional>
#include <iostream>
#include <map>
#include <numeric>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace mkpro::core {
namespace {
thread_local bool force_sparse_numeric_for_testing = false;
using Range = std::optional<OrdinaryNumericRange>;
constexpr std::int64_t limit = 99999999;

struct ExactSetupDecimal {
  std::int64_t mantissa = 0;
  int scale = 0;
};

std::optional<ExactSetupDecimal> normalize_exact_setup_decimal(Int128 value, int scale) {
  if (scale < 0)
    return std::nullopt;
  while (scale > 0 && value != 0 && (value % 10) == 0) {
    value /= 10;
    --scale;
  }
  if (value == 0)
    return ExactSetupDecimal{0, 0};
  const Int128 abs_value = value < 0 ? -value : value;
  Int128 sig = abs_value;
  while (sig != 0 && (sig % 10) == 0)
    sig /= 10;
  if (sig > 99999999 || abs_value > 99999999 || scale > 7)
    return std::nullopt;
  return ExactSetupDecimal{static_cast<std::int64_t>(value), scale};
}

std::optional<ExactSetupDecimal> parse_exact_setup_decimal(std::string_view text) {
  while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
  while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
  if (text.empty())
    return std::nullopt;
  bool negative = false;
  if (text.front() == '-') {
    negative = true;
    text.remove_prefix(1);
  } else if (text.front() == '+') {
    text.remove_prefix(1);
  }
  if (text.empty())
    return std::nullopt;
  Int128 mantissa = 0;
  int scale = 0;
  bool saw_dot = false;
  bool saw_digit = false;
  for (const char ch : text) {
    if (ch == '.') {
      if (saw_dot)
        return std::nullopt;
      saw_dot = true;
      continue;
    }
    if (ch < '0' || ch > '9')
      return std::nullopt;
    saw_digit = true;
    if (mantissa > 99999999)
      return std::nullopt;
    mantissa = mantissa * 10 + (ch - '0');
    if (saw_dot)
      ++scale;
  }
  if (!saw_digit)
    return std::nullopt;
  return normalize_exact_setup_decimal(negative ? -mantissa : mantissa, scale);
}

std::string format_exact_setup_decimal(ExactSetupDecimal value) {
  if (value.mantissa == 0)
    return "0";
  const bool negative = value.mantissa < 0;
  std::string digits = std::to_string(negative ? -value.mantissa : value.mantissa);
  std::string out = negative ? "-" : "";
  if (value.scale == 0) {
    out += digits;
    return out;
  }
  if (static_cast<int>(digits.size()) <= value.scale) {
    out += "0.";
    out.append(static_cast<std::size_t>(value.scale) - digits.size(), '0');
    out += digits;
    return out;
  }
  const std::size_t split = digits.size() - static_cast<std::size_t>(value.scale);
  out.append(digits, 0, split);
  out.push_back('.');
  out.append(digits, split, std::string::npos);
  return out;
}

std::optional<ExactSetupDecimal> eval_exact_setup_expression(
    const Expression& expr, const std::map<std::string, ExactSetupDecimal>& bindings) {
  if (expr.kind == "number")
    return parse_exact_setup_decimal(expr.raw.empty() ? expr.text : expr.raw);
  if (expr.kind == "identifier") {
    const auto found = bindings.find(expr.name);
    return found == bindings.end() ? std::nullopt : std::optional{found->second};
  }
  if (expr.kind == "unary" && expr.op == "-" && expr.expr != nullptr) {
    const auto inner = eval_exact_setup_expression(*expr.expr, bindings);
    if (!inner)
      return std::nullopt;
    return normalize_exact_setup_decimal(-Int128(inner->mantissa), inner->scale);
  }
  if (expr.kind == "binary" && expr.left != nullptr && expr.right != nullptr) {
    const auto lhs = eval_exact_setup_expression(*expr.left, bindings);
    const auto rhs = eval_exact_setup_expression(*expr.right, bindings);
    if (!lhs || !rhs)
      return std::nullopt;
    if (expr.op == "+" || expr.op == "-") {
      const int target_scale = std::max(lhs->scale, rhs->scale);
      if (target_scale > 7)
        return std::nullopt;
      Int128 a = lhs->mantissa;
      Int128 b = rhs->mantissa;
      for (int s = lhs->scale; s < target_scale; ++s) a *= 10;
      for (int s = rhs->scale; s < target_scale; ++s) b *= 10;
      return normalize_exact_setup_decimal(expr.op == "+" ? (a + b) : (a - b), target_scale);
    }
    if (expr.op == "*") {
      return normalize_exact_setup_decimal(
          Int128(lhs->mantissa) * Int128(rhs->mantissa), lhs->scale + rhs->scale);
    }
  }
  return std::nullopt;
}

bool collect_exact_setup_expr_identifiers(const Expression& expr,
                                          std::set<std::string>& ids) {
  if (expr.kind == "number")
    return true;
  if (expr.kind == "identifier") {
    ids.insert(expr.name);
    return true;
  }
  if (expr.kind == "unary" && expr.op == "-" && expr.expr != nullptr)
    return collect_exact_setup_expr_identifiers(*expr.expr, ids);
  if (expr.kind == "binary" && expr.left != nullptr && expr.right != nullptr &&
      (expr.op == "+" || expr.op == "-" || expr.op == "*")) {
    return collect_exact_setup_expr_identifiers(*expr.left, ids) &&
           collect_exact_setup_expr_identifiers(*expr.right, ids);
  }
  return false;
}

bool transports_untouched_registers(int code, AddressSpaceModel model) {
  if (code == 0x4f || code == 0x6f)
    return model == AddressSpaceModel::Mk61SMiniExpanded;
  if (code < 0 || code == 0x1f ||
      (code >= 0x70 && (code & 15) == 15))
    return false;
  const int family = code & 0xf0;
  return code <= 0x3b || (code >= 0x40 && code <= 0x4e) ||
      (code >= 0x51 && code <= 0x5e) || (code >= 0x60 && code <= 0x6e) ||
      (family >= 0x70 && family <= 0xe0);
}


Range bounded(std::int64_t lower, std::int64_t upper, bool integral) {
  if (lower < -limit || upper > limit || lower > upper)
    return std::nullopt;
  return OrdinaryNumericRange{lower, upper, integral};
}

Range join(const Range& left, const Range& right) {
  if (!left || !right)
    return std::nullopt;
  return bounded(std::min(left->lower, right->lower),
                 std::max(left->upper, right->upper),
                 left->integral && right->integral);
}

// Used only after each caller bounds the exponent to 0..8. These powers
// and every interval endpoint below are exactly representable on the MK-61.
std::int64_t decimal_power(std::int64_t exponent) {
  constexpr std::array<std::int64_t, 9> powers{1, 10, 100, 1000, 10000,
      100000, 1000000, 10000000, 100000000};
  return powers[static_cast<std::size_t>(exponent)];
}

// A must lattice of ordinary values n / denominator. Each integer n between
// the endpoints is admitted. Non-integral lattices survive only operations
// whose complete result set is exactly representable with eight digits.
struct QuantizedRange {
  std::int64_t lower, upper, denominator;
  bool operator==(const QuantizedRange&) const = default;
};
using Quantum = std::optional<QuantizedRange>;

// F 10^x raises ЕГГ0Г at the last two eight-digit words below
// |x| = 1. Its unchanged X register is not a numeric result. A coarse
// interval crossing those words needs a lattice that excludes all four.
bool may_fault_pow10(const OrdinaryNumericRange& range, const Quantum& quantum) {
  if (range.integral || range.lower >= 1 || range.upper <= -1 ||
      (range.lower == 0 && range.upper == 0))
    return false;
  if (!quantum)
    return true;
  constexpr std::int64_t scale = 100000000;
  for (const auto word : {-99999999, -99999998, 99999998, 99999999}) {
    const auto scaled = word * quantum->denominator;
    if (scaled % scale == 0 && scaled / scale >= quantum->lower &&
        scaled / scale <= quantum->upper)
      return true;
  }
  return false;
}

Range unary(int opcode, const Range& input) {
  if (!input)
    return std::nullopt;
  const auto [lo, hi, integral] = *input;
  if (opcode == 0x0b)
    return bounded(-hi, -lo, integral);
  if (opcode == 0x31) // abs
    return bounded(lo >= 0 ? lo : hi <= 0 ? -hi : 0,
                   std::max(-lo, hi), integral);
  if (opcode == 0x32)
    return bounded((lo > 0) - (lo < 0), (hi > 0) - (hi < 0), true);
  if (opcode == 0x34)
    return bounded(lo, hi, true);
  if (opcode == 0x35)
    return integral ? bounded(0, 0, true)
                    : bounded(lo >= 0 ? 0 : -1, hi <= 0 ? 0 : 1, false);
  if (opcode == 0x22) {
    const auto a = lo * lo, b = hi * hi;
    return bounded(lo <= 0 && hi >= 0 ? 0 : std::min(a, b), std::max(a, b), integral);
  }
  if (opcode == 0x15 && lo >= -99 && hi <= 7) {
    // Monotone ordinary exponentiation, enclosed by exactly representable
    // integer powers. Do not evaluate transcendental functions on the host.
    // Negative powers have the outward integer enclosure [0, 1]; this does
    // not certify zero exclusion or an integral result. Raw/unknown inputs
    // and exponents outside the admitted normal-result domain stay unknown.
    return bounded(lo < 0 ? 0 : decimal_power(lo),
                   hi < 0 ? 1 : decimal_power(hi), integral && lo >= 0);
  }
  return std::nullopt;
}

Range binary(int opcode, const Range& y, const Range& x) {
  if (!x || !y)
    return std::nullopt;
  if (opcode == 0x36) {
    // Kmax may prefer zero to a positive operand. It still returns one of
    // its inputs; do not import the host's max ordering into this analysis.
    return join(x, y);
  }
  const bool integral = x->integral && y->integral;
  if (opcode == 0x10)
    return bounded(y->lower + x->lower, y->upper + x->upper, integral);
  if (opcode == 0x11)
    return bounded(y->lower - x->upper, y->upper - x->lower, integral);
  if (opcode == 0x12) {
    const std::array<std::int64_t, 4> products{
        x->lower * y->lower, x->lower * y->upper,
        x->upper * y->lower, x->upper * y->upper};
    const auto [lo, hi] = std::minmax_element(products.begin(), products.end());
    return bounded(*lo, *hi, integral);
  }
  if (opcode == 0x13 && (x->lower > 0 || x->upper < 0)) {
    std::int64_t lo = limit, hi = -limit;
    for (const auto numerator : {y->lower, y->upper})
      for (const auto denominator : {x->lower, x->upper}) {
        const auto q = numerator / denominator;
        const auto r = numerator % denominator;
        const bool negative = (numerator < 0) != (denominator < 0);
        lo = std::min(lo, q - (r != 0 && negative ? 1 : 0));
        hi = std::max(hi, q + (r != 0 && !negative ? 1 : 0));
      }
    // Integer endpoints are exactly representable within the admitted
    // eight-digit domain. Outward floor/ceil encloses decimal rounding too;
    // a fractional interval never becomes integral from its endpoints alone.
    const bool exact_integer = integral && y->lower == y->upper &&
        x->lower == x->upper && y->lower % x->lower == 0;
    return bounded(lo, hi, exact_integer);
  }
  return std::nullopt;
}

Quantum quantized(std::int64_t lo, std::int64_t hi, std::int64_t denominator) {
  if (denominator <= 0 || lo > hi)
    return std::nullopt;
  if (denominator == 1)
    return lo >= -limit && hi <= limit ? Quantum{QuantizedRange{lo, hi, 1}} : std::nullopt;
  if (lo == hi) {
    const auto common = std::gcd(lo < 0 ? -lo : lo, denominator);
    lo /= common;
    hi = lo;
    denominator /= common;
  }
  if (denominator > 100000000 || lo < -limit || hi > limit)
    return std::nullopt;
  auto rest = denominator;
  int twos = 0, fives = 0;
  while (rest % 2 == 0) { rest /= 2; ++twos; }
  while (rest % 5 == 0) { rest /= 5; ++fives; }
  if (rest != 1 || std::max(twos, fives) > 8)
    return std::nullopt;
  std::int64_t decimal = 1;
  for (int i = 0; i < std::max(twos, fives); ++i)
    decimal *= 10;
  const auto multiplier = decimal / denominator;
  if (std::max(-lo, hi) > limit / multiplier)
    return std::nullopt;
  return QuantizedRange{lo, hi, denominator};
}

Quantum quantized_range(const Range& range) {
  return range && range->integral ? quantized(range->lower, range->upper, 1)
                                 : std::nullopt;
}

Range quantized_enclosure(const QuantizedRange& q) {
  if (q.denominator == 1) return bounded(q.lower, q.upper, true);
  return bounded(q.lower / q.denominator - (q.lower % q.denominator < 0 ? 1 : 0),
                 q.upper / q.denominator + (q.upper % q.denominator > 0 ? 1 : 0),
                 q.denominator == 1);
}

Quantum join_quantized(const Quantum& a, const Quantum& b) {
  if (!a || !b)
    return std::nullopt;
  // All operands have already passed quantized(). Avoid another gcd and
  // decimal normalization at the many unchanged fixed-point joins.
  if (a == b) return a;
  if (a->denominator == b->denominator)
    return quantized(std::min(a->lower, b->lower), std::max(a->upper, b->upper), a->denominator);
  const auto common = std::gcd(a->denominator, b->denominator);
  const auto left_scale = b->denominator / common;
  const auto right_scale = a->denominator / common;
  return quantized(std::min(a->lower * left_scale, b->lower * right_scale),
                   std::max(a->upper * left_scale, b->upper * right_scale),
                   a->denominator * left_scale);
}

Quantum unary_quantized(int opcode, const Quantum& q) {
  if (!q)
    return std::nullopt;
  const auto [lo, hi, den] = *q;
  if (opcode == 0x0b)
    return quantized(-hi, -lo, den);
  if (opcode == 0x31)
    return quantized(lo >= 0 ? lo : hi <= 0 ? -hi : 0, std::max(-lo, hi), den);
  if (opcode == 0x32)
    return quantized(lo<0?-1:lo>0?1:0,hi<0?-1:hi>0?1:0,1);
  if (opcode == 0x34)
    return quantized(lo / den, hi / den, 1);
  if (opcode == 0x35) {
    if (lo / den == hi / den)
      return quantized(lo % den, hi % den, den);
    return quantized(lo < 0 ? -std::min(den - 1, -lo) : 0,
                     hi > 0 ? std::min(den - 1, hi) : 0, den);
  }
  if (opcode == 0x22)
    return quantized(lo <= 0 && hi >= 0 ? 0 : std::min(lo * lo, hi * hi),
                     std::max(lo * lo, hi * hi), den * den);
  if (opcode == 0x15 && den == 1 && lo >= -8 && hi <= 7) {
    // An integer exponent has an exact decimal power, including fractions.
    // A fractional exponent must NOT inherit its input's decimal lattice.
    // Bound the complete numerator domain before constructing either power.
    const auto scale = std::max<std::int64_t>(0, -lo);
    if (hi + scale <= 7)
      return quantized(decimal_power(lo + scale), decimal_power(hi + scale),
                       decimal_power(scale));
  }
  return std::nullopt;
}

Quantum binary_quantized(int opcode, const Quantum& y, const Quantum& x) {
  if (!x || !y)
    return std::nullopt;
  if (opcode == 0x36)
    return join_quantized(x, y);
  if (opcode == 0x10 || opcode == 0x11) {
    const auto common = std::gcd(x->denominator, y->denominator);
    const auto xs = y->denominator / common, ys = x->denominator / common;
    return quantized(y->lower * ys + (opcode == 0x10 ? x->lower : -x->upper) * xs,
                     y->upper * ys + (opcode == 0x10 ? x->upper : -x->lower) * xs,
                     x->denominator * xs);
  }
  if (opcode == 0x12) {
    if (x->lower == x->upper || y->lower == y->upper) {
      const auto& scalar = x->lower == x->upper ? *x : *y;
      const auto& interval = x->lower == x->upper ? *y : *x;
      const auto denominator = scalar.denominator * interval.denominator;
      const auto common = std::gcd(scalar.lower < 0 ? -scalar.lower : scalar.lower,
                                   denominator);
      const auto factor = scalar.lower / common;
      return quantized(std::min(interval.lower * factor, interval.upper * factor),
                       std::max(interval.lower * factor, interval.upper * factor),
                       denominator / common);
    }
    const std::array<std::int64_t, 4> products{
        x->lower * y->lower, x->lower * y->upper,
        x->upper * y->lower, x->upper * y->upper};
    const auto [lo, hi] = std::minmax_element(products.begin(), products.end());
    return quantized(*lo, *hi, x->denominator * y->denominator);
  }
  if (opcode == 0x13 && x->lower == x->upper && x->lower != 0) {
    const auto denominator = y->denominator * (x->lower < 0 ? -x->lower : x->lower);
    const auto common = std::gcd(denominator, x->denominator);
    const auto factor = (x->lower < 0 ? -1 : 1) * (x->denominator / common);
    return quantized(std::min(y->lower * factor, y->upper * factor),
                     std::max(y->lower * factor, y->upper * factor),
                     denominator / common);
  }
  return std::nullopt;
}

// A rounded enclosure is independent of the exact decimal lattice above.
using Enclosure = std::optional<OrdinaryDecimalEnclosure>;
constexpr auto enclosure_scale = OrdinaryDecimalEnclosure::scale;
constexpr auto enclosure_limit = limit * enclosure_scale;
Int128 enclosure_floor(Int128 n, Int128 d) { return n / d - (n % d < 0 ? 1 : 0); }
Int128 enclosure_ceil(Int128 n, Int128 d) { return n / d + (n % d > 0 ? 1 : 0); }
Enclosure enclosure(Int128 lo, Int128 hi) {
  if (lo > hi || lo < -enclosure_limit || hi > enclosure_limit) return {};
  return OrdinaryDecimalEnclosure{static_cast<std::int64_t>(static_cast<long long>(lo)), static_cast<std::int64_t>(static_cast<long long>(hi))};
}
Enclosure range_enclosure(const Range& r) {
  return r ? enclosure(Int128(r->lower) * enclosure_scale,
                       Int128(r->upper) * enclosure_scale) : Enclosure{};
}
// The integer enclosure and the outward-rounded fixed-point enclosure are
// independent certificates about the same normal result. Roundoff padding
// must not reintroduce a sign or exponent excluded by the integer bound.
Enclosure meet_numeric_enclosures(const Range& r, const Enclosure& e) {
  if (!r || !e) return e;
  return enclosure(std::max<Int128>(Int128(r->lower) * enclosure_scale, e->lower),
                   std::min<Int128>(Int128(r->upper) * enclosure_scale, e->upper));
}
Enclosure quantum_enclosure(const Quantum& q) {
  return q ? enclosure(enclosure_floor(Int128(q->lower) * enclosure_scale, q->denominator),
                       enclosure_ceil(Int128(q->upper) * enclosure_scale, q->denominator)) : Enclosure{};
}
Enclosure join_enclosure(const Enclosure& a, const Enclosure& b) {
  return a && b ? enclosure(std::min(a->lower, b->lower), std::max(a->upper, b->upper)) : Enclosure{};
}
Range enclosure_range(const Enclosure& e) {
  return e ? bounded(static_cast<std::int64_t>(static_cast<long long>(enclosure_floor(e->lower, enclosure_scale))),
                     static_cast<std::int64_t>(static_cast<long long>(enclosure_ceil(e->upper, enclosure_scale))), false) : Range{};
}
Enclosure rounded_enclosure(Int128 lo, Int128 hi) {
  if (!enclosure(lo, hi)) return {};
  auto magnitude = std::max(lo < 0 ? -lo : lo, hi < 0 ? -hi : hi) / enclosure_scale + 1;
  std::int64_t ulp = 1;
  while (magnitude >= 100) { magnitude /= 10; ulp *= 10; }
  // Two outward ULPs also enclose the ROM's intermediate rounding. For
  // magnitudes below 10 the fixed-point unit deliberately overestimates it.
  return enclosure(lo - 2 * ulp, hi + 2 * ulp);
}
Enclosure unary_enclosure(int code, const Enclosure& x) {
  if (!x) return {};
  const auto lo = x->lower, hi = x->upper;
  if (code == 0x0b) return enclosure(-hi, -lo);
  if (code == 0x31) return enclosure(lo >= 0 ? lo : hi <= 0 ? -hi : 0, std::max(-lo, hi));
  if (code == 0x32) return enclosure(lo<0?-enclosure_scale:lo>0?enclosure_scale:0,
                                      hi<0?-enclosure_scale:hi>0?enclosure_scale:0);
  if (code == 0x34) return enclosure((lo / enclosure_scale) * enclosure_scale,
                                      (hi / enclosure_scale) * enclosure_scale);
  if (code == 0x35) {
    if (lo / enclosure_scale == hi / enclosure_scale)
      return enclosure(lo % enclosure_scale, hi % enclosure_scale);
    return enclosure(lo < 0 ? -enclosure_scale : 0, hi > 0 ? enclosure_scale : 0);
  }
  if (code == 0x22) {
    const Int128 a = Int128(lo) * lo, b = Int128(hi) * hi;
    return rounded_enclosure(enclosure_floor(lo <= 0 && hi >= 0 ? Int128(0) : std::min(a, b), enclosure_scale),
                             enclosure_ceil(std::max(a, b), enclosure_scale));
  }
  return {};
}
Enclosure binary_enclosure(int code, const Enclosure& y, const Enclosure& x) {
  if (!x || !y) return {};
  if (code == 0x36) return join_enclosure(x, y);
  if (code == 0x10) return rounded_enclosure(Int128(y->lower) + x->lower, Int128(y->upper) + x->upper);
  if (code == 0x11) return rounded_enclosure(Int128(y->lower) - x->upper, Int128(y->upper) - x->lower);
  if (code == 0x12) {
    const std::array<Int128, 4> products{Int128(x->lower) * y->lower, Int128(x->lower) * y->upper,
        Int128(x->upper) * y->lower, Int128(x->upper) * y->upper};
    const auto [lo, hi] = std::minmax_element(products.begin(), products.end());
    return rounded_enclosure(enclosure_floor(*lo, enclosure_scale), enclosure_ceil(*hi, enclosure_scale));
  }
  if (code == 0x13 && (x->lower > 0 || x->upper < 0)) {
    Int128 lo = enclosure_limit, hi = -enclosure_limit;
    for (const auto n : {y->lower, y->upper}) for (const auto d : {x->lower, x->upper}) {
      // Do not mutate n across denominator alternatives (especially negative divisors).
      const Int128 numerator = Int128(d < 0 ? -n : n) * enclosure_scale;
      const Int128 denominator = d < 0 ? -d : d;
      lo = std::min(lo, enclosure_floor(numerator, denominator));
      hi = std::max(hi, enclosure_ceil(numerator, denominator));
    }
    return rounded_enclosure(lo, hi);
  }
  return {};
}

Quantum quantized_literal(std::string_view text) {
  if (!bound_ordinary_decimal(text))
    return std::nullopt;
  std::size_t at = 0;
  const bool negative = text[0] == '-';
  if (negative || text[0] == '+') ++at;
  std::int64_t mantissa = 0;
  int scale = 0;
  bool point = false;
  for (; at < text.size() && text[at] != 'e' && text[at] != 'E'; ++at) {
    if (text[at] == '.') point = true;
    else {
      mantissa = mantissa * 10 + text[at] - '0';
      if (point) ++scale;
    }
  }
  if (at < text.size()) {
    ++at;
    const bool inverse = at < text.size() && text[at] == '-';
    if (at < text.size() && (text[at] == '-' || text[at] == '+')) ++at;
    int exponent = 0;
    for (; at < text.size(); ++at) exponent = exponent * 10 + text[at] - '0';
    scale += inverse ? exponent : -exponent;
  }
  if (mantissa == 0) return quantized(0, 0, 1);
  while (scale > 0 && mantissa % 10 == 0) { --scale; mantissa /= 10; }
  if (scale > 8) return std::nullopt;
  for (; scale < 0; ++scale) {
    if (mantissa > limit / 10) return std::nullopt;
    mantissa *= 10;
  }
  std::int64_t denominator = 1;
  for (int i = 0; i < scale; ++i) denominator *= 10;
  if (negative) mantissa = -mantissa;
  return quantized(mantissa, mantissa, denominator);
}


// A finite domain of possible digits in each payload tetrad. It is independent
// of numeric bounds: an unknown/raw operand may still be sanitized by K AND,
// and a bitwise result with hexadecimal digits is not an ordinary decimal.
// normalized_eight certifies the output format (positive 8.x, order zero),
// never inferred from a may-bit mask or an arbitrary value with the same bits.
struct MantissaShape {
  std::array<std::uint16_t, 7> digits{
      0xffffU, 0xffffU, 0xffffU, 0xffffU, 0xffffU, 0xffffU, 0xffffU};
  bool normalized_eight = false;
  bool operator==(const MantissaShape&) const = default;
};

MantissaShape ordinary_mantissa() {
  MantissaShape shape;
  shape.digits.fill(0x03ffU);
  return shape;
}

MantissaShape literal_mantissa(std::string_view text) {
  const auto range = bound_ordinary_decimal(text);
  if (!range)
    return {};
  std::string digits;
  for (const char c : text) {
    if (c == 'e' || c == 'E') break;
    if (c >= '0' && c <= '9') digits.push_back(c);
  }
  const auto first = digits.find_first_not_of('0');
  digits = first == std::string::npos ? "0" : digits.substr(first);
  digits.resize(8, '0');
  MantissaShape shape;
  for (std::size_t i = 0; i < shape.digits.size(); ++i)
    shape.digits[i] = static_cast<std::uint16_t>(1U << (digits[i + 1U] - '0'));
  shape.normalized_eight = range->lower == 8 && range->upper <= 9;
  return shape;
}

MantissaShape join_mantissa(const MantissaShape& a, const MantissaShape& b) {
  MantissaShape result;
  for (std::size_t i = 0; i < result.digits.size(); ++i)
    result.digits[i] = a.digits[i] | b.digits[i];
  result.normalized_eight = a.normalized_eight && b.normalized_eight;
  return result;
}

std::uint16_t bitwise_digit_set(int code, std::uint16_t y, std::uint16_t x) {
  std::uint16_t result = 0;
  for (unsigned a = 0; a < 16; ++a) {
    if ((y & (1U << a)) == 0) continue;
    for (unsigned b = 0; b < 16; ++b) {
      if ((x & (1U << b)) == 0) continue;
      const unsigned digit = code == 0x37 ? a & b : code == 0x38 ? a | b : a ^ b;
      result |= static_cast<std::uint16_t>(1U << digit);
    }
  }
  return result;
}

MantissaShape bitwise_mantissa(int code, const MantissaShape& y, const MantissaShape& x) {
  MantissaShape result;
  result.normalized_eight = true;
  for (std::size_t i = 0; i < result.digits.size(); ++i)
    result.digits[i] = bitwise_digit_set(code, y.digits[i], x.digits[i]);
  return result;
}

Quantum decimal_bitwise_enclosure(const MantissaShape& shape) {
  if (!shape.normalized_eight)
    return std::nullopt;
  std::int64_t lo = 8, hi = 8;
  for (const auto digits : shape.digits) {
    if (digits == 0 || (digits & 0xfc00U) != 0)
      return std::nullopt;
    int minimum = 0, maximum = 9;
    while ((digits & (1U << minimum)) == 0) ++minimum;
    while ((digits & (1U << maximum)) == 0) --maximum;
    lo = 10 * lo + minimum;
    hi = 10 * hi + maximum;
  }
  return quantized(lo, hi, 10000000);
}

struct Literal {
  std::size_t begin;
  OrdinaryNumericRange value;
  Quantum quantum;
  MantissaShape mantissa;
  bool canonical_small_integer = false;
};

} // namespace

Range bound_ordinary_decimal(std::string_view text) {
  if (text.empty())
    return std::nullopt;
  std::size_t at = 0;
  const bool negative = text[at] == '-';
  if (negative || text[at] == '+')
    ++at;
  std::int64_t mantissa = 0;
  int significant = 0, fractional = 0;
  bool point = false, digit = false;
  for (; at < text.size() && text[at] != 'e' && text[at] != 'E'; ++at) {
    const char c = text[at];
    if (c == '.' && !point) {
      point = true;
    } else if (c >= '0' && c <= '9') {
      digit = true;
      if (mantissa != 0 || c != '0') {
        if (++significant > 8)
          return std::nullopt;
      }
      mantissa = mantissa * 10 + c - '0';
      if (point && ++fractional > 107)
        return std::nullopt;
    } else {
      return std::nullopt;
    }
  }
  if (!digit || (negative && mantissa == 0))
    return std::nullopt;
  int exponent = 0;
  if (at < text.size()) {
    ++at;
    const bool inverse = at < text.size() && text[at] == '-';
    if (at < text.size() && (text[at] == '+' || text[at] == '-'))
      ++at;
    const auto begin = at;
    for (; at < text.size(); ++at) {
      const char c = text[at];
      if (c < '0' || c > '9' || exponent > 99)
        return std::nullopt;
      exponent = exponent * 10 + c - '0';
    }
    if (at == begin || exponent > 99)
      return std::nullopt;
    if (inverse)
      exponent = -exponent;
  }
  const int shift = exponent - fractional;
  const int order = significant - 1 + shift;
  if (mantissa != 0 && (order < -99 || order > 99))
    return std::nullopt;
  std::int64_t divisor = 1;
  if (shift >= 0) {
    for (int i = 0; i < shift; ++i) {
      if (mantissa > limit / 10)
        return std::nullopt;
      mantissa *= 10;
    }
  } else if (shift < -8) {
    if (mantissa == 0)
      return bounded(0, 0, true);
    return negative ? bounded(-1, 0, false) : bounded(0, 1, false);
  } else {
    for (int i = 0; i < -shift; ++i)
      divisor *= 10;
  }
  if (negative)
    mantissa = -mantissa;
  const auto truncated = mantissa / divisor;
  return bounded(truncated - (mantissa % divisor < 0 ? 1 : 0),
                 truncated + (mantissa % divisor > 0 ? 1 : 0),
                 mantissa % divisor == 0);
}

std::map<int, std::vector<std::string>> evaluate_exact_finite_setup_preload_values(
    const std::vector<PreloadReport>& preloads) {
  std::map<int, std::vector<std::string>> result;
  constexpr std::string_view names = "0123456789abcde";
  std::array<std::size_t, 15> preload_counts{};
  for (const auto& word : preloads) {
    if (word.register_name.size() != 1U)
      continue;
    const auto reg = names.find(word.register_name.front());
    if (reg != std::string_view::npos)
      ++preload_counts[reg];
  }
  std::map<std::string, std::pair<std::string, std::vector<int>>> input_targets;
  std::map<std::string, ExactSetupDecimal> literal_targets;
  for (const auto& word : preloads) {
    if (word.register_name.size() != 1U)
      continue;
    const auto reg = names.find(word.register_name.front());
    if (reg == std::string_view::npos || preload_counts[reg] != 1U)
      continue;
    if (!word.setup_input_values.empty()) {
      std::vector<std::string> values;
      values.reserve(word.setup_input_values.size());
      for (const int allowed : word.setup_input_values)
        values.push_back(std::to_string(allowed));
      result.emplace(static_cast<int>(reg), std::move(values));
      if (word.setup_target_name.has_value())
        input_targets.emplace(*word.setup_target_name,
                              std::pair{word.value, word.setup_input_values});
    } else if (!word.setup_expression && word.setup_target_name.has_value()) {
      if (const auto parsed = parse_exact_setup_decimal(word.value))
        literal_targets.emplace(*word.setup_target_name, *parsed);
    }
  }
  for (const auto& word : preloads) {
    if (!word.setup_expression || word.register_name.size() != 1U)
      continue;
    const auto reg = names.find(word.register_name.front());
    if (reg == std::string_view::npos || preload_counts[reg] != 1U ||
        result.contains(static_cast<int>(reg)))
      continue;
    try {
      const Expression expr = parse_expression(
          word.setup_expression_text.value_or(word.value), word.setup_source_line.value_or(0));
      std::set<std::string> ids;
      if (!collect_exact_setup_expr_identifiers(expr, ids) || ids.empty())
        continue;
      std::map<std::string, std::vector<int>> slots;
      bool valid = true;
      for (const std::string& id : ids) {
        if (literal_targets.contains(id))
          continue;
        const auto found = input_targets.find(id);
        if (found == input_targets.end() || found->second.second.empty()) {
          valid = false;
          break;
        }
        const auto [it, inserted] = slots.emplace(found->second.first, found->second.second);
        if (!inserted && it->second != found->second.second) {
          valid = false;
          break;
        }
      }
      if (!valid || slots.empty() || slots.size() > 2U)
        continue;
      std::size_t combinations = 1U;
      for (const auto& [slot_name, values] : slots) {
        (void)slot_name;
        combinations *= values.size();
        if (combinations > 16U) {
          valid = false;
          break;
        }
      }
      if (!valid)
        continue;
      std::vector<std::pair<std::string, std::vector<int>>> ordered_slots(
          slots.begin(), slots.end());
      std::map<std::string, int> slot_values;
      std::vector<std::string> evaluated_values;
      evaluated_values.reserve(combinations);
      const auto evaluate_combinations = [&](const auto& self, std::size_t slot_index) -> bool {
        if (slot_index == ordered_slots.size()) {
          std::map<std::string, ExactSetupDecimal> bindings = literal_targets;
          for (const std::string& id : ids) {
            if (bindings.contains(id))
              continue;
            const auto& [slot_name, unused_values] = input_targets.at(id);
            (void)unused_values;
            bindings.emplace(id, ExactSetupDecimal{slot_values.at(slot_name), 0});
          }
          const auto evaluated = eval_exact_setup_expression(expr, bindings);
          if (!evaluated)
            return false;
          evaluated_values.push_back(format_exact_setup_decimal(*evaluated));
          return true;
        }
        const auto& [slot_name, values] = ordered_slots.at(slot_index);
        for (const int allowed : values) {
          slot_values[slot_name] = allowed;
          if (!self(self, slot_index + 1U))
            return false;
        }
        return true;
      };
      if (evaluate_combinations(evaluate_combinations, 0U) && !evaluated_values.empty())
        result.emplace(static_cast<int>(reg), std::move(evaluated_values));
    } catch (const std::exception&) {
    }
  }
  return result;
}


std::vector<std::vector<PreloadReport>> finite_setup_proof_environments(
    const std::vector<PreloadReport>& preloads) {
  std::map<std::string, std::vector<int>> slots;
  std::set<std::string> homes;
  constexpr std::size_t maximum_startup_cases = 16;
  std::size_t count = 1;
  for (const auto& p : preloads) {
    if (!homes.insert(p.register_name).second) return {};
    if (p.setup_input_values.empty()) continue;
    if (p.setup_expression || !p.setup_target_name ||
        (p.value != "stack.X" && p.value != "stack.Y" && p.value != "stack.Z" &&
         p.value != "stack.T" && p.value != "stack.X2")) return {};
    auto values = p.setup_input_values;
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    const auto [at, added] = slots.emplace(p.value, values);
    if (!added && at->second != values) return {};
    if (added) {
      if (values.size() > maximum_startup_cases / count) return {};
      count *= values.size();
    }
  }
  if (slots.empty()) return {};
  std::vector<std::vector<PreloadReport>> result;
  for (std::size_t index = 0; index < count; ++index) {
    auto row = preloads;
    auto ordinal = index;
    for (const auto& [slot, values] : slots) {
      const int value = values[ordinal % values.size()];
      ordinal /= values.size();
      for (auto& p : row)
        if (!p.setup_input_values.empty() && p.value == slot) p.setup_input_values = {value};
    }
    const auto exact = evaluate_exact_finite_setup_preload_values(row);
    for (auto& p : row) {
      if (p.register_name.size() != 1) continue;
      const auto reg = std::string_view("0123456789abcde").find(p.register_name.front());
      if (reg == std::string_view::npos) continue;
      const auto it = exact.find(static_cast<int>(reg));
      if (it == exact.end() || it->second.size() != 1) continue;
      p.value = it->second.front();
      p.setup_expression = false;
      p.setup_expression_text.reset(); p.setup_target_name.reset();
      p.setup_input_values.clear(); p.transposed_setup_home.reset();
    }
    result.push_back(std::move(row));
  }
  return result;
}

namespace {
struct GuardedRecallRanges {
  // Exact execution-state definitions, not a union across unrelated callers.
  // An empty vector proves this read context has no feasible reaching value.
  std::map<std::size_t, std::vector<std::size_t>> definitions;
  std::vector<bool> reachable;
  std::size_t work = 0;
};

GuardedRecallRanges guarded_recall_ranges(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::set<std::size_t>& reads, const std::vector<PreloadReport>* preloads,
    std::size_t maximum_work) {
  GuardedRecallRanges result;
  if (reads.empty() || !flow.proved ||
      std::none_of(items.begin(), items.end(), [](const auto& item) {
        return item.kind == MachineItemKind::Op && item.opcode == 0x36 && !item.raw;
      }))
    return result;
  // A known indirect write to another register is not an opaque whole-bank
  // clobber. Inspect exact effects on each backward path below; raw commands
  // still have no admissible guarded value contract.
  if (std::any_of(items.begin(), items.end(), [](const auto& item) { return item.raw; }))
    return result;
  const auto boundaries = prove_post_layout_input_boundaries(items, flow);
  if (!boundaries.proved)
    return result;
  const auto spend = [&] {
    if (result.work >= maximum_work)
      return false;
    ++result.work;
    return true;
  };
  const auto ops = raise_machine_to_ir(items);
  std::map<int, std::size_t> instruction_at;
  std::vector<passes::RegisterEffects> effects;
  int address = 0;
  for (std::size_t i = 0; i < ops.size(); ++i) {
    if (ops[i].kind != IrKind::Label)
      instruction_at.emplace(address, i);
    address += passes::cells_per_op(ops[i]);
    effects.push_back(passes::register_effects(ops[i]));
  }
  const auto count = flow.execution_states.size();
  std::vector<std::size_t> sites;
  std::vector<std::vector<std::size_t>> predecessors(count);
  std::vector<bool> main(count, false);
  for (const auto state : boundaries.main_states)
    main.at(state) = true;
  for (std::size_t state = 0; state < count; ++state) {
    const auto at = instruction_at.find(flow.execution_states[state].address);
    if (at == instruction_at.end() || !spend())
      return result;
    sites.push_back(at->second);
    for (const auto next : flow.execution_successors[state]) {
      if (next >= count)
        return result;
      predecessors[next].push_back(state);
    }
  }
  passes::LivenessOptions options;
  options.discover_toggle_projection_signs = preloads != nullptr;
  options.runtime_preloads = preloads;
  if (preloads) {
    for (const auto& preload : *preloads) {
      if (!preload.setup_input_values.empty())
        options.equal_entry_value_classes.emplace(preload.register_name,
                                                  "setup-input:" + preload.value);
      else if (!preload.setup_expression && !preload.setup_target_name &&
               !preload.setup_expression_text)
        options.equal_entry_value_classes.emplace(preload.register_name, "literal:" + preload.value);
    }
  }
  // A cut proves that the word present AFTER an instruction cannot reach any
  // real read before an overwrite. It may therefore close a backward reaching
  // query even when its unconstrained CFG path would otherwise meet Main.
  // This is not permission to erase a CFG edge or a hypothetical observation.
  std::set<std::string> mutable_reads;
  for (const auto use : reads) {
    const auto& op = ops.at(sites.at(use));
    if (op.kind != IrKind::Recall || op.meta.manual_interaction) continue;
    if (std::any_of(effects.begin(), effects.end(), [&](const auto& effect) {
          return effect.must_defs.contains(op.register_name);
        })) mutable_reads.insert(op.register_name);
  }
  std::vector<passes::GuardedOldWordQuery> cut_queries;
  for (std::size_t site = 0; site < ops.size() && cut_queries.size() < 128U; ++site) {
    if (ops[site].kind != IrKind::Store || ops[site].meta.raw) continue;
    for (const auto& name : mutable_reads) {
      if (cut_queries.size() == 128U) break;
      if (!effects[site].must_defs.contains(name)) cut_queries.push_back({site, name});
    }
  }
  passes::GuardedOldWordProof cuts;
  // The guarded solver accepts at most 64 demands per invocation. Keep its
  // contract and share one work budget across independent completed batches.
  for (std::size_t begin = 0; begin < cut_queries.size(); begin += 64U) {
    const auto end = std::min(cut_queries.size(), begin + 64U);
    const std::vector<passes::GuardedOldWordQuery> batch(
        cut_queries.begin() + static_cast<std::ptrdiff_t>(begin),
        cut_queries.begin() + static_cast<std::ptrdiff_t>(end));
    const auto completed = passes::analyze_dead_old_words(
        ops, flow, batch, options, maximum_work - result.work);
    result.work += completed.work;
    if (completed.exhausted || result.work >= maximum_work) return result;
    cuts.dead_words.insert(completed.dead_words.begin(), completed.dead_words.end());
  }
  std::map<std::size_t, std::vector<std::size_t>> candidates;
  std::set<std::size_t> cut_closed;
  std::set<passes::GuardedDefinitionUseQuery> queries;
  for (const auto use : reads) {
    const auto& op = ops.at(sites.at(use));
    if (op.kind != IrKind::Recall || op.meta.manual_interaction)
      continue;
    std::vector<std::size_t> pending{use};
    std::set<std::size_t> seen, definitions;
    bool complete = true, used_cut = false;
    while (!pending.empty() && complete) {
      const auto state = pending.back();
      pending.pop_back();
      if (!seen.insert(state).second)
        continue;
      if (!spend())
        return result;
      // Entry values are not static stores. They must not disappear just
      // because the queried register also has compiler-owned definitions.
      if (main[state] || predecessors[state].empty()) {
        complete = false;
        break;
      }
      for (const auto from : predecessors[state]) {
        if (cuts.dead_words.contains({sites[from], op.register_name})) {
          used_cut = true;
          continue;
        }
        const auto& effect = effects[sites[from]];
        if (ops[sites[from]].meta.raw || effect.may_define_any_register ||
            effect.may_defs.contains(op.register_name)) {
          complete = false;
          break;
        }
        if (effect.must_defs.contains(op.register_name))
          definitions.insert(from);
        else
          pending.push_back(from);
      }
    }
    if (!complete || (definitions.empty() && !used_cut))
      continue;
    auto proposed = queries;
    for (const auto definition : definitions)
      proposed.insert({sites[definition], sites[use], op.register_name});
    if (proposed.size() > 64U)
      continue;
    queries = std::move(proposed);
    candidates.emplace(use, std::vector<std::size_t>(definitions.begin(), definitions.end()));
    if (used_cut) cut_closed.insert(use);
  }
  const auto proof = passes::analyze_unreachable_definition_uses(
      ops, flow, {queries.begin(), queries.end()}, options, maximum_work - result.work);
  result.work += proof.work;
  if (proof.exhausted || (proof.excluded_uses.empty() && cut_closed.empty()))
    return result;
  for (const auto& [use, definitions] : candidates) {
    std::vector<std::size_t> kept;
    bool removed = cut_closed.contains(use), supported = true;
    for (const auto definition : definitions) {
      if (proof.excluded_uses.contains(
              {sites[definition], sites[use], ops[sites[use]].register_name})) {
        removed = true;
        continue;
      }
      // The numeric value of a direct store is its incoming X. Other strong
      // writes (FL, indirect mutation) retain their ordinary transfer rules.
      if (ops[sites[definition]].kind != IrKind::Store ||
          ops[sites[definition]].meta.manual_interaction) {
        supported = false;
        break;
      }
      kept.push_back(definition);
    }
    if (removed && supported)
      result.definitions.emplace(use, std::move(kept));
  }
  if (result.definitions.empty())
    return result;

  // Excluding one def/use edge does NOT remove a CFG alternative. A read
  // context is unreachable only if its COMPLETE reaching-definition set was
  // excluded, with no entry value or possible alias omitted above.
  std::vector<std::size_t> pending;
  result.reachable.assign(count, false);
  const auto blocked = [&](std::size_t state) {
    const auto found = result.definitions.find(state);
    return found != result.definitions.end() && found->second.empty();
  };
  for (std::size_t state = 0; state < count; ++state) {
    // Retain all contexts at an external command as an overapproximation.
    // No external root may be removed by a register-value proof.
    const bool external = std::any_of(flow.external_entries.begin(), flow.external_entries.end(),
        [&](const auto& entry) {
          return entry.entry.item_index == flow.execution_states[state].item_index;
        });
    if (!external)
      continue;
    if (blocked(state)) {
      result.definitions.clear();
      result.reachable.clear();
      return result;
    }
    result.reachable[state] = true;
    pending.push_back(state);
  }
  while (!pending.empty()) {
    const auto state = pending.back();
    pending.pop_back();
    if (!spend()) {
      result.definitions.clear();
      result.reachable.clear();
      return result;
    }
    for (const auto next : flow.execution_successors[state])
      if (!result.reachable[next] && !blocked(next)) {
        result.reachable[next] = true;
        pending.push_back(next);
      }
  }
  return result;
}
} // namespace

struct NumericProgressScreen {
  const detail::RejectProgressPrefix& reject;
  detail::ProgressReuse* reuse = nullptr;
  bool rejected = false;
  bool replayed = false;
};

// A progress-expanded proof exports only its original contexts. Aggregate
// the state rows directly instead of building maps for every private copy.
struct NumericProgressProjection {
  detail::ProgressStackRows stack;
  std::vector<std::optional<PostLayoutMemorySelectorFact>> selectors;
  const std::vector<std::size_t>& origins;
  NumericProgressScreen* screen = nullptr;

  NumericProgressProjection(std::size_t size, const std::vector<std::size_t>& original_states)
      : stack(size), selectors(size), origins(original_states) {}

  void add_stack(std::size_t state, const std::array<OrdinaryStackValue, 4>& slots) {
    auto& row = stack[origins[state]];
    if (!row) {
      row = slots;
      return;
    }
    for (std::size_t slot = 0; slot < slots.size(); ++slot) {
      auto& target = (*row)[slot];
      target.range = join(target.range, slots[slot].range);
      target.ordinary = target.ordinary && slots[slot].ordinary;
      target.enclosure = join_enclosure(target.enclosure, slots[slot].enclosure);
      target.excludes_pow10_faults &= slots[slot].excludes_pow10_faults;
    }
  }

  void add_selector(std::size_t state, const PostLayoutMemorySelectorFact& fact) {
    auto& row = selectors[origins[state]];
    if (!row) {
      row = fact;
      return;
    }
    row->range = join(row->range, fact.range);
    row->integer_selector_word = row->integer_selector_word && fact.integer_selector_word;
    row->normalized_or_payload = row->normalized_or_payload && fact.normalized_or_payload;
  }

  void publish(PostLayoutNumericRangeProof& result) const {
    for (std::size_t state = 0; state < stack.size(); ++state) {
      if (stack[state]) {
        result.stack_before_state.emplace_hint(result.stack_before_state.end(), state, *stack[state]);
        if ((*stack[state])[0].range)
          result.x_before_state.emplace_hint(result.x_before_state.end(), state, *(*stack[state])[0].range);
      }
      if (selectors[state])
        result.memory_selector_before_state.emplace_hint(
            result.memory_selector_before_state.end(), state, *selectors[state]);
    }
  }
};

namespace {

// Canonicalize command identities, but NOT execution states. In particular
// the same command under two caller stacks still has two rows. Keeping the
// row order also preserves worklist order and widening points.
struct ProgressReplay {
  detail::ProgressTransferKey key;
  std::vector<std::size_t> ordinal;
  std::vector<std::size_t> item;
  std::size_t initial_work = 0;
};

// At this point all control edges, entry effects, stable words and selector
// write-backs have been proved for THIS layout. An indirect control transfer
// can differ from its direct form on the selector lane. Only erase that
// distinction when every read of the lane has an independent word invariant.
int numeric_transfer_opcode(int op, const std::map<int, std::string>& invariants) {
  if (op < 0x70 || op > 0xee || !invariants.contains(op & 15)) return op;
  switch (op & 0xf0) {
    case 0x70: return 0x57;
    case 0x80: return 0x51;
    case 0x90: return 0x59;
    case 0xa0: return 0x53;
    case 0xc0: return 0x5c;
    case 0xe0: return 0x5e;
    default: return op; // indirect loads and stores are never transparent
  }
}

// The product can be stored by visit rather than by origin. Two successive
// copies of a state may be a whole loop body apart. Every successor must
// move by the same stride as the source, including labelled alternatives.
bool parallel_progress_edges(const AuthoritativePostLayoutControlFlow& flow,
                             std::size_t previous, std::size_t state) {
  const auto stride = state - previous;
  const auto& a = flow.execution_successors[previous];
  const auto& b = flow.execution_successors[state];
  const auto& x = flow.execution_edges[previous];
  const auto& y = flow.execution_edges[state];
  if (a.size() != b.size() || x.size() != y.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i] + stride != b[i]) return false;
  for (std::size_t i = 0; i < x.size(); ++i)
    if (x[i].target_state + stride != y[i].target_state || x[i].kind != y[i].kind) return false;
  return true;
}

std::optional<ProgressReplay> progress_replay_input(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<PreloadReport>& preloads, NumericRangeInputPolicy policy,
    const std::vector<std::size_t>& queries, const std::vector<std::size_t>& ranks,
    const NumericProgressProjection& projection, const std::vector<bool>& lift,
    const std::vector<bool>& recall_lift, const std::vector<bool>& main,
    const PostLayoutInputBoundaryProof& boundaries, const std::map<std::size_t, bool>& external,
    const StableRegisterValueFlow& stable, const std::map<int, std::string>& invariants,
    const std::vector<std::size_t>& literal_at, const std::map<std::size_t, int>& signs,
    const std::map<std::size_t, std::vector<std::string>>& toggles, std::size_t initial_work) {
  const auto count = flow.execution_states.size();
  if (flow.execution_edges.size() != count || projection.origins.size() != count ||
      projection.stack.size() > 2048U || items.size() > 512U) return std::nullopt;
  ProgressReplay lookup;
  lookup.initial_work = initial_work;
  lookup.ordinal.assign(items.size(), items.size());
  std::vector<bool> requested(items.size());
  for (const auto at : queries) if (at < items.size()) requested[at] = true;
  for (const auto& state : flow.execution_states) {
    const auto at = state.item_index;
    if (at >= items.size() || !requested[at] || items[at].kind != MachineItemKind::Op ||
        items[at].raw) return std::nullopt;
    if (lookup.ordinal[at] == items.size()) {
      lookup.ordinal[at] = lookup.item.size();
      lookup.item.push_back(at);
    }
  }
  auto& key = lookup.key;
  key.preloads = preloads;
  // An immutable high register used exclusively as a control selector
  // supplies no numerical operand. Its target and write-back were proved
  // for this layout; the edge list below records the target context. Do
  // not erase any potential data read, even an indirect one. In particular
  // this is not valid for an address that also supplies a coefficient.
  std::array<bool, 15> data{};
  for (const auto at : lookup.item) {
    const int opcode = items[at].opcode;
    if (opcode >= 0x60 && opcode < 0x6f) data[static_cast<std::size_t>(opcode & 15)] = true;
    if ((opcode & 0xf0) == 0xb0 || (opcode & 0xf0) == 0xd0) {
      if ((opcode & 15) == 15) return std::nullopt;
      data[static_cast<std::size_t>(opcode & 15)] = true;
      const auto aliases = flow.indirect_memory_targets.find(at);
      if (aliases == flow.indirect_memory_targets.end()) return std::nullopt;
      for (int reg : aliases->second) {
        if (reg < 0 || reg >= 15) return std::nullopt;
        data[static_cast<std::size_t>(reg)] = true;
      }
    }
  }
  const auto control_only = [&](int reg) {
    return reg >= 7 && reg < 15 && !data[static_cast<std::size_t>(reg)] &&
        invariants.contains(reg);
  };
  for (auto& preload : key.preloads) {
    if (preload.register_name.size() != 1U) continue;
    const int reg = register_index(preload.register_name);
    if (control_only(reg)) preload.value.clear();
  }
  key.put(flow.address_space_model);
  key.put(policy);
  key.put(projection.stack.size());
  key.put(stable.proved);
  key.put(invariants.size());
  for (const auto& [reg, value] : invariants) {
    key.put(reg);
    key.put(control_only(reg));
    if (!control_only(reg)) key.word(value);
  }
  key.put(lookup.item.size());
  std::vector<int> opcodes(items.size());
  for (const auto at : lookup.item) {
    const auto& op = items[at];
    opcodes[at] = numeric_transfer_opcode(op.opcode, invariants);
    key.put(opcodes[at]);
    key.put(external.contains(at));
    key.put(op.manual_interaction.has_value());
    if (op.manual_interaction) key.put(op.manual_interaction->kind);
    // Decimal runs are the only physical adjacency consulted after entry
    // and toggle analysis. Preserve their endpoints and each adjacent pair,
    // including the difference between adjacent and label-separated digits.
    key.put(literal_at[at] != items.size());
    const auto decimal = [](const MachineItem& cell) {
      return cell.kind == MachineItemKind::Op && !cell.raw && !cell.manual_interaction &&
          cell.opcode >= 0 && cell.opcode <= 0x0b;
    };
    if (at && decimal(op) && decimal(items[at - 1U])) {
      if (lookup.ordinal[at - 1U] == items.size()) return std::nullopt;
      key.put(lookup.ordinal[at - 1U] + 1U);
    } else key.put(0);
    const auto aliases = flow.indirect_memory_targets.find(at);
    key.put(aliases != flow.indirect_memory_targets.end());
    if (aliases != flow.indirect_memory_targets.end()) {
      key.put(aliases->second.size());
      for (const int reg : aliases->second) key.put(reg);
    }
    if (stable.proved) {
      const auto words = stable.before_item.find(at);
      key.put(words != stable.before_item.end());
      if (words != stable.before_item.end())
        for (std::size_t i = 0; i < words->second.size(); ++i)
          if (!control_only(7 + static_cast<int>(i))) key.optional_word(words->second[i]);
    }
  }
  // Keep the latest run for each original execution context, not just for
  // each opcode or command. Absolute starts and the stride/length directory
  // recover the exact interleaving; no solver row is reordered or merged.
  struct Run {
    std::size_t last;
    unsigned flags;
    std::size_t stride = 0;
    std::size_t length = 1;
  };
  constexpr std::size_t max_bytes = 256U * 1024U;
  std::vector<Run> runs;
  runs.reserve(projection.stack.size());
  std::vector<std::size_t> latest(projection.stack.size(), count);
  const auto same_annotation = [](const auto& facts, auto here, std::size_t previous) {
    if (facts.empty()) return true;
    const auto prior = facts.find(previous);
    if (prior == facts.end() || here == facts.end()) return prior == here;
    return prior->second == here->second;
  };
  for (std::size_t state = 0; state < count; ++state) {
    const auto& row = flow.execution_states[state];
    const auto at = row.item_index;
    const unsigned flags = (main[state] ? 1U : 0U) |
        (boundaries.input_boundary_states[state] ? 2U : 0U) |
        (lift[state] ? 4U : 0U) | (recall_lift[state] ? 8U : 0U) |
        (row.return_stack.empty() ? 16U : 0U);
    const auto sign = signs.find(state);
    const auto toggle = toggles.find(state);
    const auto origin = projection.origins[state];
    if (origin >= latest.size()) return std::nullopt;
    if (latest[origin] != count) {
      auto& run = runs[latest[origin]];
      const auto previous = run.last;
      const auto stride = state - previous;
      if ((!run.stride || run.stride == stride) && flags == run.flags &&
          at == flow.execution_states[previous].item_index &&
          ranks[state] == ranks[previous] + 1U &&
          same_annotation(signs, sign, previous) && same_annotation(toggles, toggle, previous) &&
          (!stable.proved || (stable.x_before_state[state] == stable.x_before_state[previous] &&
                              stable.x_after_state[state] == stable.x_after_state[previous])) &&
          parallel_progress_edges(flow, previous, state)) {
        run.last = state;
        run.stride = stride;
        ++run.length;
        continue;
      }
    }
    if (key.equations.size() > max_bytes) return std::nullopt;
    latest[origin] = runs.size();
    runs.push_back({state, flags});
    key.put(state);
    key.put(origin);
    key.put(lookup.ordinal[at]);
    key.put(ranks[state]);
    key.put(flags);
    if (stable.proved) {
      key.optional_word(stable.x_before_state[state]);
      key.optional_word(stable.x_after_state[state]);
    }
    key.put(sign != signs.end());
    if (sign != signs.end()) key.put(sign->second);
    key.put(toggle != toggles.end());
    if (toggle != toggles.end()) {
      key.put(toggle->second.size());
      for (const auto& word : toggle->second) key.word(word);
    }
    key.put(flow.execution_successors[state].size());
    for (const auto next : flow.execution_successors[state]) key.put(next);
    key.put(flow.execution_edges[state].size());
    for (const auto& edge : flow.execution_edges[state]) {
      key.put(edge.target_state);
      key.put(opcodes[at] != items[at].opcode && edge.kind == PostLayoutExecutionEdgeKind::IndirectTarget
                  ? PostLayoutExecutionEdgeKind::DirectTarget : edge.kind);
    }
  }
  for (const auto& run : runs) {
    key.put(run.stride);
    key.put(run.length);
    if (key.equations.size() > max_bytes) return std::nullopt;
  }
  // The number of records must remain readable from the end without
  // parsing records whose widths depend on that very count.
  const auto run_count = static_cast<std::uint64_t>(runs.size());
  key.equations.append(reinterpret_cast<const char*>(&run_count), sizeof(run_count));
  if (key.equations.size() >= max_bytes) return std::nullopt;
  key.equations.push_back('C'); // complete transfer, never a screening snapshot
  return lookup;
}

} // namespace

// Keep the dense worklist's key order and fan-out, but don't construct a
// vector object for every possible (state, slot) pair. Most have no users
// or up to two; the few longer rows spill without changing visit order.
class NumericDependents {
 public:
  explicit NumericDependents(std::size_t count) : rows_(count) {}

  void insert(std::size_t key, std::uint32_t user) {
    auto& row = rows_[key];
    if (row.second == kSpill) {
      auto& list = spill_[row.first];
      const auto at = std::lower_bound(list.begin(), list.end(), user);
      if (at == list.end() || *at != user) list.insert(at, user);
      return;
    }
    if (row.first == user || row.second == user) return;
    if (row.first == kEmpty) {
      row.first = user;
    } else if (row.second == kEmpty) {
      row.second = user;
      if (row.first > row.second) std::swap(row.first, row.second);
    } else {
      std::array values{row.first, row.second, user};
      std::sort(values.begin(), values.end());
      const auto index = static_cast<std::uint32_t>(spill_.size());
      spill_.emplace_back(values.begin(), values.end());
      row = {index, kSpill};
    }
  }

  template<class Visit>
  void visit(std::size_t key, const Visit& callback) const {
    const auto& row = rows_[key];
    if (row.second == kSpill) {
      for (const auto user : spill_[row.first]) callback(user);
    } else if (row.first != kEmpty) {
      callback(row.first);
      if (row.second != kEmpty) callback(row.second);
    }
  }

 private:
  static constexpr std::uint32_t kEmpty = 0xffffffffU;
  static constexpr std::uint32_t kSpill = kEmpty - 1U;
  struct Row { std::uint32_t first = kEmpty, second = kEmpty; };
  std::vector<Row> rows_;
  std::vector<std::vector<std::uint32_t>> spill_;
};

// A demanded lane starts at bottom. A pure transfer to a fresh lane can
// share the producer's snapshot, never the producer's mutable location.
// Discovery, dependency edges and widening counters still belong to lanes.
template<class Fact>
class DenseNumericFacts {
 public:
  explicit DenseNumericFacts(std::size_t slots) : offsets_(slots, missing) {
    if (!slots) return;
    // Every non-bottom record always has an owner: only a fresh lane may
    // adopt an existing record, and only a shared record can be detached.
    // Thus at most slots + 1 records exist and reads survive discovery.
    values_.reserve(slots + 1U);
    owners_.reserve(slots + 1U);
    values_.emplace_back();
    owners_.push_back(0);
  }

  const Fact& demand(std::size_t lane, bool& inserted) {
    auto& offset = offsets_.at(lane);
    inserted = offset == missing;
    if (inserted) offset = 0;
    return values_[offset];
  }

  const Fact& at(std::size_t lane) const {
    return values_.at(offsets_.at(lane));
  }

  bool fresh(std::size_t lane) const { return offsets_[lane] == 0; }

  bool adopt(std::size_t fresh_lane, std::size_t source) {
    const auto offset = offsets_[source];
    if (!offset) return false;
    offsets_[fresh_lane] = offset;
    ++owners_[offset];
    return true;
  }

  void update(std::size_t lane, Fact value) {
    auto& offset = offsets_[lane];
    if (offset && owners_[offset] == 1U) {
      values_[offset] = std::move(value);
      return;
    }
    if (offset) --owners_[offset];
    offset = static_cast<std::uint32_t>(values_.size());
    values_.push_back(std::move(value));
    owners_.push_back(1);
  }

 private:
  static constexpr std::uint32_t missing = 0xffffffffU;
  std::vector<std::uint32_t> offsets_, owners_;
  std::vector<Fact> values_;
};

static PostLayoutNumericRangeProof prove_numeric_ranges_on_graph(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift,
    const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>* preloads,
    std::size_t maximum_work,
    NumericRangeInputPolicy input_policy,
    const std::vector<std::size_t>* analysis_order = nullptr,
    std::set<std::size_t>* widened_queries = nullptr,
    const GuardedRecallRanges* guarded = nullptr,
    std::set<std::size_t>* recalled_states = nullptr, bool complete_stack = false,
    const std::map<std::size_t, int>* imported_signs = nullptr,
    bool precise_memory_values = false,
    const std::map<std::size_t, std::vector<int>>* register_queries = nullptr,
    std::map<std::size_t, std::map<int, OrdinaryStackValue>>* register_results = nullptr,
    NumericProgressProjection* projection = nullptr, bool demand_sign_inputs = false) {
  PostLayoutNumericRangeProof result;
  const auto count = flow.execution_states.size();
  if (!flow.proved || automatic_entry_lift.size() != count ||
      flow.execution_successors.size() != count)
    return result;
  PostLayoutSuccessors predecessors(count);
  std::vector<detail::InlineProofRow<std::size_t, 2>> contexts(items.size());
  auto* screen = projection && complete_stack && !guarded && analysis_order &&
      analysis_order->size() == count ? projection->screen : nullptr;
  for (std::size_t i = 0; i < count; ++i) {
    if (guarded && !guarded->reachable.at(i))
      continue;
    if (flow.execution_states[i].item_index >= items.size()) return result;
    contexts[flow.execution_states[i].item_index].push_back(i);
    for (const auto next : flow.execution_successors[i]) {
      if (next >= count)
        return result;
      // Only a forward stratification has immutable prefixes. The
      // ordinary fixed point remains available for any other graph.
      if (screen && (*analysis_order)[next] < (*analysis_order)[i]) screen = nullptr;
      if (!guarded || guarded->reachable.at(next))
        predecessors[next].push_back(i);
    }
  }
  const auto admitted_entries = resolve_post_layout_external_entry_contexts(flow);
  if (!admitted_entries) return result;
  std::map<std::size_t, bool> external;
  for (const auto& entry : flow.external_entries) {
    const bool main = entry.kind == ExternalEntryKind::Main;
    const auto [found, inserted] = external.emplace(entry.entry.item_index, main);
    if (!inserted)
      found->second = found->second && main;
  }
  const bool transport = input_policy != NumericRangeInputPolicy::Forget;
  PostLayoutInputBoundaryProof boundaries;
  StableRegisterValueFlow stable;
  std::vector<bool> main_states(count, false);
  if (transport) {
    boundaries = prove_post_layout_input_boundaries(items, flow);
    if (!boundaries.proved)
      return result;
    for (const auto state : boundaries.main_states)
      main_states[state] = true;
    std::vector<PreloadReport> literals_only;
    if (preloads)
      for (const auto& preload : *preloads)
        if (!preload.setup_expression && !preload.setup_target_name)
          literals_only.push_back(preload);
    stable = analyze_stable_register_value_flow(items, literals_only, flow,
                                                flow.address_space_model);
  }
  // A read-only high-register preload is an inductive WORD invariant. Its
  // writeback certificate does not depend on where a symbolic callee will be
  // placed. The general stable-flow interpreter may correctly refuse that
  // provisional geometry; do not lose the independent memory-value fact.
  std::map<int, std::string> invariant_high_preloads;
  const bool complete_memory_effects = std::all_of(flow.execution_states.begin(), flow.execution_states.end(),
      [&](const auto& state) { return state.item_index < items.size() &&
          items[state.item_index].kind == MachineItemKind::Op && !items[state.item_index].raw; });
  if (precise_memory_values && transport && preloads && complete_memory_effects)
  for (const auto& preload : *preloads) {
    if (preload.register_name.size() != 1U || preload.setup_expression || preload.setup_target_name)
      continue;
    const int selected = register_index(preload.register_name);
    if (selected < 7 || selected >= 15 || !bound_ordinary_decimal(preload.value) ||
        std::count_if(preloads->begin(), preloads->end(), [&](const auto& other) {
          return other.register_name == preload.register_name; }) != 1) continue;
    bool preserved = true;
    for (std::size_t at = 0; at < items.size() && preserved; ++at) {
      const auto& op = items[at];
      if (op.kind != MachineItemKind::Op) continue;
      const int code = op.opcode, family = code & 0xf0, reg = code & 15;
      if (op.raw || (code != 0x50 && !transports_untouched_registers(code, flow.address_space_model)) || code == 0x40 + selected) {
        preserved = false; break;
      }
      if (family == 0xb0) {
        const auto aliases = flow.indirect_memory_targets.find(at);
        if (aliases == flow.indirect_memory_targets.end() ||
            std::find(aliases->second.begin(), aliases->second.end(), selected) != aliases->second.end()) {
          preserved = false; break;
        }
      }
      if (family >= 0x70 && family <= 0xe0 && reg == selected) {
        const auto kind = family == 0xb0 || family == 0xd0
            ? IndirectOperationKind::Memory : IndirectOperationKind::Flow;
        const auto decoded = evaluate_indirect_address(preload.register_name, preload.value,
                                                       kind, flow.address_space_model);
        if (!decoded || !indirect_writeback_preserves_literal_word(*decoded, preload.value)) preserved = false;
      }
    }
    if (preserved) invariant_high_preloads.emplace(selected, preload.value);
  }
  // A closed sign automaton is independent of the range fixed point. In
  // particular, stable indirect flow must not erase a proved fractional
  // coefficient. Import only numeric recall results, never canonical source
  // memory or selector-word shape. Keep this optional precision demand-driven.
  std::map<std::size_t,std::vector<std::string>> toggle_numeric_values;
  if(complete_stack && precise_memory_values && transport && preloads && complete_memory_effects) {
    std::set<int> carriers;
    for(std::size_t i=2;i<items.size();++i) {
      const auto& read=items[i-2U];const auto& neg=items[i-1U];const auto& store=items[i];
      if(read.kind==MachineItemKind::Op && neg.kind==MachineItemKind::Op &&
          store.kind==MachineItemKind::Op && !read.raw && !neg.raw && !store.raw &&
          read.opcode>=0x60 && read.opcode<=0x6e && neg.opcode==0x0b &&
          store.opcode==read.opcode-0x20)carriers.insert(read.opcode-0x60);
    }
    if(!carriers.empty()) {
      std::vector<std::size_t> queries;
      for(std::size_t state=0;state<count;++state) {
        const auto& item=items[flow.execution_states[state].item_index];
        if(item.kind==MachineItemKind::Op && item.opcode>=0x60 && item.opcode<=0x6e &&
            carriers.contains(item.opcode-0x60))queries.push_back(state);
      }
      const auto budget=std::min<std::size_t>(200000,maximum_work/8U);
      const auto proof=prove_post_layout_toggle_numeric_inputs(items,flow,queries,*preloads,budget);
      result.work+=proof.work;
      if(!proof.exhausted)toggle_numeric_values=proof.values;
    }
  }
  const auto command_item = [&](std::size_t at) {
    return at < items.size() && items[at].kind == MachineItemKind::Op &&
        !items[at].raw && (transport || !items[at].manual_interaction);
  };
  const auto ordinary_item = [&](std::size_t at) {
    return command_item(at) && !items[at].manual_interaction;
  };
  std::vector<std::size_t> literal_at(items.size(), items.size());
  std::vector<Literal> literals;
  for (std::size_t i = 0; i < items.size();) {
    if (!ordinary_item(i) || items[i].opcode < 0 || items[i].opcode > 9) {
      ++i;
      continue;
    }
    const auto begin = i;
    std::string value;
    bool point = false;
    while (ordinary_item(i)) {
      const int code = items[i].opcode;
      if (code >= 0 && code <= 9)
        value += static_cast<char>('0' + code);
      else if (code == 0x0a && !point) {
        point = true;
        value += '.';
      } else {
        break;
      }
      ++i;
    }
    if (ordinary_item(i) && items[i].opcode == 0x0b) {
      value.insert(value.begin(), '-');
      ++i;
    }
    if (const auto range = bound_ordinary_decimal(value)) {
      literal_at[i - 1U] = literals.size();
      literals.push_back(Literal{begin, *range, quantized_literal(value), literal_mantissa(value),
          value.size()==1U && value[0]>='1' && value[0]<='9'});
    }
  }
  // A direct recall certifies the next fresh literal's lift independently
  // of its numeric value. Direct BP chains preserve that certificate, but
  // raw/manual commands, other instructions and any external entry do not.
  // This is a grounded must proof over exact return contexts: every incoming
  // path must end in a recall, and a jump-only cycle cannot justify itself.
  std::vector<bool> recall_entry_lift(count, false), recall_possible(count, true);
  std::vector<std::size_t> recall_pending(count, 0);
  PostLayoutSuccessors recall_users(count);
  std::deque<std::size_t> recall_ready;
  const auto spend_recall_work = [&] {
    if (result.work >= maximum_work) {
      result.exhausted = true;
      return false;
    }
    ++result.work;
    return true;
  };
  for (std::size_t state = 0; state < count; ++state) {
    if (!spend_recall_work())
      return result;
    const auto at = flow.execution_states[state].item_index;
    if (external.contains(at) || predecessors[state].empty()) {
      recall_possible[state] = false;
      continue;
    }
    for (const auto previous : predecessors[state]) {
      if (!spend_recall_work())
        return result;
      const auto from = flow.execution_states[previous].item_index;
      if (ordinary_item(from) && items[from].opcode >= 0x60 && items[from].opcode <= 0x6e)
        continue;
      if (ordinary_item(from) && items[from].opcode == 0x51) {
        ++recall_pending[state];
        recall_users[previous].push_back(state);
      } else {
        recall_possible[state] = false;
      }
    }
    if (recall_possible[state] && recall_pending[state] == 0) {
      recall_entry_lift[state] = true;
      recall_ready.push_back(state);
    }
  }
  while (!recall_ready.empty()) {
    const auto state = recall_ready.front();
    recall_ready.pop_front();
    for (const auto user : recall_users[state]) {
      if (!spend_recall_work())
        return result;
      if (--recall_pending[user] == 0 && recall_possible[user]) {
        recall_entry_lift[user] = true;
        recall_ready.push_back(user);
      }
    }
  }

  using Key = std::pair<std::size_t, int>; // X,Y,Z,T, then R0..Re
  struct KeyHash {
    std::size_t operator()(const Key& key) const noexcept {
      return std::hash<std::size_t>{}(
          key.first * 32U + static_cast<std::size_t>(key.second));
    }
  };
  // Bottom (no grounded path yet) is distinct from unknown (a real path with
  // no ordinary-number certificate). Starting at bottom permits inductive
  // constants around loops without treating an ungrounded cycle as a fact.
  struct Fact {
    bool grounded = false;
    Range range;
    Quantum quantum;
    // Numeric equality alone does not certify indirect BCD write-back.
    bool integer_selector_word = false;
    MantissaShape mantissa{};
    bool canonical_small_integer = false;
    // The ROM-checked positive 8.<seven arbitrary BCD nibbles> K OR
    // result class. It is not an ordinary-decimal interval.
    bool normalized_or_payload = false;
    bool nonnegative_word = false;
    bool ordinary_value = false;
    Enclosure enclosure = std::nullopt;
    bool operator==(const Fact&) const = default;
  };
  const Fact unknown{true, std::nullopt, std::nullopt};
  const auto normalize_number = [precise_memory_values](Range& range, Quantum& quantum) {
    if (quantum && (precise_memory_values || !range || quantum->denominator == 1)) {
      const auto precise = quantized_enclosure(*quantum);
      if (range && precise)
        range = bounded(std::max(range->lower, precise->lower),
                        std::min(range->upper, precise->upper),
                        range->integral || precise->integral);
      else
        range = precise;
    }
    if (!range)
      quantum.reset();
    else if (!quantum)
      quantum = quantized_range(range);
  };
  const auto constant = [&](Range range, Quantum quantum = std::nullopt) {
    normalize_number(range, quantum);
    const bool integer_word = range && range->integral && range->lower >= 1;
    const auto mantissa = range ? ordinary_mantissa() : MantissaShape{};
    auto fact = Fact{true, std::move(range), std::move(quantum), integer_word, mantissa};
    fact.ordinary_value = fact.range.has_value();
    if (precise_memory_values) {
      fact.enclosure = quantum_enclosure(fact.quantum);
      if (!fact.enclosure) fact.enclosure = range_enclosure(fact.range);
    }
    return fact;
  };
  // Decoding a word is pure within this proof. Stable-register facts often
  // revisit the same literal at many product states; keep the exact word as
  // the key so distinct BCD representations are never conflated.
  std::map<std::string, Fact, std::less<>> decoded_literals;
  const auto decimal = [&](std::string_view text) {
    if (const auto found = decoded_literals.find(text); found != decoded_literals.end())
      return found->second;
    auto fact = constant(bound_ordinary_decimal(text), quantized_literal(text));
    fact.mantissa = literal_mantissa(text);
    if (normalized_finite_ordinary_word(std::string(text))) fact.ordinary_value = true;
    fact.nonnegative_word = fact.range && !text.starts_with("-");
    fact.canonical_small_integer = text.size()==1U && text[0]>='1' && text[0]<='9';
    if (fact.integer_selector_word) {
      const auto decoded = evaluate_indirect_address("0", text, IndirectOperationKind::Memory);
      const auto updated = decoded && decoded->result_value
          ? bound_ordinary_decimal(*decoded->result_value) : Range{};
      fact.integer_selector_word = updated && updated->integral &&
          updated->lower == fact.range->lower - 1 &&
          updated->upper == fact.range->upper - 1;
    }
    if (decoded_literals.size() < 4096U)
      decoded_literals.emplace(std::string(text), fact);
    return fact;
  };
  const auto merge = [&](const Fact& a, const Fact& b) {
    if (!a.grounded) return b;
    if (!b.grounded) return a;
    auto range = join(a.range, b.range);
    auto quantum = join_quantized(a.quantum, b.quantum);
    normalize_number(range, quantum);
    // Do not compute a new enclosure or mantissa just to overwrite it with
    // the must-join of the incoming word facts below.
    Fact joined{true, std::move(range), std::move(quantum)};
    joined.integer_selector_word = a.integer_selector_word && b.integer_selector_word;
    joined.canonical_small_integer = a.canonical_small_integer && b.canonical_small_integer;
    joined.normalized_or_payload = a.normalized_or_payload && b.normalized_or_payload;
    joined.nonnegative_word = a.nonnegative_word && b.nonnegative_word;
    joined.ordinary_value = a.ordinary_value && b.ordinary_value;
    joined.mantissa = join_mantissa(a.mantissa, b.mantissa);
    joined.enclosure = join_enclosure(a.enclosure, b.enclosure);
    return joined;
  };
  const auto recalled_word = [](Fact fact) {
    // Direct/indirect recall normalizes every ordinary positive one-digit
    // integer, even an eight-digit counter word. Memory itself stays raw.
    fact.canonical_small_integer = fact.grounded && fact.range && fact.range->integral &&
        fact.range->lower>=1 && fact.range->upper<=9;
    return fact;
  };
  // Stable words can be requested at every visit to a fact, not merely once
  // per command. Lazily remember pointers to their immutable exact decode.
  // std::map keeps those values stable even as other words are added.
  std::vector<const Fact*> stable_before_x, stable_after_x;
  std::vector<std::array<const Fact*, 8>> stable_before_registers;
  std::array<std::optional<Fact>, 8> invariant_register_facts;
  std::array<const PreloadReport*, 16> initial_words{};
  std::map<std::size_t, Fact> checked_input_facts;
  if (stable.proved) {
    stable_before_x.resize(count);
    stable_after_x.resize(count);
    stable_before_registers.resize(items.size());
  }
  if (preloads) {
    constexpr std::string_view names = "0123456789abcde";
    const auto exact_setup_values = evaluate_exact_finite_setup_preload_values(*preloads);
    for (const auto& word : *preloads) {
      if (word.register_name.size() != 1U)
        continue;
      const auto reg = names.find(word.register_name.front());
      if (reg == std::string_view::npos)
        continue;
      if (const auto found = exact_setup_values.find(static_cast<int>(reg));
          found != exact_setup_values.end()) {
        Fact domain;
        for (const std::string& allowed : found->second)
          domain = merge(domain, decimal(allowed));
        if (domain.grounded) {
          checked_input_facts.emplace(reg, std::move(domain));
          initial_words[reg] = &word;
        }
      } else if (!word.setup_expression && !word.setup_target_name) {
        initial_words[reg] = &word;
      }
    }
  }
  const auto stable_numeric_fact = [&](const std::string& word, const Fact*& cached) {
    if (cached) return *cached;
    auto fact = decimal(word);
    // The existing bounded decoder deliberately stops retaining new words at
    // its cap. Those inputs still work; they are just not pointer-cached.
    if (const auto found = decoded_literals.find(word); found != decoded_literals.end())
      cached = &found->second;
    return fact;
  };
  const auto is_top = [&](const Fact& fact) {
    return fact.grounded && !fact.range && !fact.normalized_or_payload && !fact.nonnegative_word &&
        !fact.ordinary_value &&
        fact.mantissa == unknown.mantissa;
  };
  const auto bitwise = [&](int code, const Fact& y, const Fact& x) {
    if (!y.grounded || !x.grounded) return Fact{};
    const auto shape = bitwise_mantissa(code, y.mantissa, x.mantissa);
    auto fact = constant(std::nullopt, decimal_bitwise_enclosure(shape));
    fact.mantissa = shape;
    fact.normalized_or_payload = code==0x38;
    return fact;
  };
  std::vector<Fact> literal_facts;
  literal_facts.reserve(literals.size());
  for (const auto& literal : literals) {
    auto fact = constant(Range{literal.value}, literal.quantum);
    fact.mantissa = literal.mantissa;
    fact.canonical_small_integer = literal.canonical_small_integer;
    fact.nonnegative_word = literal.value.lower >= 0;
    literal_facts.push_back(std::move(fact));
  }
  std::vector<std::optional<std::span<const int>>> declared_memory_targets(items.size());
  for (const auto& [item, aliases] : flow.indirect_memory_targets)
    if (item < items.size()) declared_memory_targets[item] = aliases;
  struct LiteralEntry {
    bool checked = false;
    bool entered = false;
    std::optional<std::size_t> start;
  };
  std::vector<LiteralEntry> literal_entries(count);
  std::optional<std::map<std::size_t,int>> packed_signs;
  const auto packed_sign = [&](std::size_t state) -> std::optional<int> {
    if (imported_signs) {
      const auto found = imported_signs->find(state);
      return found == imported_signs->end() ? std::nullopt : std::optional<int>{found->second};
    }
    if(!packed_signs) {
      std::vector<std::size_t> queries;
      for(std::size_t q=0;q<flow.execution_states.size();++q)
        if (const auto& command = items[flow.execution_states[q].item_index];
            command.kind == MachineItemKind::Op && !command.raw && command.opcode == 0x32 &&
            (demand_sign_inputs || std::find(command.roles.begin(), command.roles.end(),
                kUnitProjectionDemandRole) != command.roles.end()))
          queries.push_back(q);
      auto proof=prove_post_layout_packed_sign_inputs(items,flow,automatic_entry_lift,queries,preloads,
          maximum_work-std::min(maximum_work,result.work));
      result.work+=proof.work; result.exhausted=result.exhausted || proof.exhausted;
      packed_signs=std::move(proof.signs);
    }
    if(const auto at=packed_signs->find(state);at!=packed_signs->end()) return at->second;
    return std::nullopt;
  };
  // Many scalar queries (in particular, a set of stores) pull in the same
  // register and stack dependencies as a full-stack proof. Use the same
  // ordered dense edges on small graphs, including scalar transports
  // through short programs. Large products retain their lazy storage.
  const bool broad = complete_stack && requested_items.size() >= items.size() / 2U;
  const bool many_sites = count <= 2048U && requested_items.size() >= 4U &&
      requested_items.size() >= items.size() / 8U;
  const bool dense = !force_sparse_numeric_for_testing && count <= 20000U &&
      (broad || many_sites || (transport && !register_queries && count <= 1024U));
  // Four stack lanes, R0..Re and (expanded profiles only) direct Rf.
  const std::size_t stride = flow.address_space_model == AddressSpaceModel::Mk61SMiniExpanded
                                 ? 20U : 19U;
  const std::size_t dense_slots = dense ? count * stride : 0U;
  const bool ordered_dense = dense && analysis_order != nullptr;
  std::optional<ProgressReplay> replay;
  if (ordered_dense && screen && screen->reuse && projection && preloads && transport &&
      precise_memory_values && imported_signs && !register_queries && !widened_queries &&
      !recalled_states && !register_results) {
    replay = progress_replay_input(items, flow, *preloads, input_policy, requested_items,
        *analysis_order, *projection, automatic_entry_lift, recall_entry_lift, main_states,
        boundaries, external, stable, invariant_high_preloads, literal_at, *imported_signs,
        toggle_numeric_values, result.work);
    if (replay) {
      const auto hit = screen->reuse->find(replay->key);
      if (hit && result.work <= maximum_work && hit->work <= maximum_work - result.work) {
        // This layout paid for its own entry, sign and toggle proofs. Charge
        // the cached fixed point as well, just as on a fresh traversal.
        result.work += hit->work;
        projection->stack = hit->stack;
        projection->selectors = hit->selectors;
        for (const auto& [slot, range] : hit->ranges)
          result.x_before.emplace(replay->item.at(slot), range);
        screen->replayed = true;
        return result;
      }
      // Keep counterexamples disjoint from completed proofs. A different
      // consumer may accept these very same rows. Only its own rejection
      // can short-circuit this run; on acceptance solve from scratch.
      replay->key.equations.back() = 'P';
      const auto prefix = screen->reuse->find(replay->key);
      replay->key.equations.back() = 'C';
      if (prefix && result.work <= maximum_work && prefix->work <= maximum_work - result.work &&
          screen->reject(prefix->stack)) {
        screen->rejected = true;
        return {.work = result.work + prefix->work};
      }
    }
  }
  detail::DenseOrderedWorklist dense_work(ordered_dense ? dense_slots : 0U);
  std::vector<std::size_t> state_by_rank, rank_by_state;
  if (ordered_dense) {
    state_by_rank.resize(count);
    std::iota(state_by_rank.begin(), state_by_rank.end(), std::size_t{0});
    const auto max_at = std::max_element(analysis_order->begin(), analysis_order->end());
    const auto maximum_rank = max_at == analysis_order->end() ? count : *max_at;
    if (maximum_rank < count && analysis_order->size() == count) {
      // The progress product uses a small bounded visit rank. A stable
      // counting pass preserves exactly the original (rank, state) order.
      std::vector<std::size_t> next(maximum_rank + 1U, 0U);
      for (const auto rank : *analysis_order) ++next[rank];
      std::exclusive_scan(next.begin(), next.end(), next.begin(), std::size_t{0});
      for (std::size_t state = 0; state < count; ++state)
        state_by_rank[next[(*analysis_order)[state]]++] = state;
    } else {
      std::sort(state_by_rank.begin(), state_by_rank.end(), [&](auto left, auto right) {
        return std::pair{analysis_order->at(left), left} <
            std::pair{analysis_order->at(right), right};
      });
    }
    rank_by_state.resize(count);
    for (std::size_t rank = 0; rank < count; ++rank)
      rank_by_state[state_by_rank[rank]] = rank;
  }
  DenseNumericFacts<Fact> dense_facts(dense_slots);
  std::vector<bool> dense_queued(ordered_dense ? 0U : dense_slots, false);
  NumericDependents dense_dependents(dense_slots);
  std::vector<std::size_t> dense_changes(dense_slots, 0U);
  std::unordered_map<Key, Fact, KeyHash> cache;
  std::vector<bool> canonical_memory_loads(count, false);
  std::unordered_map<Key, std::set<Key>, KeyHash> dependents;
  std::unordered_map<Key, std::size_t, KeyHash> changes;
  std::set<Key> widened;
  std::unordered_set<Key, KeyHash> queued;
  std::deque<Key> work;
  std::set<std::pair<std::size_t, Key>> ordered_work;
  std::optional<Key> evaluating;
  const auto dense_index = [stride](const Key& key) {
    return key.first * stride + static_cast<std::size_t>(key.second);
  };
  const auto cached_value = [&](const Key& key) -> const Fact& {
    return dense ? dense_facts.at(dense_index(key)) : cache.at(key);
  };
  const auto change_counter = [&](const Key& key) -> std::size_t& {
    return dense ? dense_changes.at(dense_index(key)) : changes[key];
  };
  const auto visit_dependents = [&](const Key& key, const auto& visit) {
    if (dense) {
      dense_dependents.visit(dense_index(key), [&](std::uint32_t user) {
        visit(Key{user / stride, static_cast<int>(user % stride)});
      });
    } else if (const auto found = dependents.find(key); found != dependents.end()) {
      for (const auto& user : found->second) visit(user);
    }
  };
  const auto enqueue = [&](const Key& key) {
    if (ordered_dense) {
      const auto rank = rank_by_state[key.first];
      dense_work.insert(rank * stride + static_cast<std::size_t>(key.second));
      return;
    }
    bool inserted = false;
    if (dense) {
      const auto index = dense_index(key);
      if (!dense_queued.at(index)) { dense_queued[index] = true; inserted = true; }
    } else {
      inserted = queued.insert(key).second;
    }
    if (inserted) {
      if (analysis_order) ordered_work.emplace(analysis_order->at(key.first), key);
      else work.push_back(key);
    }
  };
  const auto before = [&](std::size_t state, int slot) -> const Fact& {
    const Key key{state, slot};
    const Fact* value = nullptr;
    bool inserted = false;
    if (dense) {
      value = &dense_facts.demand(dense_index(key), inserted);
    } else {
      auto found = cache.try_emplace(key);
      value = &found.first->second;
      inserted = found.second;
    }
    if (inserted)
      enqueue(key);
    if (evaluating) {
      if (dense) dense_dependents.insert(dense_index(key),
          static_cast<std::uint32_t>(dense_index(*evaluating)));
      else dependents[key].insert(*evaluating);
    }
    return *value;
  };
  // Fixed model and register bank for this interpreter. Cache only exact
  // small integer words; raw words and the authoritative alias check are
  // not part of this lookup. All other operands use the original decoder.
  constexpr std::int8_t not_decoded = -2, no_memory_target = -1;
  std::array<std::array<std::int8_t, 100>, 15> small_selector_targets;
  for (auto& row : small_selector_targets) row.fill(not_decoded);
  const auto integer_memory_target = [&](int reg, std::int64_t number) -> std::optional<int> {
    const auto decode = [&]() -> std::optional<int> {
      const auto word = evaluate_indirect_address(std::string(1, "0123456789abcde"[reg]),
          std::to_string(number), IndirectOperationKind::Memory, flow.address_space_model);
      return word ? word->memory_target : std::nullopt;
    };
    if (number < 0 || number >= 100) return decode();
    auto& target = small_selector_targets[static_cast<std::size_t>(reg)][static_cast<std::size_t>(number)];
    if (target == not_decoded) {
      const auto decoded = decode();
      target = decoded ? static_cast<std::int8_t>(*decoded) : no_memory_target;
    }
    return target == no_memory_target ? std::nullopt : std::optional<int>{target};
  };
  const auto after = [&](std::size_t state, int slot, std::size_t successor) -> Fact {
    const auto at = flow.execution_states[state].item_index;
    if (!command_item(at))
      return unknown;
    const int code = items[at].opcode;
    const int family = code & 0xf0, reg = code & 15;
    const auto input = [&](int index) -> const Fact& { return before(state, index); };
    std::optional<std::span<const int>> memory_targets;
    int proved_memory_target = 0;
    if ((family == 0xb0 || family == 0xd0) && reg < 15)
      memory_targets = declared_memory_targets[at];
    if (precise_memory_values && (family == 0xb0 || family == 0xd0) && reg < 15) {
      const auto& counter = input(4 + reg);
      if (!counter.grounded) return {};
      std::optional<int> selected;
      if (reg < 4 && counter.normalized_or_payload) selected = 7;
      else if (counter.integer_selector_word && counter.range && counter.range->integral &&
               counter.range->lower == counter.range->upper)
        selected = integer_memory_target(reg, counter.range->lower);
      if (selected) {
        if (!memory_targets || std::find(memory_targets->begin(), memory_targets->end(), *selected) == memory_targets->end())
          return unknown;
        proved_memory_target = *selected;
        memory_targets = std::span<const int>(&proved_memory_target, 1);
      }
    }
    if (code == 0x50 || code == 0x29)
      return transport && slot >= 4 ? input(slot) : unknown;
    if (((code == 0x4f || code == 0x6f) &&
         flow.address_space_model != AddressSpaceModel::Mk61SMiniExpanded) ||
        (family >= 0x70 && family <= 0xe0 && reg == 15))
      return unknown;
    std::optional<Fact> recalled_memory;
    if(family==0x60 && slot==0){
      if(recalled_states)recalled_states->insert(state);
      if(reg < 15 && guarded && guarded->definitions.contains(state)){
        Fact selected;
        for(const auto definition:guarded->definitions.at(state))
          selected=merge(selected,before(definition,0));
        recalled_memory=std::move(selected);
      }else recalled_memory=input(4+reg);
      // Record the converged raw source fact separately. The normalized X
      // result below is not evidence that memory already had that shape.
      canonical_memory_loads[state]=recalled_memory->grounded &&
          recalled_memory->canonical_small_integer;
    }
    if(slot==0 && family==0x60) {
      const auto phase=toggle_numeric_values.find(state);
      if(phase!=toggle_numeric_values.end()) {
        Fact fact;for(const auto& word:phase->second)fact=merge(fact,recalled_word(decimal(word)));
        return fact;
      }
    }
    // Keep exact entry results on their incoming edge, before different
    // literal results meet at one successor and lose exact-word equality.
    if (stable.proved && slot == 0 && stable.x_after_state.at(state)) {
      auto fact=stable_numeric_fact(*stable.x_after_state[state], stable_after_x[state]);
      if(code==0x38){fact.normalized_or_payload=true;fact.mantissa.normalized_eight=true;}
      return family==0x60 || family==0xd0 ? recalled_word(fact) : fact;
    }
    if (slot >= 4) {
      const int wanted = slot - 4;
      if (family == 0x40 && reg == wanted)
        return input(0);
      // Ordinary positive integer counters have an exact selector write-back.
      // Fractional, negative, raw, boundary and conditional cases stay unknown.
      if (family >= 0x70 && family <= 0xe0 && reg == wanted) {
        if ((family != 0xb0 && family != 0xd0) || reg > 6)
          return unknown;
        const auto& counter = input(slot);
        if (!counter.grounded)
          return {};
        Fact updated;
        if(reg<4 && counter.normalized_or_payload){
          // The same ROM class used by indirect-selector-seed-reuse: a
          // predecrementing memory selector truncates every OR payload
          // (including hexadecimal digits) and writes denormalized 7.
          updated=constant(bounded(7,7,true));
        }else{
          if (!counter.integer_selector_word || !counter.range || !counter.range->integral ||
              counter.range->lower < 1 || counter.range->upper >= limit)
            return unknown;
          const auto mutation = indirect_selector_mutation(reg);
          const int delta = mutation == IndirectSelectorMutation::PreDecrement ? -1 : 1;
          updated=constant(bounded(counter.range->lower + delta,
                                   counter.range->upper + delta, true));
        }
        if (family == 0xb0) {
          if (!memory_targets || memory_targets->empty()) return unknown;
          if (std::find(memory_targets->begin(), memory_targets->end(), reg) != memory_targets->end())
            return memory_targets->size() == 1U ? input(0) : merge(updated, input(0));
        }
        return updated;
      }
      constexpr std::array<int, 4> loops{0x5d, 0x5b, 0x58, 0x5a};
      if (wanted < 4 && code == loops[static_cast<std::size_t>(wanted)]) {
        const auto& counter = input(slot);
        if (!counter.grounded)
          return {};
        if (!counter.range || !counter.range->integral || counter.range->lower < 1 ||
            flow.execution_edges.size() != count)
          return unknown;
        // ROM fact: positive integer 1 falls through unchanged; n > 1
        // decrements and branches. Zero, negatives and fractions have
        // different BCD behavior and are deliberately outside this rule.
        Fact outgoing;
        bool labelled = false;
        for (const auto& edge : flow.execution_edges[state]) {
          if (edge.target_state != successor)
            continue;
          labelled = true;
          if (edge.kind == PostLayoutExecutionEdgeKind::DirectTarget) {
            if (counter.range->upper >= 2)
              outgoing = merge(outgoing, constant(bounded(
                  std::max<std::int64_t>(2, counter.range->lower) - 1,
                  counter.range->upper - 1, true)));
          } else if (edge.kind == PostLayoutExecutionEdgeKind::Fallthrough) {
            if (counter.range->lower <= 1)
              outgoing = merge(outgoing, constant(bounded(1, 1, true)));
          } else {
            return unknown;
          }
        }
        // Decrement writes an eight-digit denormalized counter word. A
        // numeric one-digit interval is not a canonical-word certificate.
        return labelled ? outgoing : unknown;
      }
      if (family == 0xb0) {
        if (!memory_targets || memory_targets->empty()) return unknown;
        if (std::find(memory_targets->begin(), memory_targets->end(), wanted) != memory_targets->end())
          return memory_targets->size() == 1U ? input(0) : merge(input(slot), input(0));
      }
      // Unknown/dark opcodes cannot carry register facts across themselves.
      if (transports_untouched_registers(code, flow.address_space_model))
        return input(slot);
      return unknown;
    }
    if (const auto index = literal_at[at]; index != items.size()) {
      auto& entry = literal_entries[state];
      if (!entry.checked) {
        entry.checked = true;
        const auto begin = literals[index].begin;
        auto start = state;
        bool valid = true;
        for (std::size_t i = at; i > begin; --i) {
          if (external.contains(i) || predecessors[start].size() != 1U) {
            valid = false;
            break;
          }
          start = predecessors[start].front();
          if (flow.execution_states[start].item_index != i - 1U) {
            valid = false;
            break;
          }
        }
        // Enter overwrites X without lifting Y/Z/T. The separate recall/lift
        // fact may cross BP chains but not an ungrounded cycle or input edge.
        const bool unsigned_integer_entry = at - begin < 8U &&
            std::all_of(items.begin() + static_cast<std::ptrdiff_t>(begin),
                        items.begin() + static_cast<std::ptrdiff_t>(at + 1U),
                [](const auto& item) {
                  return item.kind == MachineItemKind::Op && item.opcode >= 0 && item.opcode <= 9;
                });
        entry.entered = valid && unsigned_integer_entry && !predecessors[start].empty() &&
            std::all_of(predecessors[start].begin(), predecessors[start].end(),
                [&](std::size_t previous) {
                  const auto item = flow.execution_states[previous].item_index;
                  return ordinary_item(item) && items[item].opcode == 0x0e;
                });
        if (valid && (automatic_entry_lift[start] || recall_entry_lift[start] || entry.entered) &&
            !external.contains(begin))
          entry.start = start;
      }
      if (entry.start)
        return slot == 0 ? literal_facts[index] : before(*entry.start, entry.entered ? slot : slot - 1);
    }
    if (family == 0x60)
      return slot==0?recalled_word(*recalled_memory):input(slot-1);
    if (family == 0xd0) {
      if (slot != 0)
        return input(slot - 1);
      if (!memory_targets || memory_targets->empty()) return unknown;
      Fact range;
      for (const int target : *memory_targets) {
        if (target < 0 || target >= 15 || (reg <= 6 && target == reg))
          return unknown;
        const auto& value = input(4 + target);
        range = merge(range, value);
      }
      return recalled_word(range);
    }
    if (family == 0x40 || family == 0xb0 || code == 0x51 || code == 0x52 ||
        code == 0x53 || code == 0x54 || opcode_by_code(code).takes_address ||
        (family >= 0x70 && family <= 0xe0))
      return input(slot);
    if (code == 0x0d)
      return slot == 0 ? decimal("0") : input(slot);
    if (code == 0x0e || code == 0x0f)
      return slot == 0 ? (code == 0x0e ? input(0) : unknown) : input(slot - 1);
    if (code == 0x0b) {
      // Entry-mode sensitivity concerns X and its hidden buffer, not Y/Z/T.
      // A barrier is not a proof that every independent stack slot is lost.
      if (slot > 0)
        return input(slot);
      // Fresh signed literals were handled above. For a separate sign edit,
      // admit numeric negation only immediately after a proved direct recall.
      // In particular VP/exponent entry must not masquerade as unary minus.
      const bool recalled = !external.contains(at) &&
          !predecessors[state].empty() &&
          std::all_of(predecessors[state].begin(), predecessors[state].end(),
              [&](std::size_t previous) {
                const auto item = flow.execution_states[previous].item_index;
                return ordinary_item(item) &&
                    items[item].opcode >= 0x60 && items[item].opcode <= 0x6e;
              });
      const auto& x = input(0);
      if(!x.grounded)return Fact{};
      if(!recalled)return unknown;
      auto fact=constant(unary(code,x.range),unary_quantized(code,x.quantum));
      fact.ordinary_value=x.ordinary_value;
      return fact;
    }
    if (code == 0x14)
      return input(slot < 2 ? 1 - slot : slot);
    if (code == 0x25)
      return input((slot + 1) % 4);
    // Decimal entry with no complete fresh-literal proof is unknown.
    if (code <= 0x0c && code != 0x0b)
      return unknown;
    const auto effect = opcode_by_code(code).stack_effect;
    if (slot == 0) {
      if (effect == StackEffect::ConsumeYDrop || effect == StackEffect::ConsumeYKeep) {
        const auto& y = input(1);
        const auto& x = input(0);
        if (code >= 0x37 && code <= 0x39) return bitwise(code, y, x);
        if (!y.grounded || !x.grounded) return Fact{};
        auto fact = constant(binary(code, y.range, x.range), binary_quantized(code, y.quantum, x.quantum));
        if (precise_memory_values && !fact.quantum) if (auto tight = binary_enclosure(code, y.enclosure, x.enclosure)) {
          fact.enclosure = tight;
          if (const auto r = enclosure_range(tight))
            fact.range = fact.range ? bounded(std::max(r->lower, fact.range->lower),
                std::min(r->upper, fact.range->upper), fact.range->integral) : r;
        }
        // Positive-sign addition cannot acquire a negative sign from BCD
        // mantissa carries. This does not certify ordinary digits or order.
        fact.nonnegative_word = code == 0x10 && y.nonnegative_word && x.nonnegative_word;
        // Only the value on normal completion is ordinary. This is NOT a
        // totality certificate for a new arithmetic instruction.
        fact.ordinary_value = y.ordinary_value && x.ordinary_value &&
            ((code >= 0x10 && code <= 0x13) || code == 0x36);
        // Ordinary arithmetic normalizes its completed 1..9 result to the
        // same full word as a fresh digit. An interval without this producer
        // theorem, a raw operand or a numeric zero supplies no such fact.
        fact.canonical_small_integer = complete_stack && fact.ordinary_value && code >= 0x10 && code <= 0x13 &&
            fact.range && fact.range->integral && fact.range->lower >= 1 && fact.range->upper <= 9;
        return fact;
      }
      const auto& x = input(0);
      if (x.grounded && code == 0x32) {
        if (x.mantissa.normalized_eight) return decimal("1");
        if (const auto sign=packed_sign(state)) return decimal(std::to_string(*sign));
      }
      if (x.grounded && code == 0x34 && x.mantissa.normalized_eight)
        return decimal("8");
      if (code == 0x3a) {
        auto ones = unknown;
        ones.mantissa.digits.fill(0x8000U);
        return bitwise(0x39, ones, x);
      }
      if (!x.grounded) return Fact{};
      // The range describes paths that reach the successor. A known
      // fault has no such path. Speculative execution additionally needs
      // to prove totality over every value (bound_ordinary_unary).
      const bool fault = code == 0x15 && x.range && x.quantum &&
          x.quantum->lower == x.quantum->upper && may_fault_pow10(*x.range, x.quantum);
      auto fact = constant(fault ? Range{} : unary(code, x.range), unary_quantized(code, x.quantum));
      if (precise_memory_values && !fact.quantum) if (auto tight = unary_enclosure(code, x.enclosure)) {
        fact.enclosure = tight;
        if (const auto r = enclosure_range(tight))
          fact.range = fact.range ? bounded(std::max(r->lower, fact.range->lower),
              std::min(r->upper, fact.range->upper), fact.range->integral) : r;
      }
      // Squaring clears the sign independently of the mantissa. Unknown raw
      // values remain nonnumeric; only the sign-byte invariant is exported.
      fact.nonnegative_word = code == 0x22;
      // F 10^x returns an ordinary decimal on normal completion even
      // when no magnitude bound is available for the exponent.
      fact.ordinary_value = code == 0x15 ||
          (x.ordinary_value && (code == 0x31 || code == 0x32 ||
           code == 0x34 || code == 0x35 || code == 0x22));
      // Ordinary-value closure is independent of the requested stack slots.
      // In particular, widening a recurrence's magnitude does not make its
      // normal decimal result raw. A quantizer can recover a finite range;
      // an unproved/manual/raw operand still supplies no such certificate.
      if (x.ordinary_value && !fact.range && code == 0x35) {
        fact.range = bounded(-1, 1, false);
        if (precise_memory_values) fact.enclosure = range_enclosure(fact.range);
      }
      return fact;
    }
    if (effect == StackEffect::ConsumeYDrop || effect == StackEffect::Exposes)
      return input(std::min(slot + 1, 3));
    if (effect == StackEffect::ConsumeYKeep || effect == StackEffect::Preserves)
      return input(slot);
    if (effect == StackEffect::Shifts)
      return input(slot - 1);
    return unknown;
  };
  for (const auto item : requested_items)
    if (item < contexts.size())
      for (const auto state : contexts[item]) {
        for (int slot = 0; slot < (complete_stack ? 4 : 1); ++slot) (void)before(state, slot);
        if (register_queries) if (const auto query = register_queries->find(item); query != register_queries->end())
          for (int reg : query->second) (void)before(state, 4 + reg);
        const int code = items[item].opcode, family = code & 0xf0, reg = code & 15;
        if (complete_stack && precise_memory_values && (family == 0xb0 || family == 0xd0) && reg < 15)
          (void)before(state, 4 + reg);
      }
  const auto stack_at = [&](std::size_t state) {
    std::array<OrdinaryStackValue, 4> values;
    for (int slot = 0; slot < 4; ++slot) {
      const auto& value = cached_value(Key{state, slot});
      values[static_cast<std::size_t>(slot)] = {value.range,
          value.grounded && value.ordinary_value, value.enclosure,
          value.range && !may_fault_pow10(*value.range, value.quantum)};
    }
    return values;
  };
  // All requested lanes are seeded before the first pop. On crossing a
  // visit boundary their transitive predecessors have converged: later
  // register demands cannot feed back into those lanes. Sample at doubling
  // intervals, projecting each closed visit at most once. Never publish
  // these rows as a completed numeric proof.
  std::optional<NumericProgressProjection> prefix;
  std::vector<bool> selected;
  if (screen) {
    selected.resize(items.size());
    for (const auto at : requested_items)
      if (at < items.size()) selected[at] = true;
  }
  // A visit-expanded graph repeats the same register transport hundreds
  // of times. Compile pure copies once per opcode. Mixed memory effects,
  // literal entry, selector mutation and guarded recalls keep the full
  // interpreter. Discovery, ordering, work and widening still belong to
  // individual lanes. A shared snapshot must detach on the first write.
  using Transfer = std::array<std::int8_t, 20>;
  std::vector<Transfer> copies;
  if (dense && transport) {
    copies.resize(items.size());
    for (std::size_t at = 0; at < items.size(); ++at) {
      auto& table = copies[at];
      table.fill(-1);
      if (!command_item(at)) continue;
      const int code = items[at].opcode;
      const int family = code & 0xf0;
      if (family == 0xb0 || family == 0xd0 ||
          ((code == 0x4f || code == 0x6f) &&
           flow.address_space_model != AddressSpaceModel::Mk61SMiniExpanded) ||
          (family >= 0x70 && (code & 15) == 15) ||
          (code != 0x50 && !transports_untouched_registers(code, flow.address_space_model)))
        continue;
      constexpr std::array<int, 4> fl{0x5d, 0x5b, 0x58, 0x5a};
      for (std::size_t lane = 4; lane < stride; ++lane) {
        const auto reg = lane - 4U;
        if (family == 0x40 && reg == static_cast<std::size_t>(code & 15)) {
          table[lane] = 0;
          continue;
        }
        if ((family >= 0x70 && reg == static_cast<std::size_t>(code & 15)) ||
            (reg < fl.size() && code == fl[reg])) continue;
        table[lane] = static_cast<std::int8_t>(lane);
      }
      if (code == 0x50 || code == 0x29 || literal_at[at] != items.size()) continue;
      for (int lane = 0; lane < 4; ++lane) {
        int src = -1;
        if (family == 0x40 || (code >= 0x51 && code <= 0x5e) || family >= 0x70)
          src = lane;
        else if (code == 0x14) src = lane < 2 ? 1 - lane : lane;
        else if (code == 0x25) src = (lane + 1) % 4;
        else if (code == 0x0e || code == 0x0f || family == 0x60)
          src = lane || code != 0x0e ? lane - 1 : 0;
        else if (lane && (code == 0x0d || code == 0x0b)) src = lane;
        else if (lane && code > 0x0f) {
          const auto effect = opcode_by_code(code).stack_effect;
          if (effect == StackEffect::ConsumeYDrop || effect == StackEffect::Exposes)
            src = std::min(lane + 1, 3);
          if (effect == StackEffect::ConsumeYKeep || effect == StackEffect::Preserves) src = lane;
          if (effect == StackEffect::Shifts) src = lane - 1;
        }
        table[static_cast<std::size_t>(lane)] = static_cast<std::int8_t>(src);
      }
    }
  }
  // Cache a lane, not a fact offset: a write may detach the source
  // snapshot. The first demand still records its dependency even when
  // the source is bottom, so subsequent changes wake the consumer.
  constexpr auto no_source = std::numeric_limits<std::uint32_t>::max();
  std::vector<std::uint32_t> copy_sources(copies.empty() ? 0U : dense_slots, no_source);
  const auto adopt_copy = [&](const Key& target, std::size_t source, const Fact& incoming) {
    const auto lane = dense_index(target);
    if (!dense_facts.fresh(lane)) return false;
    if (precise_memory_values && incoming.enclosure && incoming.range &&
        meet_numeric_enclosures(incoming.range, incoming.enclosure) != incoming.enclosure)
      return false;
    if (dense_facts.adopt(lane, source)) visit_dependents(target, enqueue);
    return true;
  };
  std::size_t sampled = 0;
  std::size_t next_screen = 2;
  while (!work.empty() || !ordered_work.empty() || !dense_work.empty()) {
    if (result.work >= maximum_work) {
      result.exhausted = true;
      return result; // Nothing has been exported before convergence.
    }
    ++result.work;
    Key key;
    if (ordered_dense) {
      const auto rank = dense_work.pop_min();
      key = {state_by_rank[rank / stride], static_cast<int>(rank % stride)};
      if (screen && (*analysis_order)[key.first] >= next_screen) {
        const auto level = (*analysis_order)[key.first];
        next_screen = level * 2U;
        if (!prefix) prefix.emplace(projection->stack.size(), projection->origins);
        while (sampled < state_by_rank.size()) {
          const auto closed = state_by_rank[sampled];
          if ((*analysis_order)[closed] >= level) break;
          ++sampled;
          const auto item = flow.execution_states[closed].item_index;
          if (item < selected.size() && selected[item])
            prefix->add_stack(closed, stack_at(closed));
        }
        if (screen->reject(prefix->stack)) {
          if (replay) {
            replay->key.equations.back() = 'P';
            screen->reuse->publish(std::move(replay->key),
                detail::ProgressFixedPoint{result.work - replay->initial_work,
                                           std::move(prefix->stack), {}, {}});
          }
          screen->rejected = true;
          return {.work = result.work};
        }
      }
    } else {
      key = analysis_order ? ordered_work.begin()->second : work.front();
      if (analysis_order) ordered_work.erase(ordered_work.begin());
      else work.pop_front();
      if (dense) dense_queued.at(dense_index(key)) = false;
      else queued.erase(key);
    }
    const auto& previous = cached_value(key);
    if (is_top(previous))
      continue; // Only the entire reduced product at top is stable under joins.
    const auto [state, slot] = key;
    Fact value;
    const auto source = copy_sources.empty() ? no_source : copy_sources[dense_index(key)];
    if (source != no_source) {
      const auto& incoming = dense_facts.at(source);
      if (adopt_copy(key, source, incoming)) continue;
      value = incoming;
    } else {
      evaluating = key;
      const auto at = flow.execution_states[state].item_index;
      const bool is_main = transport ? main_states[state] : admitted_entries->main[state];
      const bool input_boundary = transport && boundaries.input_boundary_states[state];
      if (is_main || (!transport && admitted_entries->external[state]) || (input_boundary && slot < 4)) {
        value = unknown;
        if (input_boundary && slot == 0 &&
            input_policy == NumericRangeInputPolicy::ValidatedOrdinaryDecimalInput &&
            items[at].manual_interaction && items[at].manual_interaction->kind !=
                ManualInteractionAnchorKind::PromptStop) {
          value.ordinary_value = true;
          value.mantissa = ordinary_mantissa();
        }
        if (is_main && slot >= 4 &&
            flow.execution_states[state].return_stack.empty()) {
          const auto reg = static_cast<std::size_t>(slot - 4);
          if (const auto* preload = initial_words[reg]) {
            const auto checked = checked_input_facts.find(reg);
            value = checked != checked_input_facts.end() ? checked->second
                                                         : decimal(preload->value);
          }
        }
      }
      // Exact stable-register interpretation uses the machine's selector
      // write-back, not the apparent decimal text or setup-only data role.
      bool exact_stable = false;
      // Entry-buffer value and automatic stack lift are independent facts.
      // A fresh integer after clear/duplicate is known even with unproved lift.
      // Reuse the context-specific entry interpreter for X only, never Y/Z/T.
      if (stable.proved && slot == 0) {
        const auto& word = stable.x_before_state.at(state);
        if (word) {
          value = stable_numeric_fact(*word, stable_before_x[state]);
          exact_stable = true;
        }
      }
      // Rf has direct storage on the expanded machine, but is never a stable
      // selector. In particular it has no slot in the R7..Re word tables.
      if (slot >= 11 && slot < 19) {
        const auto reg = static_cast<std::size_t>(slot - 11);
        auto& invariant_fact = invariant_register_facts[reg];
        if (!invariant_fact) {
          if (const auto invariant = invariant_high_preloads.find(slot - 4);
              invariant != invariant_high_preloads.end()) {
            auto fact = decimal(invariant->second);
            // Numerically invariant does not mean canonical stored digits.
            fact.canonical_small_integer = false; fact.integer_selector_word = false;
            fact.mantissa = ordinary_mantissa(); fact.nonnegative_word = false;
            invariant_fact = fact;
          }
        }
        if (invariant_fact) {
          value = *invariant_fact;
          exact_stable = true;
        }
        if (stable.proved) {
          auto& cached = stable_before_registers[at][reg];
          if (cached) {
            value = *cached;
            exact_stable = true;
          } else if (const auto found = stable.before_item.find(at); found != stable.before_item.end()) {
            if (const auto& word = found->second[reg]) {
              value = stable_numeric_fact(*word, cached);
              exact_stable = true;
            }
          }
        }
      }
      if (!exact_stable && !(input_boundary && slot < 4 &&
          input_policy == NumericRangeInputPolicy::ValidatedOrdinaryDecimalInput)) {
        int copy_lane = -1;
        if (!copies.empty() && !value.grounded && predecessors[state].size() == 1U) {
          const auto predecessor = predecessors[state].front();
          if (slot || !stable.proved || !stable.x_after_state[predecessor])
            copy_lane = copies[flow.execution_states[predecessor].item_index]
                              [static_cast<std::size_t>(slot)];
        }
        if (copy_lane >= 0) {
          const auto predecessor = predecessors[state].front();
          const auto& incoming = before(predecessor, copy_lane);
          const auto lane = dense_index(Key{predecessor, copy_lane});
          copy_sources[dense_index(key)] = static_cast<std::uint32_t>(lane);
          evaluating.reset();
          if (adopt_copy(key, lane, incoming)) continue;
          value = incoming;
        } else {
          for (const auto predecessor : predecessors[state]) {
            value = merge(value, after(predecessor, slot, state));
            if (is_top(value)) break;
          }
        }
      }
      evaluating.reset();
    }
    if (precise_memory_values && value.enclosure && value.range)
      value.enclosure = meet_numeric_enclosures(value.range, value.enclosure);
    if (previous.grounded) {
      if (!value.grounded) continue;
      value = merge(previous, value);
    }
    if (value == previous) continue;
    // A growing recurrence must not enumerate every integer. Widen to unknown,
    // never to an assumed machine limit or an invented iteration bound.
    // Losing only the word-representation certificate is not range growth.
    if (previous.grounded && previous.range && value.range &&
        (previous.range != value.range || previous.quantum != value.quantum ||
         (precise_memory_values && previous.enclosure != value.enclosure)) && ++change_counter(key) > 8U) {
      value.range.reset();
      value.quantum.reset();
      value.enclosure.reset();
      value.integer_selector_word = false;
      value.canonical_small_integer = false;
      // The digit-set domain is finite. Keep its independently proved facts
      // when widening a growing numeric interval; it needs no loop bound.
      if (widened_queries) widened.insert(key);
    }
    if (dense) dense_facts.update(dense_index(key), std::move(value));
    else cache.at(key) = std::move(value);
    visit_dependents(key, enqueue);
  }
  if (widened_queries && !widened.empty()) {
    std::deque<Key> affected(widened.begin(), widened.end());
    while (!affected.empty()) {
      const auto key = affected.front(); affected.pop_front();
      visit_dependents(key, [&](const Key& user) {
        if (widened.insert(user).second) affected.push_back(user);
      });
    }
    for (const auto item : requested_items)
      if (item < contexts.size())
        for (const auto state : contexts[item])
          if (widened.contains(Key{state, 0})) widened_queries->insert(item);
  }
  if(!result.exhausted && guarded && guarded->reachable.size()==count)
    for(std::size_t state=0;state<count;++state)
      if(!guarded->reachable[state])result.unreachable_states.insert(state);
  if (!result.exhausted && !projection)
    for (std::size_t state = 0; state < count; ++state)
      if (canonical_memory_loads[state]) result.canonical_memory_load_states.insert(state);
  for (const auto item : requested_items) {
    if (item >= contexts.size() || contexts[item].empty()) continue;
    const auto& item_states = contexts[item];
    for (const auto state : item_states) {
      if (register_queries && register_results) if (const auto query = register_queries->find(item); query != register_queries->end())
        for (int reg : query->second) {
          const auto& value = cached_value(Key{state, 4 + reg});
          (*register_results)[state][reg] = {value.range, value.grounded && value.ordinary_value, value.enclosure,
              value.range && !may_fault_pow10(*value.range, value.quantum)};
        }
      if (complete_stack) {
        const int code = items[item].opcode, family = code & 0xf0, reg = code & 15;
        if (precise_memory_values && (family == 0xb0 || family == 0xd0) && reg < 15) {
          const auto& word = cached_value(Key{state, 4 + reg});
          const PostLayoutMemorySelectorFact fact{word.range,
              word.grounded && word.integer_selector_word, word.grounded && word.normalized_or_payload};
          if (projection) projection->add_selector(state, fact);
          else result.memory_selector_before_state[state] = fact;
        }
        auto values = stack_at(state);
        if (projection) projection->add_stack(state, values);
        else result.stack_before_state[state] = std::move(values);
      }
      if (projection) continue;
      const auto& fact = cached_value(Key{state,0});
      if (fact.grounded && fact.nonnegative_word)
        result.nonnegative_words_before_state.insert(state);
      if (fact.grounded && fact.range) {
        result.x_before_state.emplace(state,*fact.range);
        if(fact.canonical_small_integer)result.canonical_small_integer_states.insert(state);
      }
    }
    if (!projection && std::all_of(item_states.begin(), item_states.end(), [&](std::size_t state) {
          const auto& fact = cached_value(Key{state, 0});
          return fact.grounded && fact.nonnegative_word;
        })) result.nonnegative_words_before.insert(item);
    Range range;
    bool first = true;
    for (const auto state : item_states) {
      const auto& fact = cached_value(Key{state, 0});
      const auto value = fact.grounded ? fact.range : Range{};
      range = first ? value : join(range, value);
      first = false;
      if (!range)
        break;
    }
    if (range)
      result.x_before.emplace(item, *range);
    if (result.exhausted) {
      result.stack_before_state.clear();
      result.memory_selector_before_state.clear();
      result.x_before.clear();
      result.x_before_state.clear();
      result.canonical_small_integer_states.clear();
      result.canonical_memory_load_states.clear();
      result.unreachable_states.clear();
      result.nonnegative_words_before.clear();
      result.nonnegative_words_before_state.clear();
      break;
    }
  }
  if (replay && !result.exhausted) {
    detail::ProgressFixedPoint completed{result.work - replay->initial_work,
                                         projection->stack, projection->selectors, {}};
    for (const auto& [at, range] : result.x_before)
      completed.ranges.emplace_back(replay->ordinal.at(at), range);
    screen->reuse->publish(std::move(replay->key), std::move(completed));
  }
  return result;
}

static PostLayoutNumericRangeProof prove_scalar_ranges_uncached(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift,
    const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>* preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy) {
  const bool can_refine = preloads &&
      input_policy == NumericRangeInputPolicy::ValidatedRegisterTransport &&
      std::any_of(items.begin(), items.end(), [](const auto& item) {
        return item.kind == MachineItemKind::Op && item.opcode == 0x38 && !item.raw;
      });
  std::set<std::size_t> widened_queries, recalled_states;
  auto result = prove_numeric_ranges_on_graph(items, flow, automatic_entry_lift,
      requested_items, preloads, maximum_work, input_policy, nullptr, can_refine ? &widened_queries : nullptr,
      nullptr, input_policy == NumericRangeInputPolicy::ValidatedRegisterTransport
          ? &recalled_states : nullptr);
  const bool needs_refinement = std::any_of(requested_items.begin(), requested_items.end(),
      [&](std::size_t item) {
        const auto found = result.x_before.find(item);
        return found == result.x_before.end() || !found->second.integral ||
            found->second.lower != found->second.upper;
      });
  if (!result.exhausted && needs_refinement && !recalled_states.empty() &&
      result.work < maximum_work) {
    const auto guarded = guarded_recall_ranges(
        items, flow, recalled_states, preloads, maximum_work - result.work);
    result.work += guarded.work;
    if (!guarded.definitions.empty() && result.work < maximum_work) {
      const auto refined = prove_numeric_ranges_on_graph(
          items, flow, automatic_entry_lift, requested_items, preloads,
          maximum_work - result.work, input_policy, nullptr, nullptr, &guarded);
      result.work += refined.work;
      // Optional refinement cannot erase already converged ordinary facts.
      // Both proofs are must bounds; their intersection is the stronger fact.
      if (!refined.exhausted) {
        result.unreachable_states.insert(refined.unreachable_states.begin(),refined.unreachable_states.end());
        result.nonnegative_words_before.insert(refined.nonnegative_words_before.begin(),
            refined.nonnegative_words_before.end());
        result.nonnegative_words_before_state.insert(refined.nonnegative_words_before_state.begin(),
            refined.nonnegative_words_before_state.end());
        result.canonical_memory_load_states.insert(refined.canonical_memory_load_states.begin(),
            refined.canonical_memory_load_states.end());
        result.canonical_small_integer_states.insert(refined.canonical_small_integer_states.begin(),
            refined.canonical_small_integer_states.end());
        for (const auto& [state,value] : refined.x_before_state) {
          const auto old=result.x_before_state.find(state);
          if(old==result.x_before_state.end()) result.x_before_state.emplace(state,value);
          else if(const auto intersection=bounded(std::max(value.lower,old->second.lower),
              std::min(value.upper,old->second.upper),value.integral || old->second.integral))
            old->second=*intersection;
        }
        for (const auto& [item, value] : refined.x_before) {
          const auto old = result.x_before.find(item);
          if (old == result.x_before.end()) {
            result.x_before.emplace(item, value);
          } else if (const auto intersection = bounded(
                         std::max(value.lower, old->second.lower),
                         std::min(value.upper, old->second.upper),
                         value.integral || old->second.integral)) {
            old->second = *intersection;
          }
        }
      }
    }
  }
  if (result.exhausted || !can_refine)
    return result;
  std::vector<std::size_t> missing;
  for (const auto item : requested_items)
    if (!result.x_before.contains(item) && widened_queries.contains(item)) missing.push_back(item);
  if (missing.empty() || result.work >= maximum_work) return result;
  const auto progress = prove_post_layout_monotone_progress(
      items, flow, automatic_entry_lift, *preloads, maximum_work - result.work);
  result.work += progress.work;
  if (!progress.witness || progress.exhausted || result.work >= maximum_work) return result;
  const auto expanded = expand_post_layout_progress(items, flow, automatic_entry_lift,
      *progress.witness, std::min<std::size_t>(20000, maximum_work - result.work));
  if (!expanded) return result;
  const auto bounded = prove_numeric_ranges_on_graph(
      items, expanded->control, expanded->automatic_entry_lift, missing,
      preloads, maximum_work - result.work, input_policy, &expanded->analysis_order);
  result.work += bounded.work;
  // The extension is optional. Exhaustion cannot invalidate already converged
  // ordinary facts, and no partial bounded-product fact is ever exported.
  if (!bounded.exhausted) {
    result.x_before.insert(bounded.x_before.begin(), bounded.x_before.end());
    result.nonnegative_words_before.insert(bounded.nonnegative_words_before.begin(),
        bounded.nonnegative_words_before.end());
  }
  return result;
}


static PostLayoutNumericRangeProof prove_bounded_stack_numeric_values_uncached(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift, const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>& preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy, NumericProgressScreen* screen = nullptr) {
  const auto progress = prove_post_layout_monotone_progress(
      items, flow, automatic_entry_lift, preloads, maximum_work);
  if (progress.exhausted) return {.work = progress.work, .exhausted = true};
  if (progress.work >= maximum_work) return {.work = progress.work, .exhausted = true};
  const auto direct_proof = [&] {
    auto direct = prove_numeric_ranges_on_graph(items, flow, automatic_entry_lift, requested_items,
        &preloads, maximum_work - progress.work, input_policy, nullptr, nullptr, nullptr, nullptr, true, nullptr, true);
    direct.work += progress.work;
    return direct;
  };
  if (!progress.witness) return direct_proof();
  const auto expanded = expand_post_layout_progress(items, flow, automatic_entry_lift,
                                                   *progress.witness, 20000);
  // The graph-size cap rejects an optional refinement, not the underlying
  // direct proof. Keep its original state IDs and charge the work already used.
  if (!expanded || expanded->original_states.size() != expanded->control.execution_states.size())
    return direct_proof();
  std::vector<std::size_t> sign_queries;
  for (std::size_t state = 0; state < flow.execution_states.size(); ++state) {
    const auto& item = items[flow.execution_states[state].item_index];
    if (item.opcode == 0x32 && std::find(item.roles.begin(), item.roles.end(),
        kUnitProjectionDemandRole) != item.roles.end()) sign_queries.push_back(state);
  }
  const auto signs = prove_post_layout_packed_sign_inputs(items, flow, automatic_entry_lift,
      sign_queries, &preloads, maximum_work - std::min(maximum_work, progress.work));
  const auto spent = progress.work + signs.work;
  if (signs.exhausted || spent >= maximum_work) return {.work = spent, .exhausted = true};
  std::map<std::size_t, int> imported;
  for (std::size_t state = 0; state < expanded->original_states.size(); ++state)
    if (const auto found = signs.signs.find(expanded->original_states[state]); found != signs.signs.end())
      imported.emplace(state, found->second);
  NumericProgressProjection projection(flow.execution_states.size(), expanded->original_states);
  projection.screen = screen;
  auto bounded = prove_numeric_ranges_on_graph(items, expanded->control, expanded->automatic_entry_lift,
      requested_items, &preloads, maximum_work - spent, input_policy, &expanded->analysis_order,
      nullptr, nullptr, nullptr, true, &imported, true, nullptr, nullptr, &projection);
  if (bounded.exhausted) return {.work = spent + bounded.work, .exhausted = true};
  if (screen && screen->rejected) return {.work = spent + bounded.work};
  PostLayoutNumericRangeProof result;
  result.work = spent + bounded.work;
  result.x_before = std::move(bounded.x_before);
  projection.publish(result);
  return result;
}

std::optional<PostLayoutNumericRangeProof> detail::bounded_stack_unless_rejected(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& lift, const std::vector<std::size_t>& queries,
    const std::vector<PreloadReport>& preloads, std::size_t maximum_work,
    NumericRangeInputPolicy policy, const RejectProgressPrefix& reject, ProgressReuse* reuse) {
  // A complete fixed point can be shared. Screening stays consumer-specific
  // and a partial calculation never enters the transfer memo.
  NumericProgressScreen screen{reject, reuse};
  auto proof = prove_bounded_stack_numeric_values_uncached(
      items, flow, lift, queries, preloads, maximum_work, policy, &screen);
  if (std::getenv("MKPRO_NATIVE_TRACE_NUMERIC_PROOF_CACHE"))
    std::cerr << (std::string("[numeric-progress] ") +
                  (screen.rejected ? "rejected" : screen.replayed ? "replayed" : "full") +
                  " work=" + std::to_string(proof.work) + "\n");
  if (screen.rejected) return std::nullopt;
  return proof;
}

static thread_local std::size_t bounded_numeric_cache_hits = 0;

std::size_t bounded_numeric_cache_hits_for_testing() {
  return bounded_numeric_cache_hits;
}

PostLayoutNumericRangeProof bounded_numeric_uncached_for_testing(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift, const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>& preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy) {
  return prove_bounded_stack_numeric_values_uncached(
      items, flow, automatic_entry_lift, requested_items, preloads, maximum_work, input_policy);
}

PostLayoutNumericRangeProof bounded_numeric_sparse_for_testing(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift, const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>& preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy) {
  struct Restore {
    bool previous;
    ~Restore() { force_sparse_numeric_for_testing = previous; }
  } restore{force_sparse_numeric_for_testing};
  force_sparse_numeric_for_testing = true;
  return prove_bounded_stack_numeric_values_uncached(
      items, flow, automatic_entry_lift, requested_items, preloads, maximum_work, input_policy);
}

using detail::NumericDemand;

static thread_local std::size_t scalar_numeric_cache_hits = 0;

std::size_t scalar_numeric_cache_hits_for_testing() {
  return scalar_numeric_cache_hits;
}

static PostLayoutNumericRangeProof memoized_numeric_proof(
    NumericDemand demand, const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift, const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>* preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy) {
  const auto compute = [&] {
    if (demand == NumericDemand::Scalar)
      return prove_scalar_ranges_uncached(items, flow, automatic_entry_lift,
          requested_items, preloads, maximum_work, input_policy);
    if (demand == NumericDemand::Bounded)
      return prove_bounded_stack_numeric_values_uncached(items, flow, automatic_entry_lift,
          requested_items, *preloads, maximum_work, input_policy);
    const bool bank = demand == NumericDemand::Bank;
    return prove_numeric_ranges_on_graph(items, flow, automatic_entry_lift, requested_items,
        preloads, maximum_work, input_policy, nullptr, nullptr, nullptr, nullptr,
        true, nullptr, bank, nullptr, nullptr, nullptr, bank);
  };
  const char* enabled = std::getenv("MKPRO_NATIVE_NUMERIC_PROOF_CACHE");
  if ((enabled && std::string_view(enabled) == "0") || force_sparse_numeric_for_testing ||
      !flow.proved || items.size() > 512U || flow.execution_states.size() > 20000U)
    return compute();

  if (const auto& owner = detail::active_post_layout_proof_cache) {
    // Never wait on another numeric job from inside a proof. Dependencies
    // may run nested analyses; only independent outer calls can coalesce.
    static thread_local bool computing = false;
    if (computing) return compute();
    bool replay = true;
    const auto proof = detail::shared_numeric_proof(*owner,
        {demand, items, flow, automatic_entry_lift, requested_items, preloads, maximum_work, input_policy},
        [&] {
          replay = false;
          struct Guard {
            Guard() { computing = true; }
            ~Guard() { computing = false; }
          } guard;
          return compute();
        });
    if (replay && demand == NumericDemand::Bounded) ++bounded_numeric_cache_hits;
    if (replay && demand == NumericDemand::Scalar) ++scalar_numeric_cache_hits;
    if (std::getenv("MKPRO_NATIVE_TRACE_NUMERIC_PROOF_CACHE"))
      std::cerr << "[numeric-proof-cache] " << (replay ? "hit" : "miss")
                << " work=" << proof->work << " exhausted=" << proof->exhausted << '\n';
    return *proof;
  }

  // Direct API users outside a compilation retain a bounded local memo.
  struct Entry {
    LayoutSearchArtifact artifact;
    bool has_preloads;
    AuthoritativePostLayoutControlFlow flow;
    std::vector<bool> lift;
    std::vector<std::size_t> queries;
    std::size_t maximum_work = 0;
    NumericRangeInputPolicy policy = NumericRangeInputPolicy::Forget;
    PostLayoutNumericRangeProof proof;
    std::size_t weight = 0;
  };
  // Keep the bounded-product working set independent of the many small
  // scalar queries. A null environment is not a proved empty environment.
  // Never identify a graph by its storage address or a bytecode hash.
  static thread_local std::array<std::deque<Entry>, 4> caches;
  auto& cache = caches.at(static_cast<std::size_t>(demand));
  const bool trace = std::getenv("MKPRO_NATIVE_TRACE_NUMERIC_PROOF_CACHE") != nullptr;
  for (auto entry = cache.rbegin(); entry != cache.rend(); ++entry) {
    if (entry->maximum_work != maximum_work || entry->policy != input_policy ||
        entry->has_preloads != (preloads != nullptr) || entry->queries != requested_items ||
        entry->lift != automatic_entry_lift ||
        (preloads && !same_layout_search_preloads(entry->artifact.preloads, *preloads)) ||
        !same_layout_search_items(entry->artifact.items, items) || entry->flow != flow)
      continue;
    if (demand == NumericDemand::Bounded) ++bounded_numeric_cache_hits;
    if (demand == NumericDemand::Scalar) ++scalar_numeric_cache_hits;
    if (trace) std::cerr << "[numeric-proof-cache] hit work=" << entry->proof.work << '\n';
    // Preserve the original logical work charge: a cache hit is not a larger
    // proof budget or permission to export different partial evidence.
    return entry->proof;
  }

  auto proof = compute();
  if (trace) std::cerr << "[numeric-proof-cache] miss work=" << proof.work
                       << " exhausted=" << proof.exhausted << '\n';
  std::size_t weight = items.size() + flow.execution_states.size() +
      flow.execution_successors.size() + flow.execution_edges.size() +
      proof.x_before.size() + proof.x_before_state.size() + proof.stack_before_state.size() +
      proof.memory_selector_before_state.size() + proof.canonical_small_integer_states.size() +
      proof.canonical_memory_load_states.size() + proof.unreachable_states.size() +
      proof.nonnegative_words_before.size() + proof.nonnegative_words_before_state.size();
  for (const auto& edges : flow.execution_edges) weight += edges.size();
  for (const auto& successors : flow.execution_successors) weight += successors.size();
  const std::size_t maximum_entries = demand == NumericDemand::Bounded ? 16U : 48U;
  const std::size_t maximum_weight = demand == NumericDemand::Bounded ? 262144U : 65536U;
  if (!proof.exhausted && weight <= maximum_weight) {
    std::size_t total = weight;
    for (const auto& entry : cache) total += entry.weight;
    while (!cache.empty() && (cache.size() >= maximum_entries || total > maximum_weight)) {
      total -= cache.front().weight;
      cache.pop_front();
    }
    cache.push_back({LayoutSearchArtifact{.items = items,
                        .preloads = preloads ? *preloads : std::vector<PreloadReport>{}},
                     preloads != nullptr, flow, automatic_entry_lift, requested_items,
                     maximum_work, input_policy, proof, weight});
  }
  return proof;
}

PostLayoutNumericRangeProof prove_post_layout_numeric_ranges(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& lift, const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>* preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy) {
  return memoized_numeric_proof(NumericDemand::Scalar, items, flow, lift,
      requested_items, preloads, maximum_work, input_policy);
}

PostLayoutNumericRangeProof prove_post_layout_stack_numeric_values(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& lift, const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>* preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy) {
  return memoized_numeric_proof(NumericDemand::Stack, items, flow, lift,
      requested_items, preloads, maximum_work, input_policy);
}

PostLayoutNumericRangeProof prove_post_layout_bank_stack_numeric_values(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& lift, const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>& preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy) {
  return memoized_numeric_proof(NumericDemand::Bank, items, flow, lift,
      requested_items, &preloads, maximum_work, input_policy);
}

PostLayoutNumericRangeProof prove_post_layout_bounded_stack_numeric_values(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& lift, const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>& preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy) {
  return memoized_numeric_proof(NumericDemand::Bounded, items, flow, lift,
      requested_items, &preloads, maximum_work, input_policy);
}


PostLayoutRegisterNumericProof prove_post_layout_register_numeric_values(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& lift, const std::map<std::size_t,std::vector<int>>& queries,
    const std::vector<PreloadReport>* preloads, std::size_t maximum_work,
    NumericRangeInputPolicy policy) {
  PostLayoutRegisterNumericProof result;
  if (queries.empty()) return result;
  std::vector<std::size_t> items_requested;
  for (const auto& [item, regs] : queries) {
    if (item >= items.size() || regs.empty()) return result;
    for (int reg : regs)
      if (reg < 0 || reg > 15 ||
          (reg == 15 && flow.address_space_model != AddressSpaceModel::Mk61SMiniExpanded))
        return result;
    items_requested.push_back(item);
  }
  const auto proof = prove_numeric_ranges_on_graph(items, flow, lift, items_requested,
      preloads, maximum_work, policy, nullptr, nullptr, nullptr, nullptr, false,
      nullptr, true, &queries, &result.values);
  result.work = proof.work; result.exhausted = proof.exhausted;
  if (result.exhausted) result.values.clear();
  return result;
}

std::optional<OrdinaryNumericRange> bound_ordinary_unary(
    int opcode, const OrdinaryNumericRange& input, bool excludes_pow10_faults) {
  if (!bounded(input.lower,input.upper,input.integral)) return std::nullopt;
  if (opcode == 0x15 && !excludes_pow10_faults && may_fault_pow10(input, {}))
    return std::nullopt;
  return unary(opcode, input);
}
std::optional<OrdinaryNumericRange> bound_ordinary_binary(
    int opcode, const OrdinaryNumericRange& y, const OrdinaryNumericRange& x) {
  if (!bounded(y.lower,y.upper,y.integral) || !bounded(x.lower,x.upper,x.integral))
    return std::nullopt;
  return binary(opcode, y, x);
}

} // namespace mkpro::core
