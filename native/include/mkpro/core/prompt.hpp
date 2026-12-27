#pragma once

#include "mkpro/core/ast.hpp"

#include <algorithm>
#include <set>

namespace mkpro::core {

// Fusion is permitted only at a source join with a prompt on every arm.
inline bool ends_in_prompt(const V2Program* program, const V2Statement& statement,
                           std::set<std::string>& visiting) {
  if (statement.prompt_barrier)
    return false;
  if (statement.kind == "v2_show")
    return true;
  const auto ends = [&](const std::vector<V2Statement>& block) {
    return !block.empty() && ends_in_prompt(program, block.back(), visiting);
  };
  if (statement.kind == "v2_block")
    return ends(statement.body);
  if (statement.kind == "v2_if" || statement.kind == "v2_logical_if")
    return ends(statement.then_body) && ends(statement.else_body);
  if (statement.kind == "v2_match") {
    return statement.otherwise && ends_in_prompt(program, *statement.otherwise, visiting) &&
           std::ranges::all_of(statement.cases, [&](const V2MatchCase& branch) {
             return branch.action && ends_in_prompt(program, *branch.action, visiting);
           });
  }
  if (statement.kind != "v2_invoke" || !statement.name)
    return false;
  if (!program)
    return false;
  const auto rule = std::ranges::find(program->rules, *statement.name, &V2Rule::name);
  if (rule == program->rules.end() || !visiting.insert(*statement.name).second)
    return false;
  const bool result = ends(rule->body);
  visiting.erase(*statement.name);
  return result;
}

inline bool ends_in_prompt(const V2Program* program, const V2Statement& statement) {
  std::set<std::string> visiting;
  return ends_in_prompt(program, statement, visiting);
}

}  // namespace mkpro::core
