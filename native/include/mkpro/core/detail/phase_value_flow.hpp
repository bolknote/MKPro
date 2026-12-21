#pragma once

#include "mkpro/core/detail/stack_value_flow.hpp"

#include <algorithm>
#include <optional>
#include <vector>

namespace mkpro::core::detail {

// Bind summary results to their arguments before looking at their homes.
// The CFG client proves the callee and its matched return for each call.
class ProjectedArguments {
  using Flow = StackValueFlow;
  Flow values_;
  struct Result {
    Flow::Value input, output;
  };
  std::vector<Result> results_;

  std::optional<Flow::Value> result(Flow::Value input) const {
    for (const auto& r : results_)
      if (r.input == input) return r.output;
    return {};
  }

public:
  bool step(int pc, int op) {
    return (Flow::transport(op) || (op >= 0x40 && op <= 0x4e) ||
            (op >= 0x60 && op <= 0x6e)) && values_.step(pc, op);
  }

  bool project() {
    const auto input = values_.top();
    if (result(input)) return false;
    values_.residue_return();
    results_.push_back({input, values_.top()});
    return true;
  }

  // At the normalization boundary both projections are fresh and the
  // other lanes are identical in either schedule. A display proof can
  // observe the second component in X before its final store.
  bool binds(int source, int from_x, std::optional<int> from_source = {}) const {
    if (source < 0 || source > 14 || from_x < 0 || from_x > 14 || source == from_x ||
        results_.size() != 2 || values_.reads().size() != 1 ||
        values_.reads().front().reg != source)
      return false;
    const auto first = result(Flow::x);
    const auto second = result(Flow::initial(source));
    if (!first || !second ||
        (values_.lanes() != Flow::Lanes{*first, *second, Flow::y, Flow::y} &&
         values_.lanes() != Flow::Lanes{*second, *first, Flow::y, Flow::y}))
      return false;
    bool stored_input = false, stored_source = false;
    for (const auto& w : values_.writes()) {
      if (w.reg == source) return false;
      if (w.reg == from_x) {
        if (stored_input || w.value != *first) return false;
        stored_input = true;
      } else {
        if (stored_source || w.value != *second || (from_source && w.reg != *from_source))
          return false;
        stored_source = true;
      }
    }
    return stored_input && (stored_source || (!from_source && values_.top() == *second));
  }
};

// X is the value just written indirectly. It must remain in Y below
// frac(X AND mask), with the original carry intact. A correct bit pattern
// in X alone is insufficient: an exchange can leave the mask in Y.
struct MaskedUpdate {
  int write, mask_read, fraction;

  template<class Fetch, class Next>
  static std::optional<MaskedUpdate> prove(int write, int split, int budget,
                                           const Fetch& fetch, const Next& next) {
    using F = StackValueFlow;
    if (write < 0 || split < 0 || fetch(write) < 0xb0 || fetch(write) > 0xbe)
      return {};
    F flow;
    int fraction = -1;
    int pc = next(write);
    for (; pc >= 0 && pc != split && budget > 0; pc = next(pc), --budget) {
      const int op = fetch(pc);
      if (!flow.step(pc, op) || !flow.writes().empty() || flow.reads().size() > 1)
        return {};
      if (op == 0x35) fraction = pc;
    }
    if (pc != split || fraction < 0 || flow.reads().size() != 1 ||
        flow.operations() != 2 || flow.lanes() != F::Lanes{flow.top(), F::x, F::y, F::z})
      return {};
    const auto* part = flow.definition(flow.top());
    const auto& mask = flow.reads().front();
    if (!part || part->opcode != 0x35 ||
        !flow.has_unordered_operands(part->left, 0x37, F::x, mask.value))
      return {};
    return MaskedUpdate{write, mask.address, fraction};
  }
};

} // namespace mkpro::core::detail
