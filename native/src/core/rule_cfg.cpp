#include "mkpro/core/source_effects.hpp"
#include "mkpro/core/rule_cfg.hpp"

#include "mkpro/core/parser.hpp"
#include "mkpro/core/state_banks.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace mkpro::core {

namespace {

constexpr const char* kMainRoutineName = "__main";

std::vector<std::string> sorted_vector(const std::set<std::string>& values) {
  return {values.begin(), values.end()};
}

void add_all(std::set<std::string>& target, const std::vector<std::string>& values) {
  target.insert(values.begin(), values.end());
}

void add_unique_successor(std::vector<int>& successors, int target) {
  if (std::find(successors.begin(), successors.end(), target) == successors.end())
    successors.push_back(target);
}

std::optional<Expression> parse_expression_safe(const std::string& text, int line) {
  try {
    return parse_expression(text, line);
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::vector<std::string> expression_uses(const V2Program& program, const Expression& expression) {
  return expression_access(expression, &program).live_uses();
}

std::vector<std::string> predicate_uses(const V2Program& program, const V2Predicate& predicate,
                                        int line) {
  return predicate_access(predicate, line, &program).live_uses();
}

struct Fragment {
  int entry = 0;
  std::vector<int> exits;
};

class Builder {
public:
  explicit Builder(V2Program& program) : program_(program) {}

  RuleCfg build() {
    routine_entry_[kMainRoutineName] = add(RuleCfgNode{});
    routine_exit_[kMainRoutineName] = add(RuleCfgNode{});
    for (V2Rule& rule : program_.rules) {
      routine_entry_[rule.name] = add(RuleCfgNode{});
      routine_exit_[rule.name] = add(RuleCfgNode{});
    }

    Fragment main = build_sequence(program_.body);
    link({routine_entry_.at(kMainRoutineName)}, main.entry);
    link(main.exits, routine_exit_.at(kMainRoutineName));

    for (V2Rule& rule : program_.rules) {
      Fragment body = build_sequence(rule.body);
      link({routine_entry_.at(rule.name)}, body.entry);
      link(body.exits, routine_exit_.at(rule.name));
    }

    return RuleCfg{
        .nodes = std::move(nodes_),
        .entry_node = routine_entry_.at(kMainRoutineName),
        .routine_entry = std::move(routine_entry_),
        .routine_exit = std::move(routine_exit_),
    };
  }

private:
  int add(RuleCfgNode node) {
    const int id = static_cast<int>(nodes_.size());
    node.id = id;
    nodes_.push_back(std::move(node));
    return id;
  }

  void link(const std::vector<int>& exits, int target) {
    for (const int exit : exits)
      add_unique_successor(nodes_.at(static_cast<std::size_t>(exit)).succ, target);
  }

  Fragment build_sequence(std::vector<V2Statement>& statements) {
    std::optional<int> entry;
    std::vector<int> pending;
    for (V2Statement& statement : statements) {
      Fragment fragment = build_statement(statement);
      if (!entry.has_value())
        entry = fragment.entry;
      else
        link(pending, fragment.entry);
      pending = std::move(fragment.exits);
    }
    if (!entry.has_value()) {
      const int nop = add(RuleCfgNode{});
      return Fragment{.entry = nop, .exits = {nop}};
    }
    return Fragment{.entry = *entry, .exits = pending};
  }

  Fragment build_statement(V2Statement& statement) {
    if (statement.is_loop_transfer()) {
      const auto& targets = loop_targets_.back();
      const int dest = statement.kind == "v2_break" ? targets.exit : targets.next;
      return Fragment{.entry = add(RuleCfgNode{.succ = {dest}})};
    }
    if (statement.kind == "v2_control_loop") {
      const int header = add(RuleCfgNode{});
      const int exit = add(RuleCfgNode{});
      int next = header;
      if (!statement.else_body.empty()) {
        const auto step = build_sequence(statement.else_body);
        link(step.exits, header);
        next = step.entry;
      }
      loop_targets_.push_back({exit, next});
      const auto actions = build_sequence(statement.then_body);
      loop_targets_.pop_back();
      const int test = statement.body.empty()
                           ? actions.entry
                           : build_condition(statement.body.front(), actions.entry, exit);
      link({header}, test);
      link(actions.exits, next);
      return Fragment{.entry = header, .exits = {exit}};
    }
    if (statement.kind == "v2_assign" || statement.kind == "v2_update")
      return build_assign(statement);
    if (statement.kind == "v2_read" && statement.target.has_value()) {
      const auto facts = statement_access(statement, &program_);
      const int node = add(RuleCfgNode{.defs = facts.definitions(), .uses = facts.live_uses(),
                                       .barrier = facts.barrier});
      return Fragment{.entry = node, .exits = {node}};
    }
    if (statement.kind == "v2_show" || statement.kind == "v2_stop" ||
        statement.kind == "v2_preview" || statement.kind == "v2_return") {
      return build_expression_call_statement(
          statement, RuleCfgNode{.uses = statement_access(statement, &program_).live_uses()});
    }
    if (statement.kind == "v2_invoke")
      return build_invoke(statement);
    if (statement.kind == "v2_raw") {
      const auto facts = statement_access(statement, &program_);
      return add_plain(RuleCfgNode{.defs = facts.definitions(), .uses = facts.live_uses(),
                                   .barrier = true});
    }
    if (statement.has_logical_condition()) {
      Fragment yes = build_sequence(statement.then_body);
      Fragment no = build_sequence(statement.else_body);
      const int test = build_condition(statement.body.front(), yes.entry, no.entry);
      if (statement.kind == "v2_logical_while")
        link(yes.exits, test);
      else
        no.exits.insert(no.exits.end(), yes.exits.begin(), yes.exits.end());
      return Fragment{.entry = test, .exits = std::move(no.exits)};
    }
    if (statement.kind == "v2_if")
      return build_if(statement);
    if (statement.kind == "v2_match")
      return build_match(statement);
    if (statement.kind == "v2_loop") {
      Fragment body = build_sequence(statement.body);
      link(body.exits, body.entry);
      return Fragment{.entry = body.entry, .exits = body.exits};
    }
    if (statement.kind == "v2_while")
      return build_while(statement);
    if (statement.kind == "v2_block")
      return build_sequence(statement.body);

    const int node = add(RuleCfgNode{.barrier = true});
    return Fragment{.entry = node, .exits = {node}};
  }

  Fragment build_assign(V2Statement& statement) {
    if (!statement.target.has_value() || !statement.expr.has_value()) {
      const int node = add(RuleCfgNode{.barrier = true});
      return Fragment{.entry = node, .exits = {node}};
    }
    const std::optional<Expression> target =
        parse_expression_safe(*statement.target, statement.line);
    const std::optional<Expression> expr = parse_expression_safe(*statement.expr, statement.line);
    if (!target.has_value() || !expr.has_value()) {
      const int node = add(RuleCfgNode{.barrier = true});
      return Fragment{.entry = node, .exits = {node}};
    }
    const auto facts = statement_access(statement, &program_);
    if (facts.barrier)
      return add_plain(RuleCfgNode{.barrier = true});
    auto write = build_expression_call_fragment(
        *expr, RuleCfgNode{
                   .defs = facts.definitions(),
                   .uses = facts.live_uses(),
                   .assign = target->kind == "identifier" ? &statement : nullptr,
               });
    if (target->index)
      write.entry = prepend_calls(*target->index, write.entry);
    return write;
  }

  Fragment build_expression_call_statement(V2Statement& statement, RuleCfgNode final_node) {
    if (statement.target.has_value()) {
      const std::optional<Expression> target =
          parse_expression_safe(*statement.target, statement.line);
      if (target.has_value())
        return build_expression_call_fragment(*target, std::move(final_node));
    }
    if (statement.expr.has_value()) {
      const std::optional<Expression> expr = parse_expression_safe(*statement.expr, statement.line);
      if (expr.has_value())
        return build_expression_call_fragment(*expr, std::move(final_node));
    }
    return add_plain(std::move(final_node));
  }

  Fragment build_expression_call_fragment(const Expression& expression, RuleCfgNode final_node) {
    const std::vector<std::string> calls = expression_access(expression).calls;
    if (calls.empty())
      return add_plain(std::move(final_node));

    const int entry = add(RuleCfgNode{.uses = expression_uses(program_, expression)});
    std::vector<int> exits{entry};
    for (const std::string& call : calls) {
      const auto callee_entry = routine_entry_.find(call);
      const auto callee_exit = routine_exit_.find(call);
      if (callee_entry == routine_entry_.end() || callee_exit == routine_exit_.end()) {
        const int barrier = add(RuleCfgNode{.barrier = true});
        link(exits, barrier);
        exits = {barrier};
        continue;
      }
      const int call_node = add(RuleCfgNode{.succ = {callee_entry->second}});
      link(exits, call_node);
      exits = {callee_exit->second};
    }

    const int final = add(std::move(final_node));
    link(exits, final);
    return Fragment{.entry = entry, .exits = {final}};
  }

  Fragment build_invoke(V2Statement& statement) {
    if (!statement.name.has_value()) {
      const int node = add(RuleCfgNode{.barrier = true});
      return Fragment{.entry = node, .exits = {node}};
    }
    const auto callee_entry = routine_entry_.find(*statement.name);
    const auto callee_exit = routine_exit_.find(*statement.name);
    if (callee_entry == routine_entry_.end() || callee_exit == routine_exit_.end()) {
      const int node = add(RuleCfgNode{.barrier = true});
      return Fragment{.entry = node, .exits = {node}};
    }
    std::vector<int> exits;
    std::optional<int> entry;
    if (!statement.args.empty()) {
      const V2Rule* rule = nullptr;
      for (const V2Rule& candidate : program_.rules) {
        if (candidate.name == *statement.name) {
          rule = &candidate;
          break;
        }
      }
      if (rule == nullptr || rule->params.size() != statement.args.size()) {
        const int node = add(RuleCfgNode{.barrier = true});
        return Fragment{.entry = node, .exits = {node}};
      }

      std::set<std::string> uses;
      std::vector<Expression> arguments;
      for (const std::string& arg : statement.args) {
        auto expression = parse_expression_safe(arg, statement.line);
        if (!expression.has_value()) {
          const int node = add(RuleCfgNode{.barrier = true});
          return Fragment{.entry = node, .exits = {node}};
        }
        add_all(uses, expression_uses(program_, *expression));
        arguments.push_back(std::move(*expression));
      }
      const int args_node =
          add(RuleCfgNode{.defs = rule->params, .uses = sorted_vector(uses)});
      entry = args_node;
      for (auto it = arguments.rbegin(); it != arguments.rend(); ++it)
        entry = prepend_calls(*it, *entry);
      exits = {args_node};
    }
    const int node = add(RuleCfgNode{.succ = {callee_entry->second}});
    if (!entry.has_value())
      entry = node;
    else
      link(exits, node);
    return Fragment{.entry = *entry, .exits = {callee_exit->second}};
  }

  int prepend_calls(const Expression& expression, int next) {
    if (expression_is_call_free(expression))
      return next;
    return build_expression_call_fragment(expression, RuleCfgNode{.succ = {next}}).entry;
  }

  int prepend_predicate_calls(const V2Statement& statement, int test) {
    if (!statement.predicate)
      return test;
    const auto& predicate = *statement.predicate;
    for (const auto* text : {&predicate.item, &predicate.right, &predicate.left}) {
      if (!text->empty()) {
        if (const auto expr = parse_expression_safe(*text, statement.line))
          test = prepend_calls(*expr, test);
      }
    }
    return test;
  }

  // Wire each operand to the next test or directly to the chosen arm. A
  // skipped call must not kill values that are live on the bypass edge.
  int build_condition(V2Statement& condition, int yes, int no) {
    if (condition.negated)
      std::swap(yes, no);
    if (!condition.predicate) {
      const bool conjunction = condition.op == "&&";
      int& next = conjunction ? yes : no;
      for (auto it = condition.body.rbegin(); it != condition.body.rend(); ++it)
        next = build_condition(*it, yes, no);
      return next;
    }
    const auto& predicate = *condition.predicate;
    int test = add(RuleCfgNode{.succ = {yes, no},
                               .uses = predicate_uses(program_, predicate, condition.line)});
    test = prepend_predicate_calls(condition, test);
    if (condition.body.empty())
      return test;
    auto prelude = build_sequence(condition.body);
    link(prelude.exits, test);
    return prelude.entry;
  }

  Fragment build_if(V2Statement& statement) {
    const int test =
        add(RuleCfgNode{.uses = statement.predicate.has_value()
                                    ? predicate_uses(program_, *statement.predicate, statement.line)
                                    : std::vector<std::string>{}});
    Fragment then_fragment = build_sequence(statement.then_body);
    link({test}, then_fragment.entry);
    std::vector<int> exits = then_fragment.exits;
    if (statement.has_else_body || !statement.else_body.empty()) {
      Fragment else_fragment = build_sequence(statement.else_body);
      link({test}, else_fragment.entry);
      exits.insert(exits.end(), else_fragment.exits.begin(), else_fragment.exits.end());
    } else {
      exits.push_back(test);
    }
    return Fragment{.entry = prepend_predicate_calls(statement, test), .exits = exits};
  }

  Fragment build_match(V2Statement& statement) {
    const auto facts = statement_access(statement, &program_);
    const int test = add(RuleCfgNode{.uses = facts.live_uses(), .barrier = facts.barrier});
    std::vector<int> exits;
    for (const V2MatchCase& match_case : statement.cases) {
      std::vector<V2Statement> empty;
      Fragment action =
          match_case.action == nullptr ? build_sequence(empty) : build_statement(*match_case.action);
      link({test}, action.entry);
      exits.insert(exits.end(), action.exits.begin(), action.exits.end());
    }
    if (statement.otherwise != nullptr) {
      Fragment action = build_statement(*statement.otherwise);
      link({test}, action.entry);
      exits.insert(exits.end(), action.exits.begin(), action.exits.end());
    } else {
      exits.push_back(test);
    }
    int entry = test;
    if (statement.expr) {
      if (const auto expr = parse_expression_safe(*statement.expr, statement.line))
        entry = prepend_calls(*expr, test);
    }
    return Fragment{.entry = entry, .exits = exits};
  }

  Fragment build_while(V2Statement& statement) {
    const int test =
        add(RuleCfgNode{.uses = statement.predicate.has_value()
                                    ? predicate_uses(program_, *statement.predicate, statement.line)
                                    : std::vector<std::string>{}});
    Fragment body = build_sequence(statement.body);
    link({test}, body.entry);
    const int entry = prepend_predicate_calls(statement, test);
    link(body.exits, entry);
    return Fragment{.entry = entry, .exits = {test}};
  }

  Fragment add_plain(RuleCfgNode node) {
    const int id = add(std::move(node));
    return Fragment{.entry = id, .exits = {id}};
  }

  V2Program& program_;
  struct LoopTargets {
    int exit;
    int next;
  };
  std::vector<LoopTargets> loop_targets_;
  std::vector<RuleCfgNode> nodes_;
  std::map<std::string, int> routine_entry_;
  std::map<std::string, int> routine_exit_;
};

} // namespace

void collect_expression_vars(const Expression& expression, std::set<std::string>& out) {
  for (const auto& name : expression_access(expression).reads)
    out.insert(name);
}

std::vector<std::string> expression_vars(const Expression& expression) {
  std::set<std::string> out;
  collect_expression_vars(expression, out);
  return sorted_vector(out);
}

bool expression_is_call_free(const Expression& expression) {
  if (expression.kind == "call")
    return false;
  if (expression.kind == "indexed")
    return expression.index == nullptr || expression_is_call_free(*expression.index);
  if (expression.kind == "unary")
    return expression.expr != nullptr && expression_is_call_free(*expression.expr);
  if (expression.kind == "binary") {
    return expression.left != nullptr && expression_is_call_free(*expression.left) &&
           expression.right != nullptr && expression_is_call_free(*expression.right);
  }
  return true;
}

RuleCfg build_rule_cfg(V2Program& program) {
  return Builder(program).build();
}

RuleCfgLiveness compute_rule_cfg_liveness(const RuleCfg& cfg) {
  std::set<std::string> all_vars;
  for (const RuleCfgNode& node : cfg.nodes) {
    all_vars.insert(node.defs.begin(), node.defs.end());
    all_vars.insert(node.uses.begin(), node.uses.end());
  }

  RuleCfgLiveness result{
      .live_in = std::vector<std::set<std::string>>(cfg.nodes.size()),
      .live_out = std::vector<std::set<std::string>>(cfg.nodes.size()),
  };
  bool changed = true;
  while (changed) {
    changed = false;
    for (int index = static_cast<int>(cfg.nodes.size()) - 1; index >= 0; --index) {
      const RuleCfgNode& node = cfg.nodes.at(static_cast<std::size_t>(index));
      std::set<std::string> next_out;
      for (const int successor : node.succ) {
        const std::set<std::string>& successor_in =
            result.live_in.at(static_cast<std::size_t>(successor));
        next_out.insert(successor_in.begin(), successor_in.end());
      }

      std::set<std::string> next_in =
          node.barrier ? all_vars : std::set<std::string>{node.uses.begin(), node.uses.end()};
      if (!node.barrier) {
        for (const std::string& name : next_out) {
          if (std::find(node.defs.begin(), node.defs.end(), name) == node.defs.end())
            next_in.insert(name);
        }
      }

      const std::size_t slot = static_cast<std::size_t>(index);
      if (next_in != result.live_in.at(slot) || next_out != result.live_out.at(slot)) {
        result.live_in.at(slot) = std::move(next_in);
        result.live_out.at(slot) = std::move(next_out);
        changed = true;
      }
    }
  }
  return result;
}

std::set<std::string> program_state_fields(const V2Program& program) {
  std::set<std::string> fields;
  for (const V2StateField& field : program.state) {
    const std::vector<std::string> names = storage_names_for_state_field(field);
    fields.insert(names.begin(), names.end());
  }
  return fields;
}

} // namespace mkpro::core
