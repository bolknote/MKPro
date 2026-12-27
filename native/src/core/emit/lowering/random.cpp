#include "random.hpp"

#include "mkpro/core/constant_folder.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/statement_expressions.hpp"

#include <algorithm>
#include <cctype>

namespace mkpro::core::emit {
namespace {

std::string lower_ascii(std::string name) {
  std::transform(name.begin(), name.end(), name.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return name;
}

// Each draw explicitly restores the previous untruncated sample in Y. This
// breaks the repeated integer input responsible for the short К [x] cycle.
// A constant seed, an intervening write or even one unseeded draw is different.
bool has_continuous_feedback(const V2Program& program) {
  std::optional<std::string> seed;
  std::set<std::string> overwritten;
  bool safe = true;
  const auto inspect = [&](const V2Statement& s) {
    if (!safe)
      return;
    if (s.kind == "v2_assign" && s.target && s.expr &&
        s.expr->find("random") != std::string::npos) {
      const auto call = parse_expression(*s.expr, s.line);
      if (call.kind == "call" && call.callee == "random" && call.args.size() == 3 &&
          numeric_index_value(call.args[0]) == 0 &&
          numeric_index_value(call.args[1]).value_or(0) > 0 && call.args[2].kind == "identifier" &&
          call.args[2].name == *s.target && (!seed || *s.target == *seed)) {
        seed = *s.target;
        return;
      }
    }
    if (s.kind == "v2_raw")
      safe = false;
    if ((s.kind == "v2_assign" || s.kind == "v2_update" || s.kind == "v2_read") && s.target)
      overwritten.insert(*s.target);
    visit_statement_expressions(s, [&](const std::string& text, int line) {
      if (text.find('(') != std::string::npos)
        visit_expression_nodes(parse_expression(text, line), [&](const Expression& node) {
          if (node.kind == "call" && lower_ascii(node.callee) == "random")
            safe = false;
        });
    });
  };
  visit_statements(program.body, inspect);
  for (const auto& rule : program.rules) {
    overwritten.insert(rule.params.begin(), rule.params.end());
    visit_statements(rule.body, inspect);
  }
  return safe && seed && !overwritten.contains(*seed);
}

// Even a truncated draw can feed another К [x] and lock the MK-61
// generator. Track its origin through int(), including inside macros.
bool from_draw(const Expression& e, const std::set<std::string>& values,
               const std::set<std::string>& results) {
  if (e.kind == "identifier")
    return values.contains(e.name);
  if (e.kind == "indexed") {
    const auto element = indexed_setup_storage_name(e);
    return values.contains(bank_member_key(e.base, e.field)) || (element && values.contains(*element));
  }
  if (e.kind == "call") {
    if (results.contains(e.callee))
      return true;
    const auto name = lower_ascii(e.callee);
    if (name == "random")
      return e.args.size() <= 3;
    if (name == "read" || name == "entered")
      return false;
  }
  const auto contains = [&](const Expression& sub) { return from_draw(sub, values, results); };
  return (e.expr && contains(*e.expr)) || (e.left && contains(*e.left)) ||
         (e.right && contains(*e.right)) || std::any_of(e.args.begin(), e.args.end(), contains);
}

} // namespace

// At a statement boundary a single unconditionally evaluated draw can
// be separated from its known value. Never pull it out of a short circuit.
std::optional<std::string> singleton_draw_result(const Expression& expression,
                                                 const V2Program* resumable) {
  unsigned draws = 0;
  auto substitute = [&](auto& self, Expression& e) -> bool {
    if (e.kind == "number")
      return true;
    if (e.kind == "call") {
      if (e.callee != "int" || e.args.size() != 1 || e.args[0].kind != "call" ||
          e.args[0].callee != "random" || !e.args[0].args.empty() || ++draws > 1)
        return false;
      e = Expression{.kind = "number", .raw = "0"};
      return true;
    }
    if ((e.kind != "binary" && e.kind != "unary") || e.op == "&&" || e.op == "||")
      return false;
    for (auto* child : {&e.left, &e.right, &e.expr}) {
      if (!*child)
        continue;
      *child = std::make_shared<Expression>(**child);
      if (!self(self, **child))
        return false;
    }
    return true;
  };
  auto value = expression;
  if (!substitute(substitute, value) || draws != 1)
    return std::nullopt;

  // К СЧ depends on Y. A different sequence of pushes for the known
  // result can change a later draw, even if the draw count is unchanged.
  if (resumable) {
    unsigned calls = 0;
    const auto count = [&](const V2Statement& statement) {
      if (statement.kind == "v2_raw")
        calls = 2;
      visit_statement_expressions(statement, [&](const std::string& text, int line) {
        if (calls > 1 || text.find('(') == std::string::npos)
          return;
        visit_expression_nodes(parse_expression(text, line), [&](const Expression& node) {
          if (node.kind == "call" && lower_ascii(node.callee) == "random")
            ++calls;
        });
      });
    };
    visit_statements(resumable->body, count);
    for (const auto& rule : resumable->rules)
      visit_statements(rule.body, count);
    if (calls != 1)
      return std::nullopt;
  }
  if (const auto folded = fold_numeric_constant(value, {}))
    return expression_source(*folded);
  return std::nullopt;
}

bool random_operand(const LoweringContext& context, const Expression& expression) {
  return from_draw(expression, context.random_values, context.random_results);
}

void collect_random_origins(LoweringContext& context, const V2Program& program) {
  if (has_continuous_feedback(program))
    return;
  // Collect after call lifting so generated temporaries are ordinary bindings.
  // Each assignment, parameter and return adds a possible source. Iterate to
  // a fixed point to cover loops, forward calls and tail recursion.
  std::map<std::string, const V2Rule*> rules;
  for (const auto& rule : program.rules)
    rules.emplace(rule.name, &rule);
  // Constant indices have already become scalar names. A dynamic write can
  // reach any of those names, while a dynamic read sees their union.
  std::map<std::string, std::string> element_bank;
  for (const auto& field : program.state)
    if (field.bank)
      for (long long i = field.bank->min; i <= field.bank->max; ++i)
        element_bank.emplace(state_bank_element_name(field, static_cast<int>(i)),
                             state_bank_key(field));
  std::vector<std::pair<std::string, Expression>> writes, returns;
  const auto pass = [&](const std::string& name, const auto& argument) {
    if (const auto it = rules.find(name); it != rules.end()) {
      const auto& params = it->second->params;
      for (std::size_t i = 0; i < params.size(); ++i)
        writes.emplace_back(params[i], argument(i));
    }
  };
  const auto scan = [&](const auto& statements, const std::string& fn) {
    visit_statements(statements, [&](const V2Statement& s) {
      if (s.kind == "v2_invoke" && s.name)
        pass(*s.name, [&](std::size_t i) { return parse_expression(s.args.at(i), s.line); });
      if ((s.kind == "v2_assign" || s.kind == "v2_update") && s.target && s.expr) {
        const auto target = parse_expression(*s.target, s.line);
        const auto expr = parse_expression(*s.expr, s.line);
        if (target.kind == "indexed") {
          const auto key = bank_member_key(target.base, target.field);
          for (const auto& [element, bank] : element_bank)
            if (bank == key)
              writes.emplace_back(element, expr);
        } else {
          writes.emplace_back(target.name, expr);
        }
      }
      if (s.kind == "v2_return" && s.expr)
        returns.emplace_back(fn, parse_expression(*s.expr, s.line));
      if (rules.empty())
        return;
      visit_statement_expressions(s, [&](const std::string& text, int line) {
        if (text.find('(') == std::string::npos)
          return;
        visit_expression_nodes(parse_expression(text, line), [&](const Expression& node) {
          if (node.kind == "call")
            pass(node.callee, [&](std::size_t i) { return node.args.at(i); });
        });
      });
    });
  };
  scan(program.body, {});
  for (const auto& rule : program.rules)
    scan(rule.body, rule.name);
  std::size_t previous;
  do {
    previous = context.random_values.size() + context.random_results.size();
    for (const auto& [name, expr] : writes) {
      if (!random_operand(context, expr))
        continue;
      context.random_values.insert(name);
      if (const auto it = element_bank.find(name); it != element_bank.end())
        context.random_values.insert(it->second);
    }
    for (const auto& [name, expr] : returns)
      if (random_operand(context, expr))
        context.random_results.insert(name);
  } while (previous != context.random_values.size() + context.random_results.size());
}

void RandomBlockOrigins::enter(std::size_t index) {
  if (context_.random_values.empty())
    return;
  // Include statements already consumed by a fused lowering, e.g. pause/read.
  for (; next_ <= index; ++next_) {
    const auto& s = statements_[next_];
    bool barrier = s.kind != "v2_read" && s.kind != "v2_assign" && s.kind != "v2_update" &&
                   s.kind != "v2_show" && s.kind != "v2_stop" && s.kind != "v2_return";
    if (!barrier && !context_.rules.empty()) {
      visit_statement_expressions(s, [&](const std::string& text, int line) {
        if (text.find('(') != std::string::npos)
          visit_expression_nodes(parse_expression(text, line), [&](const Expression& node) {
            if (node.kind == "call" && context_.rules.contains(node.callee))
              barrier = true;
          });
      });
    }
    if (barrier || (s.target && s.target->find('[') != std::string::npos &&
                    (s.kind == "v2_update" || s.kind == "v2_assign"))) {
      reaching_ = context_.random_values;
      continue;
    }
    // Read the RHS with the previous origins. Only a complete assignment
    // overwrites a draw. A compound update also reads the old destination.
    if (next_ == index) {
      if (index > 0) {
        const auto& prev = statements_[index - 1];
        if (prev.kind == "v2_assign" && prev.target && prev.expr &&
            reaching_.contains(*prev.target)) {
          context_.preceding_draw = &prev;
          // Plain copies keep the roll in X. Follow only consecutive
          // assignments so a write or an intervening operation ends the proof.
          const V2Statement* origin = &prev;
          for (std::size_t n = index - 1; n > 0; --n) {
            const auto& source = statements_[n - 1];
            if (source.kind != "v2_assign" || !source.target || !source.expr ||
                *origin->expr != *source.target)
              break;
            origin = &source;
          }
          if (origin != &prev && from_draw(parse_expression(*origin->expr, origin->line), {}, {})) {
            copied_draw_ = *origin;
            copied_draw_->target = prev.target;
            context_.preceding_draw = &*copied_draw_;
          }
        }
      }
      reaching_.swap(context_.random_values);
      active_ = true;
      return;
    }
    if (!s.target || !context_.random_values.contains(*s.target))
      continue;
    if (s.kind == "v2_read")
      reaching_.erase(*s.target);
    if ((s.kind == "v2_assign" || s.kind == "v2_update") && s.expr) {
      if (from_draw(parse_expression(*s.expr, s.line), reaching_, context_.random_results))
        reaching_.insert(*s.target);
      else if (s.kind == "v2_assign")
        reaching_.erase(*s.target);
    }
  }
}

void RandomBlockOrigins::leave() {
  if (active_) {
    context_.preceding_draw = nullptr;
    reaching_.swap(context_.random_values);
    active_ = false;
  }
}

bool random_setup_operand(const Expression& expression,
                          const std::vector<PreloadReport>& preloads) {
  std::set<std::string> draws;
  for (const auto& preload : preloads) {
    if (!preload.setup_target_name || !preload.setup_expression)
      continue;
    const auto init = parse_expression(preload.setup_expression_text.value_or(preload.value),
                                       preload.setup_source_line.value_or(0));
    if (from_draw(init, draws, {}))
      draws.insert(*preload.setup_target_name);
  }
  return from_draw(expression, draws, {});
}

} // namespace mkpro::core::emit
