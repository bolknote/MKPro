#pragma once

#include "mkpro/core/feature_profile.hpp"
#include "mkpro/core/runtime_cost.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <utility>
#include <vector>

namespace mkpro::core::detail {

// Simulate both values of a normalized predicate. Only exact, nonnegative
// small integers are admitted. A second stack slot may be pushed and
// consumed, but no instruction can read below the predicate.
struct IndexStack {
  int x;
  int y = -1;
  bool entering = false;

  bool step(int op, int limit) {
    if (op >= 0 && op <= 9) {
      if (entering) {
        x = 10 * x + op;
      } else {
        if (y >= 0)
          return false;
        y = x;
        x = op;
        entering = true;
      }
    } else {
      entering = false;
      if (op == 0x15) {
        if (x > 1)
          return false;
        x = x == 0 ? 1 : 10;
      } else if (op == 0x22) {
        x *= x;
      } else {
        if (y < 0)
          return false;
        if (op == 0x14) {
          std::swap(x, y);
        } else {
          if (op == 0x10)
            x = y + x;
          else if (op == 0x11)
            x = y - x;
          else if (op == 0x12)
            x = y * x;
          else
            return false;
          y = -1;
        }
      }
    }
    return x >= 0 && x <= limit;
  }
};

struct PayloadIndexMap {
  int zero;
  int nonzero;
  std::vector<int> code;
  int cost;
};

// One short basic block: a direct transfer and one arithmetic cell.
// Search instructions, not a catalog of destination pairs. Rank by size,
// then ROM cost. The allocator still measures the entire relocated program.
inline std::vector<PayloadIndexMap> synthesize_payload_index_maps(FeatureProfile profile) {
  constexpr std::size_t budget = 3;
  const auto& costs = mk61_opcode_runtime_cost_centiseconds();
  const int limit = feature_profile_max_register_index(profile);
  const auto cheaper = [](const PayloadIndexMap& a, const PayloadIndexMap& b) {
    if (a.code.size() != b.code.size())
      return a.code.size() < b.code.size();
    if (a.cost != b.cost)
      return a.cost < b.cost;
    return a.code < b.code;
  };
  std::map<std::pair<int, int>, PayloadIndexMap> best;
  std::vector<int> code;
  const auto visit = [&](auto& self, IndexStack zero, IndexStack one, int cost) -> void {
    if (zero.y < 0 && one.y < 0 && zero.x != one.x) {
      const auto key = std::pair{zero.x, one.x};
      PayloadIndexMap plan{zero.x, one.x, code, cost};
      const auto it = best.find(key);
      if (it == best.end() || cheaper(plan, it->second))
        best.insert_or_assign(key, std::move(plan));
    }
    if (code.size() == budget)
      return;
    for (const int op : {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0x10, 0x11, 0x12, 0x14, 0x15, 0x22}) {
      auto a = zero;
      auto b = one;
      if (a.step(op, limit) && b.step(op, limit)) {
        code.push_back(op);
        self(self, a, b, cost + costs[static_cast<std::size_t>(op)]);
        code.pop_back();
      }
    }
  };
  visit(visit, IndexStack{0}, IndexStack{1}, 0);
  std::vector<PayloadIndexMap> plans;
  for (auto& entry : best)
    plans.push_back(std::move(entry.second));
  std::sort(plans.begin(), plans.end(), cheaper);
  return plans;
}

inline const std::vector<PayloadIndexMap>& payload_index_maps(FeatureProfile profile) {
  if (feature_profile_has_rf_register(profile)) {
    static const auto expanded = synthesize_payload_index_maps(FeatureProfile::Mk61SMiniExpanded);
    return expanded;
  }
  static const auto standard = synthesize_payload_index_maps(FeatureProfile::Standard);
  return standard;
}

}  // namespace mkpro::core::detail
