#pragma once

#include <string>
#include <string_view>

namespace mkpro {

constexpr bool is_comparison_operator(std::string_view op) {
  return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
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
  // Prefix ! binds below a comparison and above &&.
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
constexpr OperandPrecedence operand_precedence(std::string_view op, std::string_view right_op) {
  if (is_comparison_operator(op) || op == "in")
    return {1, 1};
  const int precedence = binary_operator_precedence(op);
  const bool group_right = op == "-" || op == "/" || op == "%" || (op == "*" && right_op == "%");
  return {precedence, precedence + (group_right ? 1 : 0)};
}

} // namespace mkpro
