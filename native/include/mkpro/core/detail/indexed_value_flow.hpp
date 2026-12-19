#pragma once

#include "mkpro/core/detail/stack_value_flow.hpp"

#include <optional>

namespace mkpro::core::detail {

// Clients describe the observable expression, the effects and the exit ABI.
// The same trace engine handles address-independent register and stack moves.
class IndexedValueFlow {
  using Flow = StackValueFlow;

public:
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
