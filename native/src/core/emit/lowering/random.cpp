#include "random.hpp"
#include "mkpro/core/integer_bounds.hpp"
#include "mkpro/core/emit/lowering/expr.hpp"
#include "mkpro/core/v2_const.hpp"

#include <cmath>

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
enum class Origin { Draw, Input };
bool from_origin(const Expression& e, const std::set<std::string>& values,
                 const std::set<std::string>& results, Origin origin) {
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
      return origin == Origin::Draw && e.args.size() <= 3;
    if (name == "read" || name == "entered")
      return origin == Origin::Input && name == "read";
    if (origin == Origin::Input && (name == "int" || name == "sign"))
      return false;
  }
  const auto contains = [&](const Expression& sub) { return from_origin(sub, values, results, origin); };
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
  return from_origin(expression, context.random_values, context.random_results, Origin::Draw);
}

void collect_operand_origins(LoweringContext& context, const V2Program& program) {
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
  const auto pass = [&](const std::string& name, std::size_t count, const auto& argument) {
    if (const auto it = rules.find(name); it != rules.end()) {
      const auto& params = it->second->params;
      // Lowered calls can already pass a parameter in X. Only explicit
      // arguments are available here. Their lifted stores are scanned below.
      for (std::size_t i = 0; i < std::min(params.size(), count); ++i)
        writes.emplace_back(params[i], argument(i));
    }
  };
  const auto scan = [&](const auto& statements, const std::string& fn) {
    visit_statements(statements, [&](const V2Statement& s) {
      if (s.kind == "v2_read" && s.target)
        writes.emplace_back(*s.target, Expression{.kind = "call", .callee = "read"});
      if (s.kind == "v2_invoke" && s.name)
        pass(*s.name, s.args.size(),
             [&](std::size_t i) { return parse_expression(s.args.at(i), s.line); });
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
            pass(node.callee, node.args.size(), [&](std::size_t i) { return node.args.at(i); });
        });
      });
    });
  };
  scan(program.body, {});
  for (const auto& rule : program.rules)
    scan(rule.body, rule.name);
  const auto propagate = [&](auto& values, auto& results, Origin origin) {
    std::size_t previous;
    do {
      previous = values.size() + results.size();
      for (const auto& [name, expr] : writes) {
        if (!from_origin(expr, values, results, origin))
          continue;
        values.insert(name);
        if (const auto it = element_bank.find(name); it != element_bank.end())
          values.insert(it->second);
      }
      for (const auto& [name, expr] : returns)
        if (from_origin(expr, values, results, origin))
          results.insert(name);
    } while (previous != values.size() + results.size());
  };
  if (!has_continuous_feedback(program))
    propagate(context.random_values, context.random_results, Origin::Draw);
  propagate(context.input_values, context.input_results, Origin::Input);
}

namespace {

bool full_input_range(const Expression& e, const LoweringContext& context) {
  if (const auto n = numeric_value_of_expression(e, context.constants))
    return *n != 0 && std::abs(*n) < 1;
  // A read can invalidate a counter's interval without making the input
  // fractional. Integral steps cannot introduce a hidden negative order.
  return from_origin(e, context.input_values, context.input_results, Origin::Input) &&
         !runtime_integer_bounds(e, context) && !integral_steps_only(context, e);
}

} // namespace

bool needs_quotient_guard(const Expression& dividend, std::optional<double> divisor,
                          const LoweringContext& context) {
  // Decimal input has order >= -99. A shift by one digit is still
  // handled by the ROM. A nonzero integer divided by any input is safe.
  if (divisor && std::abs(*divisor) <= 10) {
    // A previous shift can already have used up the extra decade.
    if (dividend.op == "/" && dividend.right && dividend.left) {
      if (const auto d = numeric_value_of_expression(*dividend.right, context.constants))
        return needs_quotient_guard(*dividend.left, *d * *divisor, context);
    }
    if (dividend.op == "*" && dividend.left && dividend.right) {
      for (const auto& factor : {dividend.left, dividend.right}) {
        if (const auto n = numeric_value_of_expression(*factor, context.constants); n && *n != 0)
          return needs_quotient_guard(*(factor == dividend.left ? dividend.right : dividend.left),
                                      *divisor / *n, context);
      }
    }
    return needs_part_guard(dividend, context);
  }
  if (divisor)
    if (const auto n = numeric_value_of_expression(dividend, context.constants))
      return *n != 0 && std::abs(*n) < 1e-100 * std::abs(*divisor);
  return full_input_range(dividend, context);
}

bool needs_part_guard(const Expression& e, const LoweringContext& context) {
  if (e.kind == "unary" && e.expr && e.op == "-")
    return needs_part_guard(*e.expr, context);
  if (e.kind == "call" && !context.rules.contains(e.callee)) {
    // frac retains its argument for |x| < 1. In particular digit_at()
    // multiplies that fraction by ten before a second decimal split.
    if ((e.callee == "abs" || e.callee == "frac") && e.args.size() == 1)
      return needs_part_guard(e.args.front(), context);
    if ((e.callee == "sqr" && e.args.size() == 1) ||
        (e.callee == "pow" && e.args.size() == 2 &&
         numeric_value_of_expression(e.args[1], context.constants).value_or(0) >= 2))
      return full_input_range(e.args.front(), context);
  }
  if (!e.left || !e.right)
    return false;
  if (e.op == "/")
    return needs_quotient_guard(*e.left, numeric_value_of_expression(*e.right, context.constants),
                                context);
  if (e.op != "*")
    return false;
  for (const auto& factor : {e.left, e.right}) {
    const auto n = numeric_value_of_expression(*factor, context.constants);
    if (n && *n != 0)
      return needs_quotient_guard(*(factor == e.left ? e.right : e.left), 1.0 / *n, context);
  }
  return full_input_range(*e.left, context) && full_input_range(*e.right, context);
}

// К max and a spill lose order -100, one decade earlier than К {x}.
// Distinguish the two consumers without lengthening ordinary decimal splits.
bool needs_extremum_guard(const Expression& e, const LoweringContext& context) {
  if (needs_part_guard(e, context))
    return true;
  if (e.kind == "unary" && e.expr && e.op == "-")
    return needs_extremum_guard(*e.expr, context);
  if (e.kind == "call" && !context.rules.contains(e.callee) && e.args.size() == 1 &&
      (e.callee == "abs" || e.callee == "frac"))
    return needs_extremum_guard(e.args.front(), context);
  if (!e.left || !e.right)
    return false;
  if (e.op == "/")
    return std::abs(numeric_value_of_expression(*e.right, context.constants).value_or(0)) > 1 &&
           full_input_range(*e.left, context);
  if (e.op == "*")
    for (const auto& factor : {e.left, e.right}) {
      const auto n = numeric_value_of_expression(*factor, context.constants);
      if (n && *n != 0 && std::abs(*n) < 1)
        return full_input_range(*(factor == e.left ? e.right : e.left), context);
    }
  return false;
}

void emit_decimal_part(MachineEmitter& emitter, bool fraction, bool protect_random, bool guard,
                       const std::string& comment, std::optional<int> line) {
  const auto ordinary = [&] {
    if (!fraction && protect_random)
      emit_random_integer(emitter, line);
    else
      emitter.emit_op(fraction ? 0x35 : 0x34, fraction ? "К {x}" : "К [x]", comment, line);
  };
  if (!guard) {
    ordinary();
    return;
  }
  // Below 1E-100 the MK-61 interprets a hidden negative order as a
  // large positive one in both К [x] and К {x}. Compare the magnitude
  // before splitting, keeping the unrounded operand in Y, never memory.
  const auto normal = emitter.fresh_label("part_normal");
  const auto done = emitter.fresh_label("part_done");
  const auto restore = [&] {
    emitter.emit_op(0x0d, "Cx", "discard magnitude test", line);
    emitter.emit_op(0x10, "+", "restore original operand", line);
  };
  emitter.emit_op(0x0e, "В↑", "preserve operand of decimal part", line);
  emitter.items.back().roles.push_back("preserve-dependent-current-x");
  emitter.emit_op(0x31, "К |x|", "decimal part magnitude", line);
  emitter.emit_number("1");
  emitter.emit_op(0x11, "-", "compare magnitude with one", line);
  emitter.emit_jump(0x5c, "F x<0", normal, "ordinary decimal part");
  restore();
  if (!fraction)
    emitter.emit_op(0x0d, "Cx", "integer part below one", line);
  emitter.emit_jump(0x51, "БП", done, "small decimal part");
  emitter.emit_label(normal, {.hidden = true});
  restore();
  ordinary();
  emitter.emit_label(done, {.hidden = true});
}

void emit_unary_transform(LoweringContext& context, const Expression& operand, int opcode,
                          const std::string& mnemonic, const std::string& comment,
                          std::optional<int> line) {
  if (opcode == 0x34 || opcode == 0x35)
    emit_decimal_part(context.emitter, opcode == 0x35, random_operand(context, operand),
                      needs_part_guard(operand, context), comment, line);
  else
    context.emitter.emit_op(opcode, mnemonic, comment, line);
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
            (reaching_.contains(*prev.target) ||
             (prev.target->find('[') != std::string::npos &&
              preceding_roll(context_.program, statements_, index)))) {
          context_.preceding_draw = &prev;
          if (auto roll = preceding_roll(context_.program, statements_, index)) {
            copied_draw_ = prev;
            copied_draw_->expr = expression_source(*roll);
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
      if (from_origin(parse_expression(*s.expr, s.line), reaching_, context_.random_results, Origin::Draw))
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
    if (from_origin(init, draws, {}, Origin::Draw))
      draws.insert(*preload.setup_target_name);
  }
  return from_origin(expression, draws, {}, Origin::Draw);
}

} // namespace mkpro::core::emit
