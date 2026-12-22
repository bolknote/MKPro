#include "mkpro/core/emit/lowering/expr.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::tests {

namespace {

Expression number_expr(std::string raw) {
  Expression expression;
  expression.kind = "number";
  expression.raw = std::move(raw);
  return expression;
}

Expression identifier_expr(std::string name) {
  Expression expression;
  expression.kind = "identifier";
  expression.name = std::move(name);
  return expression;
}

Expression indexed_expr(std::string base, std::optional<std::string> field, Expression index) {
  Expression expression;
  expression.kind = "indexed";
  expression.base = std::move(base);
  expression.field = std::move(field);
  expression.index = std::make_unique<Expression>(std::move(index));
  return expression;
}

Expression unary_minus_expr(Expression inner) {
  Expression expression;
  expression.kind = "unary";
  expression.op = "-";
  expression.expr = std::make_unique<Expression>(std::move(inner));
  return expression;
}

Expression binary_expr(Expression left, std::string op, Expression right) {
  Expression expression;
  expression.kind = "binary";
  expression.op = std::move(op);
  expression.left = std::make_unique<Expression>(std::move(left));
  expression.right = std::make_unique<Expression>(std::move(right));
  return expression;
}

Expression call_expr(std::string callee, std::vector<Expression> args = {}) {
  Expression expression;
  expression.kind = "call";
  expression.callee = std::move(callee);
  expression.args = std::move(args);
  return expression;
}

bool contains_identifier(const Expression& expression, const std::string& name) {
  if (expression.kind == "identifier")
    return expression.name == name;
  if (expression.expr != nullptr && contains_identifier(*expression.expr, name))
    return true;
  if (expression.left != nullptr && contains_identifier(*expression.left, name))
    return true;
  if (expression.right != nullptr && contains_identifier(*expression.right, name))
    return true;
  for (const Expression& arg : expression.args) {
    if (contains_identifier(arg, name))
      return true;
  }
  return false;
}

struct ExpressionHarness {
  LoweringContext context;
  std::function<bool(const Expression&)> lower;
  bool allow_constant_fold = true;
  core::emit::ExpressionEmitApi api;

  ExpressionHarness()
      : api{.emitter = context.emitter,
            .emit_recall =
                [&](const std::string& name) {
                  context.emitter.emit_op(0x60, "П->X " + name, "recall " + name);
                  context.emitter.current_x_variable = name;
                  context.emitter.current_x_expression.reset();
                  context.emitter.current_x_aliases.clear();
                  context.emitter.current_x_aliases.insert(name);
                },
            .lower_expression_to_x =
                [&](const Expression& expression) { return lower(expression); },
            .lower_expression_to_x_no_constant_fold =
                [&](const Expression& expression) {
                  const bool previous = allow_constant_fold;
                  allow_constant_fold = false;
                  const bool result = lower(expression);
                  allow_constant_fold = previous;
                  return result;
                },
            .emit_store =
                [&](const std::string& name, std::string comment) {
                  context.emitter.emit_op(0x40, "X->П " + name, std::move(comment));
                  context.emitter.current_x_variable = name;
                  context.emitter.current_x_expression.reset();
                  context.emitter.current_x_aliases.clear();
                  context.emitter.current_x_aliases.insert(name);
                },
            .lower_call_to_x = [&](const Expression&) { return false; },
            .expression_contains_identifier =
                [&](const Expression& expression, const std::string& name) {
                  return contains_identifier(expression, name);
                },
            .x_holds_expression =
                [&](const Expression& expression) {
                  return context.emitter.current_x_expression != nullptr &&
                         expression_to_json(*context.emitter.current_x_expression) ==
                             expression_to_json(expression);
                },
            .ensure_hidden_register = [&](const std::string&) { return true; },
	            .emit_number_or_preload =
	                [&](const std::string& value, std::optional<std::string> comment,
	                    std::optional<int> source_line,
	                    std::optional<CellRole> proof_role) {
	                  if (const auto preload = context.preloaded_numbers.find(value);
	                      preload != context.preloaded_numbers.end()) {
	                    context.emitter.emit_op(0x60, "П->X " + preload->second,
	                                            comment.value_or("preload const " + value));
	                    return;
	                  }
	                  context.emitter.emit_number(value);
	                  if (comment.has_value() && !context.emitter.items.empty())
	                    context.emitter.items.back().comment = std::move(*comment);
	                  (void)source_line;
	                  (void)proof_role;
	                }} {
    lower = [&](const Expression& expression) {
      const std::optional<bool> result =
          core::emit::lower_basic_expression_to_x(api, context, expression);
      if (result.has_value())
        return *result;
      if (expression.kind == "binary")
        return core::emit::lower_binary_expression_to_x(api, context, expression,
                                                       allow_constant_fold);
      if (expression.kind == "indexed") {
        context.emitter.emit_op(0x60, "П->X " + expression.base,
                                "indexed recall " + expression.base);
        return true;
      }
      if (expression.kind == "call") {
        const std::optional<bool> call_result =
            core::emit::lower_calculator_builtin_call_to_x(api, context, expression);
        return call_result.value_or(false);
      }
      return false;
    };
  }
};

} // namespace

void expression_lowering_helpers_match_typescript_contract() {
  {
    ExpressionHarness harness;
    require(harness.lower(number_expr("12")), "number expression should lower");
    require(harness.context.emitter.items.size() == 2,
            "number expression should emit digit entry steps");
    require(harness.context.emitter.items.at(0).opcode == 0x01,
            "number expression should emit first digit");
    require(harness.context.emitter.items.at(1).opcode == 0x02,
            "number expression should emit second digit");
  }

  {
    ExpressionHarness harness;
    harness.context.preloaded_numbers["10"] = "__const_10";
    require(harness.lower(number_expr("10")), "preloaded number should lower");
    require(harness.context.emitter.items.size() == 1, "preloaded number should use one recall");
    require(harness.context.emitter.items.back().comment == "preload const 10",
            "preloaded number should preserve preload comment");
  }

  {
    ExpressionHarness harness;
    harness.context.emitter.current_x_variable = "score";
    require(harness.lower(identifier_expr("score")), "current-X identifier should lower");
    require(harness.context.emitter.items.empty(), "current-X identifier should emit nothing");
  }

  {
    ExpressionHarness harness;
    harness.context.emitter.current_x_variable = "score";
    require(harness.lower(call_expr("abs", {identifier_expr("score")})),
            "current-X unary call should lower");
    require(harness.context.emitter.items.size() == 1,
            "current-X unary call should emit the unary opcode");
    require(harness.context.emitter.items.back().opcode == 0x31,
            "current-X unary call should emit abs opcode");
    require(harness.context.emitter.items.back().comment == "current-X abs",
            "current-X unary call should preserve TS comment");
  }

  {
    ExpressionHarness harness;
    Expression indexed = indexed_expr("bank", std::string("cell"), identifier_expr("i"));
    harness.context.emitter.current_x_expression = std::make_shared<Expression>(indexed);
    require(harness.lower(indexed), "current-X indexed expression should lower");
    require(harness.context.emitter.items.empty(),
            "current-X indexed expression should emit nothing");
    require(!harness.context.optimizations.empty() &&
                harness.context.optimizations.back().name == "current-x-indexed-reuse",
            "current-X indexed expression should report the TS optimization name");
  }

  {
    ExpressionHarness harness;
    require(harness.lower(identifier_expr("score")), "identifier should lower through recall");
    require(harness.context.emitter.items.size() == 1, "identifier recall should emit one op");
    require(harness.context.emitter.items.back().comment == "recall score",
            "identifier recall should preserve recall comment");
  }

  {
    ExpressionHarness harness;
    harness.context.constants["answer"] = number_expr("42");
    require(harness.lower(identifier_expr("answer")), "constant identifier should lower");
    require(harness.context.emitter.items.size() == 2,
            "constant number should emit digit entry steps");
    require(harness.context.emitter.items.back().comment == "const answer",
            "constant identifier should annotate lowered constant");
  }

  {
    ExpressionHarness harness;
    require(harness.lower(unary_minus_expr(identifier_expr("delta"))),
            "unary minus expression should lower");
    require(harness.context.emitter.items.size() == 2,
            "unary minus should recall operand and emit sign change");
    require(harness.context.emitter.items.back().opcode == 0x0b,
            "unary minus should emit sign-change opcode");
    require(harness.context.emitter.items.back().comment == "unary minus",
            "unary minus should preserve comment");
  }

  {
    ExpressionHarness harness;
    require(harness.lower(binary_expr(number_expr("2"), "+", number_expr("3"))),
            "constant binary expression should lower");
    require(harness.context.emitter.items.size() == 1,
            "constant binary expression should fold to one digit");
    require(harness.context.emitter.items.back().opcode == 0x05,
            "constant binary expression should fold arithmetic value");
  }

  {
    ExpressionHarness harness;
    require(harness.lower(binary_expr(identifier_expr("score"), "+", identifier_expr("bonus"))),
            "identifier binary expression should lower");
    require(harness.context.emitter.items.size() == 3,
            "identifier addition should recall both operands and add");
    require(harness.context.emitter.items.at(0).comment == "recall score",
            "identifier addition should recall left operand");
    require(harness.context.emitter.items.at(1).comment == "recall bonus",
            "identifier addition should recall right operand");
    require(harness.context.emitter.items.at(2).opcode == 0x10,
            "identifier addition should emit plus opcode");
    require(!harness.context.emitter.current_x_variable.has_value(),
            "binary expression should clear current-X variable fact");
  }

  {
    ExpressionHarness harness;
    require(harness.lower(binary_expr(identifier_expr("reels"), "*", number_expr("10"))),
            "identifier times numeric literal should lower");
    require(harness.context.emitter.items.size() == 4,
            "identifier times numeric literal should emit literal, recall, and multiply");
    require(harness.context.emitter.items.at(0).comment == "recall reels",
            "identifier times numeric literal should recall the identifier first");
    require(harness.context.emitter.items.at(1).opcode == 0x01 &&
                harness.context.emitter.items.at(2).opcode == 0x00,
            "identifier times numeric literal should emit the numeric operand after the identifier");
    require(harness.context.emitter.items.at(3).opcode == 0x12,
            "identifier times numeric literal should emit multiply");
  }

  {
    ExpressionHarness harness;
    require(harness.lower(call_expr("read")), "read() should lower");
    require(harness.context.emitter.items.size() == 1, "read() should emit one stop");
    require(harness.context.emitter.items.back().opcode == 0x50, "read() should emit stop opcode");
    require(harness.context.emitter.items.back().comment == "read()",
            "read() should preserve comment");
  }

  {
    ExpressionHarness harness;
    require(harness.lower(call_expr("pi")), "pi() should lower");
    require(harness.context.emitter.items.size() == 1, "pi() should emit one opcode");
    require(harness.context.emitter.items.back().opcode == 0x20, "pi() should emit F pi");
    require(harness.context.emitter.items.back().comment == "pi()",
            "pi() should preserve comment");
  }

  {
    ExpressionHarness harness;
    require(harness.lower(call_expr("e")), "e() should lower");
    require(harness.context.emitter.items.size() == 2, "e() should emit 1 then F e^x");
    require(harness.context.emitter.items.at(0).opcode == 0x01, "e() should start with 1");
    require(harness.context.emitter.items.at(1).opcode == 0x16, "e() should emit F e^x");
    require(harness.context.emitter.items.at(1).comment == "e()",
            "e() should preserve comment");
  }

  {
    ExpressionHarness harness;
    std::vector<Expression> args;
    args.push_back(number_expr("9"));
    require(harness.lower(call_expr("sqrt", std::move(args))), "sqrt() should lower");
    require(harness.context.emitter.items.back().opcode == 0x21,
            "sqrt() should emit calculator sqrt opcode");
    require(harness.context.emitter.items.back().comment == "sqrt()",
            "sqrt() should preserve comment");
  }

  {
    ExpressionHarness harness;
    std::vector<Expression> args;
    args.push_back(identifier_expr("mask"));
    args.push_back(identifier_expr("cell"));
    require(harness.lower(call_expr("bit_and", std::move(args))), "bit_and() should lower");
    require(harness.context.emitter.items.size() == 3,
            "bit_and() should lower two args and an opcode");
    require(harness.context.emitter.items.back().opcode == 0x37,
            "bit_and() should emit K AND opcode");
    require(harness.context.emitter.items.back().comment == "bit_and()",
            "bit_and() should preserve comment");
  }

  {
    ExpressionHarness harness;
    std::vector<Expression> args;
    args.push_back(indexed_expr("walls", std::nullopt,
                                call_expr("int", {identifier_expr("blocked")})));
    args.push_back(call_expr("bit_not", {call_expr("frac", {identifier_expr("blocked")})}));
    require(harness.lower(call_expr("bit_and", std::move(args))),
            "destructive selector operand order should lower");
    const auto frac_it =
        std::find_if(harness.context.emitter.items.begin(), harness.context.emitter.items.end(),
                     [](const MachineItem& item) { return item.comment == "frac()"; });
    const auto indexed_it =
        std::find_if(harness.context.emitter.items.begin(), harness.context.emitter.items.end(),
                     [](const MachineItem& item) {
                       return item.comment == "indexed recall walls";
                     });
    require(frac_it != harness.context.emitter.items.end(),
            "destructive selector ordering should emit the dependent frac first");
    require(indexed_it != harness.context.emitter.items.end(),
            "destructive selector ordering should emit the indexed operand");
    require(frac_it < indexed_it,
            "destructive selector ordering should place frac(blocked) before indexed recall");
    require(!harness.context.optimizations.empty() &&
                harness.context.optimizations.back().name == "destructive-selector-operand-order",
            "destructive selector ordering should report the TS optimization name");
  }

  {
    ExpressionHarness harness;
    std::vector<Expression> args;
    args.push_back(identifier_expr("value"));
    args.push_back(number_expr("2"));
    require(harness.lower(call_expr("digit_at", std::move(args))), "digit_at() should lower");
    require(harness.context.emitter.items.back().opcode == 0x34,
            "digit_at() should end with integer-part opcode");
    require(harness.context.emitter.items.back().comment == "int()",
            "digit_at() should preserve TS macro-expanded integer-part comment");
  }

  {
    const auto width = [](const std::string& value, bool one_first) {
      Expression lg = call_expr("lg", {identifier_expr(value)});
      Expression integer = call_expr("int", {std::move(lg)});
      return one_first
                 ? binary_expr(number_expr("1"), "+", std::move(integer))
                 : binary_expr(std::move(integer), "+", number_expr("1"));
    };

    ExpressionHarness harness;
    Expression old_digit = call_expr(
        "digit_at", {identifier_expr("group"), width("group", true)});
    Expression replacement = call_expr(
        "abs", {binary_expr(std::move(old_digit), "-", identifier_expr("strength"))});
    Expression update = call_expr(
        "digit_set",
        {identifier_expr("group"), width("group", false), std::move(replacement)});
    require(harness.lower(update), "leading packed digit RMW should lower");

    const std::vector<int> expected = {
        0x60, 0x01, 0x14, 0x25, 0x0c, 0x60,
        0x11, 0x31, 0x60, 0x14, 0x25, 0x0c,
    };
    std::vector<int> actual;
    for (const MachineItem& item : harness.context.emitter.items)
      actual.push_back(item.opcode);
    require(actual == expected,
            "leading packed digit RMW should use two register-backed X2 splices");
    require(std::any_of(harness.context.optimizations.begin(),
                        harness.context.optimizations.end(),
                        [](const OptimizationReport& report) {
                          return report.name == "packed-digit-rmw-fusion";
                        }),
            "leading packed digit update should report generic RMW fusion");
    require(std::any_of(harness.context.optimizations.begin(),
                        harness.context.optimizations.end(),
                        [](const OptimizationReport& report) {
                          return report.name == "leading-digit-x2-lowering";
                        }),
            "leading packed digit update should report proof-gated X2 lowering");
  }

  {
    ExpressionHarness harness;
    Expression width = binary_expr(
        call_expr("int", {call_expr("lg", {identifier_expr("group")})}), "+",
        number_expr("1"));
    Expression update = call_expr(
        "digit_set",
        {identifier_expr("group"), std::move(width),
         call_expr("digit_at", {identifier_expr("group"), number_expr("1")})});
    require(harness.lower(update), "non-leading packed digit update should still lower");
    require(std::none_of(harness.context.optimizations.begin(),
                         harness.context.optimizations.end(),
                         [](const OptimizationReport& report) {
                           return report.name == "packed-digit-rmw-fusion" ||
                                  report.name == "leading-digit-x2-lowering";
                         }),
            "mismatched digit indexes must reject leading packed RMW fusion");
  }

  {
    ExpressionHarness harness;
    std::vector<Expression> args;
    args.push_back(identifier_expr("left"));
    args.push_back(identifier_expr("right"));
    require(harness.lower(call_expr("min0", std::move(args))), "min0() should lower");
    require(harness.context.emitter.items.size() == 6,
            "min0() should lower through TS macro-expanded negated max sequence");
    require(harness.context.emitter.items.at(1).comment == "unary minus",
            "min0() should negate left argument through the generic unary path");
    require(harness.context.emitter.items.at(3).comment == "unary minus",
            "min0() should negate right argument through the generic unary path");
    require(harness.context.emitter.items.at(4).comment == "max0()",
            "min0() should combine through max before final sign");
    require(harness.context.emitter.items.back().comment == "unary minus",
            "min0() should preserve the TS macro-expanded final unary comment");
  }

  {
    ExpressionHarness harness;
    std::vector<Expression> args;
    args.push_back(identifier_expr("value"));
    args.push_back(number_expr("2"));
    args.push_back(number_expr("5"));
    require(harness.lower(call_expr("eq_any", std::move(args))), "eq_any() should lower");
    require(harness.context.emitter.items.back().opcode == 0x12,
            "eq_any() should lower to a product of differences");
    require(harness.context.emitter.items.back().comment == "expr *",
            "eq_any() should preserve product comment");
    require(!harness.context.optimizations.empty() &&
                harness.context.optimizations.back().name == "small-set-primitive-lowering",
            "eq_any() should report the TS strategy name");
  }

  {
    ExpressionHarness harness;
    std::vector<Expression> args;
    args.push_back(identifier_expr("value"));
    args.push_back(number_expr("3"));
    args.push_back(number_expr("5"));
    require(harness.lower(call_expr("near_any", std::move(args))), "near_any() should lower");
    bool saw_abs = false;
    bool saw_max = false;
    for (const MachineItem& item : harness.context.emitter.items) {
      if (item.comment == "abs()")
        saw_abs = true;
      if (item.comment == "max0()")
        saw_max = true;
    }
    require(saw_abs, "near_any() should lower distance through abs()");
    require(!saw_max, "single-candidate near_any() should not need max0()");
    require(!harness.context.optimizations.empty() &&
                harness.context.optimizations.back().name == "small-set-primitive-lowering",
            "near_any() should report the TS strategy name");
  }
}

} // namespace mkpro::tests
