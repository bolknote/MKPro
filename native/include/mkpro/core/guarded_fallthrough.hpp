#pragma once

#include "mkpro/core/post_layout_control_flow.hpp"

#include <algorithm>
#include <vector>

namespace mkpro::core {

// Every reachable entry into each physical cell of the interval must be a
// sequential edge from its immediate predecessor. Inspect individual execution
// contexts, rather than merging return frames or guessing indirect targets.
inline bool post_layout_only_sequential_entries(const AuthoritativePostLayoutControlFlow& flow,
                                                int first, int last) {
  if (!flow.proved || first < 1 || last < first || flow.external_entries.empty() ||
      flow.execution_edges.size() != flow.execution_states.size()) return false;
  const auto count = static_cast<std::size_t>(last - first) + 1U;
  if (count > flow.execution_states.size()) return false;
  const auto inside = [&](int address) { return first <= address && address <= last; };
  for (const auto& entry : flow.external_entries)
    if (inside(entry.entry.address)) return false;

  std::vector<bool> reached(count, false);
  for (std::size_t i = 0; i < flow.execution_states.size(); ++i) {
    for (const auto& edge : flow.execution_edges[i]) {
      if (edge.target_state >= flow.execution_states.size()) return false;
      const int dest = flow.execution_states[edge.target_state].address;
      if (!inside(dest)) continue;
      if (edge.kind != PostLayoutExecutionEdgeKind::Fallthrough ||
          flow.execution_states[i].address != dest - 1) return false;
      reached[static_cast<std::size_t>(dest - first)] = true;
    }
  }
  return std::all_of(reached.begin(), reached.end(), [](bool seen) { return seen; });
}

}  // namespace mkpro::core
