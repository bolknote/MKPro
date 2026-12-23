#pragma once

#include "mkpro/core/ast.hpp"

#include <string>
#include <string_view>

namespace mkpro {

constexpr bool is_comparison_operator(std::string_view op) {
  return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
}

// Accept either order of the factors. Moving the multiplier into the
// true branch is safe only when evaluating it has no effects.
struct LiteralProduct {
  const Expression& operand;
  std::string factor;
};

inline LiteralProduct split_literal_product(const Expression& expression) {
  if (expression.op == "*" && expression.left && expression.right) {
    for (const auto& factor : {expression.left, expression.right}) {
      const bool negative = factor->op == "-" && factor->kind == "unary";
      const auto& number = negative ? factor->expr : factor;
      if (number && number->kind == "number") {
        const auto& raw = number->raw.empty() ? number->text : number->raw;
        return {factor == expression.left ? *expression.right : *expression.left,
                negative ? "-" + raw : raw};
      }
    }
  }
  return {expression, "1"};
}

inline void normalize_update_sign(V2Statement& update) {
  if (update.expr->starts_with('-')) {
    update.op = update.op == "+=" ? "-=" : "+=";
    update.expr->erase(0, 1);
  }
}

constexpr bool comparison_holds(std::string_view op, int order) {
  if (op == "==")
    return order == 0;
  if (op == "!=")
    return order != 0;
  if (op == "<")
    return order < 0;
  if (op == "<=")
    return order <= 0;
  if (op == ">")
    return order > 0;
  return op == ">=" && order >= 0;
}

inline std::string invert_comparison_op(const std::string& op) {
  if (op == "==")
    return "!=";
  if (op == "!=")
    return "==";
  if (op == "<")
    return ">=";
  if (op == "<=")
    return ">";
  if (op == ">")
    return "<=";
  if (op == ">=")
    return "<";
  return op;
}

inline std::string swap_comparison_sides_op(const std::string& op) {
  if (op == "<")
    return ">";
  if (op == "<=")
    return ">=";
  if (op == ">")
    return "<";
  if (op == ">=")
    return "<=";
  return op;
}

constexpr int binary_operator_precedence(std::string_view op) {
  if (op == "||")
    return -3;
  if (op == "&&")
    return -2;
  if (is_comparison_operator(op) || op == "in")
    return 0;
  return op == "*" || op == "/" || op == "%" ? 2 : 1;
}

struct OperandPrecedence {
  int left;
  int right;
};

// Keep grouping when printing expressions for the next compiler pass.
// Either operand of a comparison can itself be a parenthesized comparison.
constexpr OperandPrecedence operand_precedence(std::string_view op) {
  if (is_comparison_operator(op) || op == "in")
    return {1, 1};
  const int precedence = binary_operator_precedence(op);
  // Even addition and multiplication round after each calculator instruction.
  return {precedence, precedence + (precedence > 0 ? 1 : 0)};
}

} // namespace mkpro
