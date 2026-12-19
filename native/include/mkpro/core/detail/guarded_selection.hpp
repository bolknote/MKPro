#pragma once

#include "mkpro/core/detail/stack_value_flow.hpp"

#include <optional>

namespace mkpro::core::detail {

// On the MK-61 a conditional executes its fallthrough when true. Represent
// the equality edge, not the textual polarity of the source predicate.
inline std::optional<bool> zero_falls_through(int opcode) {
  if (opcode == 0x5e || (opcode >= 0xe0 && opcode <= 0xee)) return true;
  if (opcode == 0x57 || (opcode >= 0x70 && opcode <= 0x7e)) return false;
  return {};
}

// A copy can pass through several homes. Trace its original value, not
// the last recall. Control edges and the join are the caller's obligation.
class GuardedTransfer {
public:
  bool step(int pc, int opcode) {
    if (!flow_.step(pc, opcode) || flow_.operations()) return false;
    return flow_.writes().empty() ||
           flow_.writes().back().value >= StackValueFlow::initial(0);
  }

  std::optional<int> copy(int source, int destination) const {
    if (source < 0 || source > 14 || destination < 0 || destination > 14 ||
        source == destination)
      return {};
    std::optional<int> put;
    for (const auto& w : flow_.writes()) {
      if (w.reg == source) return {};
      if (w.reg != destination) continue;
      if (put || w.value != StackValueFlow::initial(source)) return {};
      put = w.address;
    }
    return put;
  }

  std::size_t writes() const { return flow_.writes().size(); }

private:
  StackValueFlow flow_;
};

struct ReductionScore {
  int home, read, write;
};

// The candidate enters in X. Kmax retains its Y input; the equality
// test must compare the saved winner to that candidate, not to the old
// incumbent. Only a zero test is insensitive to the difference's sign.
inline std::optional<ReductionScore> reduction_score(const StackValueFlow& flow) {
  using F = StackValueFlow;
  if (flow.reads().size() != 1 || flow.writes().size() != 1 || flow.operations() != 2)
    return {};
  const auto& old = flow.reads().front();
  const auto& put = flow.writes().front();
  if (old.reg != put.reg || old.value != F::initial(old.reg) ||
      !flow.has_operands(put.value, 0x36, F::x, old.value) ||
      !flow.has_unordered_operands(flow.top(), 0x11, F::x, put.value) ||
      flow.lanes() != F::Lanes{flow.top(), F::y, F::z, F::z})
    return {};
  return ReductionScore{old.reg, old.address, put.address};
}

// All consumers see the same union and its original Y. Neither assignment
// order nor register numbers are part of the proof.
inline std::optional<int> shared_union_store(const StackValueFlow& flow, int rank, int score) {
  using F = StackValueFlow;
  if (rank == score || flow.operations() != 1 || !flow.reads().empty() ||
      flow.writes().size() != 2 || !flow.has_operands(flow.top(), 0x38, F::y, F::x) ||
      flow.lanes() != F::Lanes{flow.top(), F::y, F::z, F::t})
    return {};
  const auto& a = flow.writes()[0];
  const auto& b = flow.writes()[1];
  if (a.value != flow.top() || b.value != flow.top()) return {};
  if (a.reg == rank && b.reg == score) return b.address;
  if (b.reg == rank && a.reg == score) return a.address;
  return {};
}

} // namespace mkpro::core::detail
