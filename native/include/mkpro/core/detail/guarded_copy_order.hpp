#pragma once

#include "mkpro/core/ast.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace mkpro::core::detail {

// A guarded parallel transfer has no intrinsic order. Give allocation,
// helper discovery and the emitter the same representative. The next
// scalar-copy reads are *priority hints*, never a liveness proof: do not
// propagate values, delete a store, or move anything across the guard.
inline std::size_t canonicalize_guarded_copies(V2Program& program,
                                                std::size_t alternative = 0) {
  // A bounded neighbourhood, not a Cartesian product of unrelated arms.
  // Enumerate adjacent transpositions, including those with tied priorities.
  std::size_t alternatives = 0;
  using Block = std::vector<V2Statement>;
  using Uses = std::map<std::string, std::size_t>;
  std::set<std::string> scalars;
  for (const auto& field : program.state)
    if (!field.bank)
      scalars.insert(field.name);
  for (const auto& rule : program.rules)
    for (const auto& param : rule.params)
      scalars.erase(param);

  const auto copy = [&](const V2Statement& s) {
    return s.kind == "v2_assign" && s.target && s.expr &&
           scalars.contains(*s.target) && scalars.contains(*s.expr);
  };
  const auto schedule = [&](Block& arm, const Uses& next) {
    if (arm.empty())
      return false;
    std::set<std::string> destinations;
    for (const auto& s : arm)
      if (!copy(s) || !destinations.insert(*s.target).second)
        return false;
    for (const auto& s : arm)
      if (destinations.contains(*s.expr))
        return false;
    // All incoming values are unchanged throughout the arm, every store
    // has a different destination, and none of these expressions has effects.
    const auto priority = [&](const V2Statement& s) {
      const auto use = next.find(*s.target);
      return use == next.end() ? std::size_t{0} : use->second;
    };
    if (!next.empty())
      std::stable_sort(arm.begin(), arm.end(), [&](const auto& a, const auto& b) {
        return priority(a) > priority(b);
      });
    for (std::size_t i = 1; i < arm.size(); ++i)
      if (++alternatives == alternative)
        std::swap(arm[i - 1], arm[i]);
    return true;
  };

  const auto visit = [&](auto& self, Block& block, Uses next, std::size_t tick) -> void {
    for (auto it = block.rbegin(); it != block.rend(); ++it) {
      auto& stmt = *it;
      if (stmt.kind == "v2_if") {
        const bool left = schedule(stmt.then_body, next);
        const bool right = schedule(stmt.else_body, next);
        // Complement the equality predicate, not its operands or branches.
        // This leaves the number and order of predicate evaluations intact.
        if ((left || right) && stmt.negated && stmt.predicate &&
            stmt.predicate->kind == "v2_compare" &&
            (stmt.predicate->op == "!=" || stmt.predicate->op == "==")) {
          stmt.predicate->op = stmt.predicate->op == "!=" ? "==" : "!=";
          stmt.negated = false;
        }
      }
      for (auto* children : {&stmt.body, &stmt.then_body, &stmt.else_body})
        if (!children->empty())
          self(self, *children, next, tick);
      if (stmt.target)
        next.erase(*stmt.target);
      if (copy(stmt))
        next[*stmt.expr] = ++tick;
    }
  };
  visit(visit, program.body, {}, 0);
  for (auto& rule : program.rules)
    visit(visit, rule.body, {}, 0);
  return alternatives;
}

} // namespace mkpro::core::detail
