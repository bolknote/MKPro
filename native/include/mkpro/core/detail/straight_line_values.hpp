#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

// Pure, single-entry MK-61 stack blocks. There is deliberately no expression
// reassociation here: a different order of rounding is not a real identity.
namespace mkpro::core::detail::stack_values {

enum class Kind {
  Input, Integer, Ratio, Numerator, Divisor, Quotient, Carry, Sum, Y, Z, T, Bounded
};

// Exact hundredths for finite residue evaluation. Interval endpoints are
// outward bounds for the carry proof, never evidence of a decimal lattice.
struct Value {
  Kind kind;
  int lower = 0;
  int upper = 0;
  int origin = -1;
};
using Stack = std::array<Value, 4>;
constexpr int scale = 100;
constexpr int limit = 1000000;

inline Value exact(int n) { return {Kind::Bounded, n, n}; }

// Finite residues require exact arithmetic. A translated fold instead
// needs an outward bound for each rounded contribution. Its caller proves
// a positive numerator and the positive divisor produced by 10^X.
template<int Unit, bool PositiveFold = false>
struct DecimalEvaluation {
  static constexpr int magnitude = PositiveFold ? 10 * Unit : limit;
  static_assert(Unit > 0 && Unit <= 1000000);
  int width;
  int residue;
  bool observed = false;

  std::optional<Value> unary(int op, Value x) {
    if (PositiveFold && op == 0x15 && x.kind == Kind::Input)
      return Value{Kind::Divisor};
    if (op == 0x34 && (x.kind == Kind::Input || x.kind == Kind::Integer))
      return Value{Kind::Integer};
    if (op == 0x35 && x.kind == Kind::Ratio) {
      observed = true;
      return exact(residue);
    }
    if (op == 0x35 && x.kind == Kind::Quotient) {
      observed = true;
      return Value{Kind::Bounded, PositiveFold ? 0 : -Unit, Unit};
    }
    if (x.kind != Kind::Bounded)
      return {};
    if (op == 0x0b)
      return Value{Kind::Bounded, -x.upper, -x.lower};
    if (op == 0x22)
      return product(x, x, true);
    if (op == 0x34)
      return Value{Kind::Bounded, x.lower / Unit * Unit, x.upper / Unit * Unit};
    if (op == 0x35)
      return x.lower == x.upper ? exact(x.lower % Unit) : Value{Kind::Bounded, -Unit, Unit};
    return {};
  }

  std::optional<Value> product(Value y, Value x, bool same) const {
    using Wide = std::int64_t;
    const std::array<Wide, 4> endpoints{
        Wide(y.lower) * x.lower, Wide(y.lower) * x.upper,
        Wide(y.upper) * x.lower, Wide(y.upper) * x.upper};
    const auto [low, high] = std::minmax_element(endpoints.begin(), endpoints.end());
    const Wide lo = same && x.lower <= 0 && x.upper >= 0 ? 0 : *low;
    if (width && (lo != *high || lo % Unit))
      return {};
    if (lo < -Wide(magnitude) * Unit || *high > Wide(magnitude) * Unit)
      return {};
    return Value{Kind::Bounded, static_cast<int>((lo - (lo < 0 ? Unit - 1 : 0)) / Unit),
                 static_cast<int>((*high + (*high > 0 ? Unit - 1 : 0)) / Unit)};
  }

  std::optional<Value> binary(int op, Value y, Value x) {
    if (op == 0x13 && y.kind == Kind::Integer && x.kind == Kind::Bounded &&
        x.lower == width * Unit && x.lower == x.upper && width)
      return Value{Kind::Ratio};
    if (op == 0x13 && y.kind == Kind::Numerator && x.kind == Kind::Divisor)
      return Value{Kind::Quotient};
    if (op == 0x10 && x.kind == Kind::Carry)
      std::swap(y, x);
    if (op == 0x10 && y.kind == Kind::Carry && x.kind == Kind::Bounded &&
        x.lower >= 0 && x.upper <= 4 * Unit)
      return Value{Kind::Sum, x.lower, x.upper};
    if (y.kind != Kind::Bounded || x.kind != Kind::Bounded)
      return {};
    if (op == 0x10)
      return Value{Kind::Bounded, y.lower + x.lower, y.upper + x.upper};
    if (op == 0x11)
      return Value{Kind::Bounded, y.lower - x.upper, y.upper - x.lower};
    if (op == 0x12)
      return product(y, x, y.origin >= 0 && y.origin == x.origin);
    if (op == 0x13 && !PositiveFold && x.lower == x.upper && x.lower != 0 &&
        y.lower == y.upper && (y.lower * Unit) % x.lower == 0)
      return exact(y.lower * Unit / x.lower);
    return {};
  }

  // Execute one pure step, preserving the identity of duplicate stack
  // entries. The caller supplies the lift fact and the value of this read
  // in this invocation (not a guessed constant for the entire register).
  template<class Read>
  bool step(int pc, int op, Stack& stack, bool digit_lifts, const Read& read) {
    if (op < 0) return false;
    const auto [x, y, z, t] = stack;
    if (op == 0x54 && PositiveFold) return true;
    if (op == 0x0e) {
      stack = {x, x, y, z};
    } else if (op == 0x14) {
      stack = {y, x, z, t};
    } else if (op >= 0x60 && op <= 0x6e) {
      const auto value = read(op & 15);
      if (!value || value->kind != Kind::Bounded) return false;
      stack = {*value, x, y, z};
      stack[0].origin = pc;
    } else if (op <= 9 && digit_lifts) {
      stack = {exact(op * Unit), x, y, z};
      stack[0].origin = pc;
    } else {
      const bool pair = op >= 0x10 && op <= 0x13;
      auto value = pair ? binary(op, y, x) : unary(op, x);
      if (!value) return false;
      if constexpr (PositiveFold) {
        // Within the supported band four millionths cover arithmetic
        // rounding, including alignment when adding to the translated
        // accumulator (<100). Keep a proved zero boundary for squares.
        if (pair || op == 0x22) {
          if (value->lower != 0) value->lower -= 4;
          if (value->upper != 0) value->upper += 4;
        }
      }
      stack = pair ? Stack{*value, z, t, t} : Stack{*value, y, z, t};
      stack[0].origin = pc;
    }
    return stack[0].lower >= -magnitude && stack[0].upper <= magnitude &&
           stack[0].lower <= stack[0].upper;
  }

  // Fetch returns -1 for a missing cell, operand or interaction. Register
  // reads need an independent immutable-value certificate from the caller.
  template<class Fetch, class Read>
  int evaluate(int begin, Stack& stack, const Fetch& fetch, const Read& read) {
    if (begin < 0) return -1;
    bool digit_lifts = false;
    for (int pc = begin; ; ++pc) {
      const int op = fetch(pc);
      if (op == 0x52) return observed ? pc : -1;
      if (!step(pc, op, stack, digit_lifts, read)) return -1;
      digit_lifts = op == 0x34 || op == 0x35 || op == 0x22 ||
                    (op >= 0x10 && op <= 0x13);
    }
  }
};

// The abstract carry may participate only in a single nonnegative
// addition. Its value need not be known, and no copy may escape in Y/Z/T.
struct TranslatedIncrement {
  static constexpr int precision = 1000000;
  DecimalEvaluation<precision, true> arithmetic{0, 0};
  Stack stack{{{Kind::Input}, {Kind::Numerator}, {Kind::Carry}, {Kind::T}}};

  template<class Read>
  bool step(int pc, int op, bool digit_lifts, const Read& read) {
    return arithmetic.step(pc, op, stack, digit_lifts, read);
  }

  std::optional<int> upper() const {
    if (!arithmetic.observed || stack[0].kind != Kind::Sum ||
        stack[1].kind != Kind::T || stack[2].kind != Kind::T || stack[3].kind != Kind::T)
      return {};
    return stack[0].upper;
  }
};

using Evaluation = DecimalEvaluation<scale>;

// The divisor must be a single key with a finite fraction lattice.
// Include every possible coarser decimal fraction after eight-digit
// rounding. For example eighths need hundredths as well as tenths.
template<class Fetch>
int signed_residue(int begin, int width, const Fetch& fetch) {
  constexpr int precision = 1000;
  if (width <= 0 || width > 9 || precision % width != 0)
    return -1;
  int ret = -1;
  const auto check = [&](int r) {
    DecimalEvaluation<precision> proof{width, r};
    Stack stack{{{Kind::Input}, {Kind::Y}, {Kind::Z}, {Kind::T}}};
    ret = proof.evaluate(begin, stack, fetch, [](int) -> std::optional<Value> { return {}; });
    const int expected = (r > 0 ? r : r + precision) * width;
    return ret >= 0 && stack[0].kind == Kind::Bounded && stack[0].lower == expected &&
           stack[0].upper == expected && stack[1].kind == Kind::Y &&
           stack[2].kind == Kind::Z && stack[3].kind == Kind::Z;
  };
  if (!check(0)) return -1;
  const int rounded = (precision / 10) % width == 0 ? 10 : 100;
  for (int i = 1; i < rounded; ++i) {
    const int r = i * (precision / rounded);
    if (!check(r) || !check(-r)) return -1;
  }
  for (int i = 1; i < width; ++i) {
    const int r = i * (precision / width);
    if (r % (precision / rounded) && (!check(r) || !check(-r))) return -1;
  }
  return ret;
}

// The caller separately proves that the divisor is nonzero and the carry
// private. An equal interval does not establish common origin for squaring.
template<class Fetch, class Read>
int bounded_carry(int begin, const Fetch& fetch, const Read& read) {
  Evaluation proof{0, 0};
  Stack stack{{{Kind::Divisor}, {Kind::Numerator}, {Kind::Carry}, {Kind::T}}};
  const int ret = proof.evaluate(begin, stack, fetch, read);
  return ret >= 0 && stack[0].kind == Kind::Sum && stack[1].kind == Kind::T &&
         stack[2].kind == Kind::T && stack[3].kind == Kind::T ? ret : -1;
}

} // namespace mkpro::core::detail::stack_values
