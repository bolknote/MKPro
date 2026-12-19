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
struct GuardedExchange {
  std::size_t id;
  std::size_t position;
  bool groups_reads;
  bool readback;
};

// Visit one exchange per arm before spending another round on a long arm.
// Do not use enumeration order as a cutoff: an allocation win need not have
// a local saving, so even exchanges tied on both hints get a layout trial.
inline void order_guarded_exchanges(std::vector<GuardedExchange>& choices) {
  std::stable_sort(choices.begin(), choices.end(), [](const auto& a, const auto& b) {
    if (a.position != b.position) return a.position < b.position;
    if (a.groups_reads != b.groups_reads) return a.groups_reads;
    return a.readback && !b.readback;
  });
}

inline std::size_t canonicalize_guarded_copies(
    V2Program& program, std::size_t alternative = 0,
    std::vector<GuardedExchange>* choices = nullptr) {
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
    std::size_t selected = 0;
    for (std::size_t i = 1; i < arm.size(); ++i) {
      ++alternatives;
      if (choices) {
        const auto& left = arm[i - 1];
        const auto& right = arm[i];
        const bool groups_reads = left.expr != right.expr &&
            ((i > 1 && arm[i - 2].expr == right.expr) ||
             (i + 1 < arm.size() && arm[i + 1].expr == left.expr));
        choices->push_back({alternatives, i, groups_reads, priority(left) != priority(right)});
      }
      if (alternatives == alternative) selected = i;
    }
    if (selected)
      std::swap(arm[selected - 1], arm[selected]);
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
