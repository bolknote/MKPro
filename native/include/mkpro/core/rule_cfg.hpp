#pragma once

#include "mkpro/core/ast.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace mkpro::core {

struct RuleCfgNode {
  int id = 0;
  std::vector<int> succ;
  std::vector<std::string> defs;
  std::vector<std::string> uses;
  V2Statement* assign = nullptr;
  bool barrier = false;
};

struct RuleCfg {
  std::vector<RuleCfgNode> nodes;
  int entry_node = 0;
  std::map<std::string, int> routine_entry;
  std::map<std::string, int> routine_exit;
};

struct RuleCfgLiveness {
  std::vector<std::set<std::string>> live_in;
  std::vector<std::set<std::string>> live_out;
};

void collect_expression_vars(const Expression& expression, std::set<std::string>& out);
std::vector<std::string> expression_vars(const Expression& expression);
bool expression_is_call_free(const Expression& expression);

bool expression_calls_any(const Expression& expression, const auto& names) {
  if (names.empty())
    return false;
  if (expression.kind == "call" && names.contains(expression.callee))
    return true;
  for (const auto* child :
       {&expression.index, &expression.expr, &expression.left, &expression.right}) {
    if (*child && expression_calls_any(**child, names))
      return true;
  }
  return std::any_of(expression.args.begin(), expression.args.end(),
                     [&](const Expression& arg) { return expression_calls_any(arg, names); });
}

RuleCfg build_rule_cfg(V2Program& program);
RuleCfgLiveness compute_rule_cfg_liveness(const RuleCfg& cfg);
std::set<std::string> program_state_fields(const V2Program& program);

} // namespace mkpro::core
