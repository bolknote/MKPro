#include "mkpro/core/v2_const.hpp"

#include "mkpro/core/constant_folder.hpp"
#include "mkpro/core/emit/lowering/expr.hpp"
#include "mkpro/core/expression_operators.hpp"
#include "mkpro/core/parser.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iomanip>
#include <limits>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace mkpro::core {

namespace {

Diagnostic diagnostic(DiagnosticSeverity severity, std::string code, std::string message) {
  return Diagnostic{
      .severity = severity,
      .code = std::move(code),
      .message = std::move(message),
  };
}

std::optional<std::string> assignment_root_identifier(const std::string& target) {
  static const std::regex identifier_regex(R"(^\s*([A-Za-z_][A-Za-z0-9_]*)\s*$)");
  static const std::regex indexed_regex(R"(^\s*([A-Za-z_][A-Za-z0-9_]*)\s*\[)");
  std::smatch match;
  if (std::regex_search(target, match, identifier_regex))
    return match[1].str();
  if (std::regex_search(target, match, indexed_regex))
    return match[1].str();
  return std::nullopt;
}

void visit_v2_statement_children(const V2Statement& statement,
                                 const std::function<void(const std::vector<V2Statement>&)>& visit) {
  if (statement.is_if() || statement.kind == "v2_logical_while" ||
      statement.kind == "v2_control_loop") {
    visit(statement.then_body);
    visit(statement.else_body);
  } else if (statement.kind == "v2_while" || statement.kind == "v2_loop" ||
             statement.kind == "v2_block") {
    visit(statement.body);
  } else if (statement.kind == "v2_match") {
    for (const V2MatchCase& match_case : statement.cases) {
      if (match_case.action != nullptr)
        visit(std::vector<V2Statement>{*match_case.action});
    }
    if (statement.otherwise != nullptr)
      visit(std::vector<V2Statement>{*statement.otherwise});
  }
}

void assert_no_const_assignment(const V2Program& program,
                                const std::map<std::string, Expression>& constants,
                                std::vector<Diagnostic>& diagnostics) {
  auto visit = [&](const std::vector<V2Statement>& statements, const auto& self) -> void {
    for (const V2Statement& statement : statements) {
      if ((statement.kind == "v2_assign" || statement.kind == "v2_update") &&
          statement.target.has_value()) {
        const std::optional<std::string> root = assignment_root_identifier(*statement.target);
        if (root.has_value() && constants.contains(*root)) {
          diagnostics.push_back(diagnostic(DiagnosticSeverity::Error, "parse-error",
                                           "Cannot assign to const '" + *root + "'"));
        }
      }
      visit_v2_statement_children(statement, [&](const std::vector<V2Statement>& children) {
        self(children, self);
      });
    }
  };

  visit(program.body, visit);
  for (const V2Rule& rule : program.rules)
    visit(rule.body, visit);
}

}  // namespace

Expression number_expression(std::string raw) {
  Expression expression;
  expression.kind = "number";
  expression.raw = std::move(raw);
  return expression;
}

std::string format_number_literal(double value) {
  if (!std::isfinite(value))
    throw std::runtime_error("non-finite constant expression");
  if (std::trunc(value) == value && value >= std::numeric_limits<long long>::min() &&
      value < -static_cast<double>(std::numeric_limits<long long>::min()))
    return std::to_string(static_cast<long long>(value));
  // defaultfloat trims the mantissa. A trailing zero may belong to the exponent.
  std::ostringstream out;
  out << std::setprecision(15) << value;
  auto text = out.str();
  if (const auto sign = text.find("e+"); sign != std::string::npos)
    text.erase(sign + 1, 1); // Register preloads use E21, without a '+' key.
  return text;
}

// Host arithmetic validates constant syntax and estimates literal cost. Its
// intermediate precision cannot justify a change to the calculator program.
static std::optional<double>
host_constant_value(const Expression& expression,
                    const std::map<std::string, Expression>& constants) {
  if (expression.kind == "number") {
    const std::string raw = expression.raw.empty() ? expression.text : expression.raw;
    try {
      return std::stod(raw);
    } catch (const std::exception&) {
      return std::nullopt;
    }
  }
  if (expression.kind == "identifier") {
    const auto it = constants.find(expression.name);
    if (it == constants.end())
      return std::nullopt;
    return host_constant_value(it->second, constants);
  }
  if (expression.kind == "unary" && (expression.op == "-" || expression.op == "!") &&
      expression.expr != nullptr) {
    const std::optional<double> value = host_constant_value(*expression.expr, constants);
    if (value && expression.op == "!") {
      if (const auto exact = fold_numeric_constant(expression, constants))
        return host_constant_value(*exact, constants);
      return *value == 0 ? 1.0 : 0.0;
    }
    return value.has_value() ? std::optional<double>{-*value} : std::nullopt;
  }
  if (expression.kind == "binary" && expression.left != nullptr && expression.right != nullptr) {
    const auto left = host_constant_value(*expression.left, constants);
    if (!left)
      return std::nullopt;
    if (expression.op == "&&" || expression.op == "||") {
      // Decide whether the right side is needed in decimal arithmetic too.
      // For example, 0.1 + 0.2 - 0.3 is zero on the calculator.
      const auto decimal = fold_numeric_constant(*expression.left, constants);
      const auto value = decimal ? host_constant_value(*decimal, constants) : left;
      if (expression.op == "&&" && value == 0)
        return 0.0;
      if (expression.op == "||" && value != 0)
        return 1.0;
    }
    const std::optional<double> right = host_constant_value(*expression.right, constants);
    if (!right.has_value())
      return std::nullopt;
    if (is_comparison_operator(expression.op) || expression.op == "&&" || expression.op == "||") {
      if (const auto exact = fold_numeric_constant(expression, constants))
        return host_constant_value(*exact, constants);
      if (!is_comparison_operator(expression.op))
        return *right == 0 ? 0.0 : 1.0;
      return comparison_holds(expression.op, (*left > *right) - (*left < *right)) ? 1.0 : 0.0;
    }
    if (expression.op == "+")
      return *left + *right;
    if (expression.op == "-")
      return *left - *right;
    if (expression.op == "*")
      return *left * *right;
    if (expression.op == "/") {
      if (*right == 0.0)
        return std::nullopt;
      return *left / *right;
    }
    if (expression.op == "%") {
      if (*right == 0.0)
        return std::nullopt;
      // Avoid fmod(0.3, 0.1) yielding almost 0.1 for a decimal multiple.
      const double quotient = *left / *right;
      if (std::abs(quotient - std::round(quotient)) <=
          2 * std::numeric_limits<double>::epsilon() * std::abs(quotient))
        return 0.0;
      return std::fmod(*left, *right);
    }
  }
  if (expression.kind == "call") {
    std::vector<double> args;
    args.reserve(expression.args.size());
    for (const Expression& arg : expression.args) {
      const std::optional<double> value = host_constant_value(arg, constants);
      if (!value.has_value())
        return std::nullopt;
      args.push_back(*value);
    }
    if (expression.callee == "sign" && args.size() == 1)
      return (args.at(0) > 0.0) - (args.at(0) < 0.0);
    if (expression.callee == "int" && args.size() == 1)
      return args.at(0) < 0.0 ? std::ceil(args.at(0)) : std::floor(args.at(0));
    if (expression.callee == "frac" && args.size() == 1) {
      const double integer = args.at(0) < 0.0 ? std::ceil(args.at(0)) : std::floor(args.at(0));
      return args.at(0) - integer;
    }
    if (expression.callee == "sqr" && args.size() == 1)
      return args.at(0) * args.at(0);
    if (expression.callee == "sqrt" && args.size() == 1 && args.at(0) >= 0)
      return std::sqrt(args.at(0));
    if (expression.callee == "inv" && args.size() == 1 && args.at(0) != 0.0)
      return 1.0 / args.at(0);
    if (expression.callee == "pow10" && args.size() == 1)
      return std::pow(10.0, args.at(0));
    if (expression.callee == "pow" && args.size() == 2)
      return std::pow(args.at(0), args.at(1));
    if (expression.callee == "abs" && args.size() == 1)
      return std::fabs(args.at(0));
    if (expression.callee == "max0" && args.size() == 2) {
      if (args.at(0) == 0.0 || args.at(1) == 0.0)
        return 0.0;
      return std::max(args.at(0), args.at(1));
    }
    if (expression.callee == "min0" && args.size() == 2) {
      if (args.at(0) == 0.0 || args.at(1) == 0.0)
        return 0.0;
      return std::min(args.at(0), args.at(1));
    }
    if (expression.callee == "max" && args.size() == 2)
      return std::max(args.at(0), args.at(1));
    if (expression.callee == "min" && args.size() == 2)
      return std::min(args.at(0), args.at(1));
    // Arithmetic macros have no separate floating-point implementation.
    // Ask the same evaluator that checks bank indices and match labels.
    if (auto literal = validation_literal(expression, constants))
      return host_constant_value(*literal, constants);
  }
  return std::nullopt;
}

bool is_numeric_constant(const Expression& expression,
                         const std::map<std::string, Expression>& constants) {
  // An unrepresentable intermediate in a macro does not turn a constant
  // index into a dynamic one. Keep this proof separate from its value.
  const auto constant = [&](const Expression& e) { return is_numeric_constant(e, constants); };
  if (expression.kind == "unary" && expression.expr)
    return constant(*expression.expr);
  if (expression.kind == "binary" && expression.left && expression.right) {
    if (expression.op != "&&" && expression.op != "||")
      return constant(*expression.left) && constant(*expression.right);
    // A short-circuited operand need not be constant.
    return host_constant_value(expression, constants).has_value() ||
           (constant(*expression.left) && constant(*expression.right));
  }
  if (expression.kind == "call") {
    const auto& name = expression.callee;
    const auto count = expression.args.size();
    // These builtins also depend on keyboard, board or angle switch state.
    if (name == "read" || name == "line_count" || name == "neighbor_count" ||
        name == "sin" || name == "cos" || name == "tg" || name == "asin" ||
        name == "acos" || name == "atg")
      return false;
    return (name == "sum" || name == "grid_norm" || name == "grid_wrap" ||
            emit::small_set_macro_arity_ok(name, count) ||
            emit::calculator_builtin_arity(name) == count) &&
           std::all_of(expression.args.begin(), expression.args.end(), constant);
  }
  return host_constant_value(expression, constants).has_value();
}

std::optional<double>
numeric_value_of_expression(const Expression& expression,
                            const std::map<std::string, Expression>& constants) {
  // Selectors, bounds and opcode shortcuts all need the same proof as
  // emission. In particular int(1 / 7 * 7) is zero on the MK-61, even
  // though the host evaluates the quotient and product to one.
  if (expression.kind == "number")
    return host_constant_value(expression, constants);
  if (expression.kind == "identifier") {
    const auto it = constants.find(expression.name);
    if (it == constants.end() || it->second.kind != "number")
      return std::nullopt;
    return host_constant_value(it->second, constants);
  }
  if (!is_numeric_constant(expression, constants))
    return std::nullopt;
  const auto literal = fold_numeric_constant(expression, constants);
  return literal ? host_constant_value(*literal, constants) : std::nullopt;
}

std::optional<std::string>
folded_number_for_emission(const Expression& expression,
                           const std::map<std::string, Expression>& constants) {
  const auto value = host_constant_value(expression, constants);
  if (!value || !std::isfinite(*value))
    return std::nullopt;
  // Even an integral host result can hide a rounded intermediate, e.g.
  // (1 + 1E12) - 1E12 or 1 / 7 * 7. Require the decimal proof in both cases.
  const auto cost = std::trunc(*value) == *value ? ConstantFoldCost::Ignore
                                                 : ConstantFoldCost::Respect;
  if (const auto exact = fold_numeric_constant(expression, constants, cost))
    return exact->raw;
  return std::nullopt;
}

void index_v2_constants(const V2Program& program, std::map<std::string, Expression>& constants,
                        std::vector<Diagnostic>& diagnostics) {
  std::set<std::string> state_names;
  for (const V2StateField& field : program.state)
    state_names.insert(field.name);

  for (const V2Const& constant : program.consts) {
    if (state_names.contains(constant.name)) {
      diagnostics.push_back(
          diagnostic(DiagnosticSeverity::Error, "parse-error",
                     "Const '" + constant.name + "' shadows state field '" + constant.name + "'"));
      continue;
    }
    if (constants.contains(constant.name)) {
      diagnostics.push_back(diagnostic(DiagnosticSeverity::Error, "parse-error",
                                       "Duplicate const '" + constant.name + "'"));
      continue;
    }

    Expression expression;
    try {
      expression = parse_expression(constant.expr, constant.line);
    } catch (const ParseError& error) {
      diagnostics.push_back(diagnostic(DiagnosticSeverity::Error, "parse-error", error.what()));
      continue;
    }

    const std::optional<double> value = host_constant_value(expression, constants);
    if (!value.has_value()) {
      diagnostics.push_back(diagnostic(
          DiagnosticSeverity::Error, "parse-error",
          "Const value must be a compile-time number expression, got '" + constant.expr + "'"));
      continue;
    }
    if (auto folded = fold_numeric_constant(expression, constants))
      constants[constant.name] = std::move(*folded);
    else if (std::isfinite(*value))
      constants[constant.name] = std::move(expression);
    else
      constants[constant.name] = number_expression(format_number_literal(*value));
  }

  assert_no_const_assignment(program, constants, diagnostics);
}

}  // namespace mkpro::core
