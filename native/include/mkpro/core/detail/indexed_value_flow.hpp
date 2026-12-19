#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <utility>

namespace mkpro::core::detail {

// Certificates for two independent slices of a rounded indexed update.
// Arithmetic is deliberately not reassociated. A token records a value
// (including its rounding point), not merely its sign or numeric interval.
class IndexedValueFlow {
  enum class Value { Bank, Z, T, Power, Factor, Product, Difference,
                     Old, Union };
  using Stack = std::array<Value, 4>;
  static void push(Stack& lanes, Value value) {
    lanes = {value, lanes[0], lanes[1], lanes[2]};
  }
  static void pop(Stack& lanes, Value result) {
    lanes = {result, lanes[2], lanes[3], lanes[3]};
  }
  static bool transport(Stack& lanes, int op) {
    if (op == 0x54) return true;
    if (op == 0x14) {
      std::swap(lanes[0], lanes[1]);
      return true;
    }
    if (op == 0x0e) {
      push(lanes, lanes[0]);
      return true;
    }
    return false;
  }

public:
  struct Debit {
    int factor = -1;
    int difference = -1;
  };

  // next is the proved fallthrough relation, never pc + a pattern length.
  template<class Fetch, class Next>
  static std::optional<Debit> debit(int power, int carrier, int bound,
                                     const Fetch& fetch, const Next& next) {
    if (power < 0 || carrier < 7 || carrier > 14 || fetch(power) != 0x15)
      return {};
    Stack lanes{Value::Power, Value::Bank, Value::Z, Value::T};
    Debit result;
    for (int p = next(power); p >= 0 && bound-- > 0; p = next(p)) {
      const int op = fetch(p);
      if (transport(lanes, op)) continue;
      const auto x = lanes[0], y = lanes[1];
      if (op == 0x60 + carrier && result.factor < 0) {
        push(lanes, Value::Factor);
        result.factor = p;
      } else if (op == 0x12 && ((x == Value::Power && y == Value::Factor) ||
                                (y == Value::Power && x == Value::Factor))) {
        pop(lanes, Value::Product);
      } else if (op == 0x11 && y == Value::Bank && x == Value::Product) {
        pop(lanes, Value::Difference);
        result.difference = p;
        if (lanes == Stack{Value::Difference, Value::Z, Value::Z, Value::Z})
          return result;
      } else {
        return {};
      }
    }
    return {};
  }

  // At a monotone-progress witness K OR retains Y. Follow the union
  // independently to both stores and to the zero/nonzero comparison.
  // The monotonicity proof supplies the old-word identity and growth bound.
  template<class Fetch, class Next>
  static std::optional<int> union_store(int combine, int guard, int rank, int pointer,
                                        int bound, const Fetch& fetch, const Next& next) {
    if (combine < 0 || fetch(combine) != 0x38 || rank < 7 || rank > 14 ||
        pointer < 0 || pointer > 3 || guard < 0 || fetch(guard) != 0x57)
      return {};
    Stack lanes{Value::Union, Value::Old, Value::Z, Value::T};
    int rank_store = -1;
    bool saved = false;
    for (int p = next(combine); p >= 0 && bound-- > 0; p = next(p)) {
      if (p == guard) {
        if (rank_store < 0 || !saved ||
            lanes != Stack{Value::Difference, Value::Z, Value::T, Value::T})
          return {};
        return rank_store;
      }
      const int op = fetch(p);
      if (transport(lanes, op)) continue;
      if (op == 0x40 + rank && rank_store < 0 && lanes[0] == Value::Union) {
        rank_store = p;
      } else if (op == 0x40 + pointer && !saved && lanes[0] == Value::Union) {
        saved = true;
      } else if (op == 0x11 &&
          ((lanes[0] == Value::Old && lanes[1] == Value::Union) ||
           (lanes[0] == Value::Union && lanes[1] == Value::Old))) {
        pop(lanes, Value::Difference);
      } else {
        return {};
      }
    }
    return {};
  }
};

} // namespace mkpro::core::detail
