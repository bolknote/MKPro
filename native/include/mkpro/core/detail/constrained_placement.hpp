#pragma once

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

namespace mkpro::core::detail {

// A constraint on any command in an indivisible chain is a constraint
// on the chain's start. Multiple references to it intersect, never replace,
// earlier constraints (in particular formal PC and external entry pins).
struct PlacementWindow {
  int width;
  int first = 0;
  int last = std::numeric_limits<int>::max();

  bool constrain(int offset, int lower, int upper) {
    if (offset < 0 || offset >= width || upper < offset) return false;
    first = std::max(first, std::max(lower, 0) - offset);
    last = std::min(last, upper - offset);
    return first <= last;
  }
};

// Visit only feasible whole-chain orders, in the same lexicographic order
// as permutation enumeration. Count prefixes, not the number of chains:
// a tightly pinned long listing can be cheaper than a small free one.
template<class Accept>
bool visit_chain_placements(const std::vector<PlacementWindow>& windows,
                            std::size_t& remaining, Accept&& accept) {
  const auto count = windows.size();
  int cells = 0;
  for (const auto& w : windows) {
    if (w.width <= 0 || w.first > w.last || w.width > std::numeric_limits<int>::max() - cells)
      return false;
    cells += w.width;
  }
  for (const auto& w : windows)
    if (w.first > cells - w.width) return false;

  std::vector<std::size_t> order(count);
  std::vector<int> start(count, -1);
  const auto visit = [&](auto&& self, std::size_t depth, int pc) -> bool {
    if (!remaining) return false;
    --remaining;
    if (depth == count) return accept(std::as_const(order), std::as_const(start));
    for (std::size_t i = 0; i < count && remaining; ++i) {
      const auto& w = windows[i];
      if (start[i] >= 0 || pc < w.first || pc > w.last) continue;
      const int next = pc + w.width;
      // Do not cover another chain's last possible start.
      bool blocked = false;
      for (std::size_t k = 0; k < count; ++k)
        if (k != i && start[k] < 0 && next > windows[k].last) {
          blocked = true;
          break;
        }
      if (blocked) continue;
      start[i] = pc;
      order[depth] = i;
      if (self(self, depth + 1, next)) return true;
      start[i] = -1;
    }
    return false;
  };
  return count && visit(visit, 0, 0);
}

// A group can use a home only when the caller can produce a certified
// word for that edge. A perfect matching is necessary, not sufficient:
// a complete assignment is still subject to the caller's final proofs.
template<class Accept>
bool visit_home_assignments(const std::vector<std::vector<bool>>& allowed, Accept&& accept) {
  const auto n = allowed.size();
  for (const auto& row : allowed)
    if (row.size() != n) return false;
  std::vector<std::size_t> chosen(n);
  std::vector<bool> used(n);
  const auto feasible = [&](std::size_t first) {
    std::vector<std::size_t> owner(n, n), seen(n, n);
    for (std::size_t row = first; row < n; ++row) {
      const auto augment = [&](auto&& self, std::size_t group) -> bool {
        for (std::size_t h = 0; h < n; ++h) {
          if (used[h] || seen[h] == row || !allowed[group][h]) continue;
          seen[h] = row;
          if (owner[h] == n || self(self, owner[h])) {
            owner[h] = group;
            return true;
          }
        }
        return false;
      };
      if (!augment(augment, row)) return false;
    }
    return true;
  };
  const auto visit = [&](auto&& self, std::size_t group) -> bool {
    if (group == n) return accept(std::as_const(chosen));
    if (!feasible(group)) return false;
    for (std::size_t h = 0; h < n; ++h) {
      if (used[h] || !allowed[group][h]) continue;
      used[h] = true;
      chosen[group] = h;
      if (self(self, group + 1)) return true;
      used[h] = false;
    }
    return false;
  };
  return n && visit(visit, 0);
}

} // namespace mkpro::core::detail
