#pragma once

#include "mkpro/core/detail/stack_value_flow.hpp"

#include <optional>

namespace mkpro::core::detail {

// Clients describe the observable expression, the effects and the exit ABI.
// The same trace engine handles address-independent register and stack moves.
class IndexedValueFlow {
  using Flow = StackValueFlow;

public:
  // Before the shift, X is an exponent and Y is the old bank value.
  // Return the operand lanes as well as the PCs: a commutative product
  // need not leave its coefficient in X in every schedule.
  struct Credit {
    int factor = -1;
    int multiply = -1;
    int add = -1;
    int write = -1;
    std::size_t factor_lane = 0;
    std::size_t delta_lane = 0;
  };

  template<class Fetch, class Next>
  static std::optional<Credit> shifted_credit(int start, int payload, int bound,
                                               const Fetch& fetch, const Next& next) {
    if (start < 0 || payload < 0 || payload > 14 || fetch(start) != 1)
      return {};
    // The leading single-digit entry lifts (exponent, old, Z) into
    // (Y, Z, T). Model its value as X, not as the caller's exponent.
    Flow trace;
    Credit proof;
    const auto coefficient = Flow::initial(payload);
    for (int p = next(start); p >= 0 && --bound > 0; p = next(p)) {
      const int op = fetch(p);
      if (op >= 0xb0 && op <= 0xbe) {
        if (proof.add < 0 || trace.operations() != 4 ||
            trace.lanes() != Flow::Lanes{trace.top(), Flow::t, Flow::t, Flow::t})
          return {};
        proof.write = p;
        return proof;
      }
      const auto x = trace.top();
      if ((proof.add >= 0 && op != 0x54) || !trace.step(p, op) ||
          !trace.writes().empty() || trace.reads().size() > 1)
        return {};
      if (op == 0x12) {
        proof.multiply = p;
        proof.factor_lane = x == coefficient ? 0U : 1U;
      } else if (op == 0x10) {
        const auto* sum = trace.definition(trace.top());
        if (!sum || trace.reads().size() != 1 || proof.multiply < 0)
          return {};
        const auto delta = x == Flow::z ? sum->left : sum->right;
        if (!trace.has_unordered_operands(trace.top(), 0x10, Flow::z, delta))
          return {};
        const auto* product = trace.definition(delta);
        if (!product || product->opcode != 0x12)
          return {};
        const auto power = product->left == coefficient ? product->right : product->left;
        const auto* scale = trace.definition(power);
        if (!trace.has_unordered_operands(delta, 0x12, power, coefficient) ||
            !scale || scale->opcode != 0x15 ||
            !trace.has_operands(scale->left, 0x11, Flow::y, Flow::x))
          return {};
        proof.factor = trace.reads().front().address;
        proof.add = p;
        proof.delta_lane = x == delta ? 0U : 1U;
      }
    }
    return {};
  }

  struct FloorProduct {
    int factor;
    int floor;
  };

  // Prove trunc(10^(donor * factor)) from the first recall through
  // truncation. No other user of the raw donor may survive in the stack.
  template<class Fetch, class Next>
  static std::optional<FloorProduct> floor_product(int start, int donor_pc, int bound,
                                                    const Fetch& fetch, const Next& next) {
    Flow trace;
    for (int p = start; p >= 0 && bound-- > 0; p = next(p)) {
      const int op = fetch(p);
      if (!trace.step(p, op) || !trace.writes().empty() || trace.reads().size() > 2 ||
          trace.operations() > 3)
        return {};
      if (op != 0x34) continue;
      if (trace.operations() != 3 || trace.reads().size() != 2 ||
          trace.lanes() != Flow::Lanes{trace.top(), Flow::x, Flow::y, Flow::y})
        return {};
      const auto& a = trace.reads().front();
      const auto& b = trace.reads().back();
      const auto* floor = trace.definition(trace.top());
      const auto* power = floor ? trace.definition(floor->left) : nullptr;
      if (a.reg == b.reg || (a.address != donor_pc && b.address != donor_pc) ||
          !power || power->opcode != 0x15 ||
          !trace.has_unordered_operands(power->left, 0x12, a.value, b.value))
        return {};
      return FloorProduct{a.address == donor_pc ? b.address : a.address, p};
    }
    return {};
  }

  struct Debit {
    int factor = -1;
    int difference = -1;
  };

  template<class Fetch, class Next>
  static std::optional<Debit> debit(int power, int carrier, int bound,
                                    const Fetch& fetch, const Next& next) {
    if (power < 0 || carrier < 7 || carrier > 14 || fetch(power) != 0x15)
      return {};
    Flow trace;
    trace.step(power, 0x15);
    const auto scale = trace.top();
    for (int p = next(power); p >= 0 && --bound > 0; p = next(p)) {
      const int op = fetch(p);
      if (!trace.step(p, op) || !trace.writes().empty() || trace.reads().size() > 1)
        return {};
      if (op != 0x11) continue;
      const auto* result = trace.definition(trace.top());
      if (!result || trace.operations() != 3 || trace.reads().size() != 1 ||
          result->left != Flow::y ||
          !trace.has_unordered_operands(result->right, 0x12, scale, Flow::initial(carrier)) ||
          trace.lanes() != Flow::Lanes{trace.top(), Flow::z, Flow::z, Flow::z})
        return {};
      return Debit{trace.reads().front().address, p};
    }
    return {};
  }

  template<class Fetch, class Next>
  static std::optional<int> union_store(int combine, int guard, int rank, int pointer,
                                        int bound, const Fetch& fetch, const Next& next) {
    if (combine < 0 || fetch(combine) != 0x38 || rank < 7 || rank > 14 ||
        pointer < 0 || pointer > 3 || guard < 0 || fetch(guard) != 0x57)
      return {};
    Flow trace;
    trace.step(combine, 0x38);
    const auto updated = trace.top();
    for (int p = next(combine); p >= 0 && --bound > 0; p = next(p)) {
      if (p != guard) {
        if (!trace.step(p, fetch(p)) || trace.writes().size() > 2 || !trace.reads().empty())
          return {};
        continue;
      }
      // Only a zero test may forget the sign of the comparison. Neither
      // the old nor the updated value may escape through a different store.
      if (trace.operations() != 2 || trace.writes().size() != 2 ||
          !trace.has_unordered_operands(trace.top(), 0x11, updated, Flow::y) ||
          trace.lanes() != Flow::Lanes{trace.top(), Flow::z, Flow::t, Flow::t})
        return {};
      const auto& a = trace.writes()[0];
      const auto& b = trace.writes()[1];
      if (a.value != updated || b.value != updated) return {};
      if (a.reg == rank && b.reg == pointer) return a.address;
      if (a.reg == pointer && b.reg == rank) return b.address;
      return {};
    }
    return {};
  }
};

} // namespace mkpro::core::detail
