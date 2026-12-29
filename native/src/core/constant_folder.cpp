#include "mkpro/core/constant_folder.hpp"

#include "mkpro/core/emit/integer_power.hpp"
#include "mkpro/core/emit/lowering/expr.hpp"
#include "mkpro/core/expression_operators.hpp"
#include "mkpro/core/int128.hpp"
#include "mkpro/core/integer_bounds.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/prompt.hpp"
#include "mkpro/core/reaching_values.hpp"
#include "mkpro/core/rule_cfg.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/statement_expressions.hpp"
#include "mkpro/core/v2_const.hpp"

#include <algorithm>
#include <iterator>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core {

namespace {

constexpr int kMaxFoldedSignificantDigits = 8;
constexpr int kMaxFoldedDecimalScale = 12;
constexpr int kMaxLiteralExponent = 18;
const Int128 kMaxDecimalMagnitude =
    (((static_cast<Int128>(1) << 120) - 1) / 10) * 10;

struct DecimalValue {
  Int128 num = 0;
  int scale = 0;
};

struct LinearTerm {
  Expression expr;
  DecimalValue coeff;
};

struct SignedExpressionTerm {
  Expression expr;
  bool negative = false;
};

struct LinearForm {
  DecimalValue constant;
  std::vector<std::pair<std::string, LinearTerm>> terms;
};

std::string lower_ascii(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return value;
}

std::string expression_to_source(const Expression& expression);

int expression_precedence(const Expression& expression) {
  if (expression.kind == "number" || expression.kind == "string" ||
      expression.kind == "identifier" || expression.kind == "call" ||
      expression.kind == "indexed") {
    return 4;
  }
  if (expression.kind == "unary")
    return 3;
  if (expression.kind == "binary")
    return binary_operator_precedence(expression.op);
  return 0;
}

std::string wrap_expression_source(const Expression& expression, int parent_precedence) {
  const std::string text = expression_to_source(expression);
  return expression_precedence(expression) < parent_precedence ? "(" + text + ")" : text;
}

std::string expression_to_source(const Expression& expression) {
  if (expression.kind == "number")
    return expression.raw.empty() ? expression.text : expression.raw;
  if (expression.kind == "identifier")
    return expression.name;
  if (expression.kind == "string") {
    std::string escaped = "\"";
    for (const char ch : expression.text) {
      if (ch == '"' || ch == '\\')
        escaped.push_back('\\');
      escaped.push_back(ch);
    }
    escaped.push_back('"');
    return escaped;
  }
  if (expression.kind == "indexed" && expression.index != nullptr) {
    std::string text = expression.base + "[" + expression_to_source(*expression.index) + "]";
    if (expression.field.has_value())
      text += "." + *expression.field;
    return text;
  }
  if (expression.kind == "unary" && expression.expr != nullptr)
    return expression.op + wrap_expression_source(*expression.expr, 3);
  if (expression.kind == "binary" && expression.left != nullptr && expression.right != nullptr) {
    const auto precedence = operand_precedence(expression.op);
    const bool negated_item = expression.op == "in" && expression.left->op == "!";
    return wrap_expression_source(*expression.left, negated_item ? 4 : precedence.left) +
           " " + expression.op + " " +
           wrap_expression_source(*expression.right, precedence.right);
  }
  if (expression.kind == "call") {
    std::string text = expression.callee + "(";
    for (std::size_t index = 0; index < expression.args.size(); ++index) {
      if (index != 0)
        text += ", ";
      text += expression_to_source(expression.args.at(index));
    }
    text += ")";
    return text;
  }
  throw std::runtime_error("Cannot serialize expression kind '" + expression.kind + "'");
}

Expression number_expression(std::string raw) {
  Expression expression;
  expression.kind = "number";
  expression.raw = std::move(raw);
  return expression;
}

Expression unary_expression(std::string op, Expression expr) {
  Expression expression;
  expression.kind = "unary";
  expression.op = std::move(op);
  expression.expr = std::make_shared<Expression>(std::move(expr));
  return expression;
}

Expression binary_expression(Expression left, std::string op, Expression right) {
  Expression expression;
  expression.kind = "binary";
  expression.op = std::move(op);
  expression.left = std::make_shared<Expression>(std::move(left));
  expression.right = std::make_shared<Expression>(std::move(right));
  return expression;
}

Expression add_expression(Expression left, Expression right) {
  return binary_expression(std::move(left), "+", std::move(right));
}

Expression subtract_expression(Expression left, Expression right) {
  return binary_expression(std::move(left), "-", std::move(right));
}

Expression multiply_expression(Expression left, Expression right) {
  return binary_expression(std::move(left), "*", std::move(right));
}

Expression divide_expression(Expression left, Expression right) {
  return binary_expression(std::move(left), "/", std::move(right));
}

Int128 abs_int128(Int128 value) {
  return value < 0 ? -value : value;
}

bool checked_mul(Int128 left, Int128 right, Int128& out) {
  if (left == 0 || right == 0) {
    out = 0;
    return true;
  }
  if (abs_int128(left) > kMaxDecimalMagnitude / abs_int128(right))
    return false;
  out = left * right;
  return true;
}

std::optional<Int128> pow10_int(int exponent) {
  if (exponent < 0)
    return std::nullopt;
  Int128 result = 1;
  for (int index = 0; index < exponent; ++index) {
    Int128 next = 0;
    if (!checked_mul(result, 10, next))
      return std::nullopt;
    result = next;
  }
  return result;
}

std::string int128_to_string(Int128 value) {
  if (value == 0)
    return "0";
  const bool negative = value < 0;
  Int128 remaining = negative ? -value : value;
  std::string digits;
  while (remaining > 0) {
    const int digit = static_cast<int>(remaining % 10);
    digits.push_back(static_cast<char>('0' + digit));
    remaining /= 10;
  }
  if (negative)
    digits.push_back('-');
  std::reverse(digits.begin(), digits.end());
  return digits;
}

DecimalValue normalize_decimal(DecimalValue value) {
  if (value.num == 0)
    return DecimalValue{.num = 0, .scale = 0};
  while (value.scale > 0 && value.num % 10 == 0) {
    value.num /= 10;
    value.scale -= 1;
  }
  return value;
}

DecimalValue decimal(int value) {
  return normalize_decimal(DecimalValue{.num = value, .scale = 0});
}

DecimalValue negate_decimal(DecimalValue value) {
  value.num = -value.num;
  return normalize_decimal(value);
}

DecimalValue abs_decimal(DecimalValue value) {
  value.num = abs_int128(value.num);
  return normalize_decimal(value);
}

int decimal_sign(DecimalValue value) {
  value = normalize_decimal(value);
  if (value.num < 0)
    return -1;
  if (value.num > 0)
    return 1;
  return 0;
}

bool is_decimal_zero(DecimalValue value) {
  return normalize_decimal(value).num == 0;
}

bool is_decimal_one(DecimalValue value) {
  value = normalize_decimal(value);
  return value.num == 1 && value.scale == 0;
}

std::optional<DecimalValue> parse_decimal_literal(const std::string& raw) {
  static const std::regex pattern(R"(^\s*(-)?(\d+)(?:\.(\d+))?(?:e([+-]?\d+))?\s*$)",
                                  std::regex::icase);
  std::smatch match;
  if (!std::regex_match(raw, match, pattern))
    return std::nullopt;

  const int exponent = match[4].matched ? std::stoi(match[4].str()) : 0;
  if (std::abs(exponent) > kMaxLiteralExponent)
    return std::nullopt;

  std::string digits = match[2].str() + (match[3].matched ? match[3].str() : std::string{});
  digits.erase(0, std::min(digits.find_first_not_of('0'), digits.size()));
  int scale = static_cast<int>(match[3].matched ? match[3].str().size() : 0) - exponent;
  if (scale < 0) {
    digits.append(static_cast<std::size_t>(-scale), '0');
    scale = 0;
  }

  Int128 number = 0;
  for (const char ch : digits.empty() ? std::string{"0"} : digits) {
    Int128 next = 0;
    if (!checked_mul(number, 10, next))
      return std::nullopt;
    next += static_cast<int>(ch - '0');
    if (abs_int128(next) > kMaxDecimalMagnitude)
      return std::nullopt;
    number = next;
  }
  if (match[1].matched)
    number = -number;
  return normalize_decimal(DecimalValue{.num = number, .scale = scale});
}

template <typename Operation>
std::optional<DecimalValue> combine_decimal(DecimalValue left, DecimalValue right,
                                             Operation operation) {
  const int scale = std::max(left.scale, right.scale);
  const std::optional<Int128> left_multiplier = pow10_int(scale - left.scale);
  const std::optional<Int128> right_multiplier = pow10_int(scale - right.scale);
  if (!left_multiplier.has_value() || !right_multiplier.has_value())
    return std::nullopt;

  Int128 left_num = 0;
  Int128 right_num = 0;
  if (!checked_mul(left.num, *left_multiplier, left_num) ||
      !checked_mul(right.num, *right_multiplier, right_num)) {
    return std::nullopt;
  }
  const Int128 result = operation(left_num, right_num);
  if (abs_int128(result) > kMaxDecimalMagnitude)
    return std::nullopt;
  return normalize_decimal(DecimalValue{.num = result, .scale = scale});
}

std::optional<DecimalValue> add_decimal(DecimalValue left, DecimalValue right) {
  return combine_decimal(left, right, [](Int128 a, Int128 b) { return a + b; });
}

std::optional<DecimalValue> subtract_decimal(DecimalValue left, DecimalValue right) {
  return add_decimal(left, negate_decimal(right));
}

// Unlike the exact arithmetic used to build linear forms, the MK-61
// aligns the smaller signed operand one digit at a time *before* adding.
// Each shift rounds a tie towards +infinity. Thus 10 - 9.9999995 is 1E-6
// but 9.9999995 - 10 is zero. Comparisons test that same subtraction.
std::optional<DecimalValue> calculator_sum(DecimalValue left, DecimalValue right) {
  if (left.num == 0 || right.num == 0)
    return add_decimal(left, right);
  const auto order = [](DecimalValue v) {
    return static_cast<int>(int128_to_string(abs_int128(v.num)).size()) - v.scale;
  };
  if (order(left) < order(right))
    std::swap(left, right);
  const int scale = kMaxFoldedSignificantDigits - order(left);
  while (right.scale > scale && right.num != 0) {
    const auto remainder = right.num % 10;
    right.num = right.num / 10 + (remainder >= 5 ? 1 : remainder < -5 ? -1 : 0);
    --right.scale;
  }
  if (right.num == 0)
    return left;
  if (right.scale < 0) {
    const auto factor = pow10_int(-right.scale);
    if (!factor || !checked_mul(right.num, *factor, right.num))
      return std::nullopt;
    right.scale = 0;
  }
  return add_decimal(left, right);
}

std::optional<DecimalValue> multiply_decimal(DecimalValue left, DecimalValue right) {
  Int128 num = 0;
  if (!checked_mul(left.num, right.num, num))
    return std::nullopt;
  return normalize_decimal(DecimalValue{.num = num, .scale = left.scale + right.scale});
}

Int128 gcd_int128(Int128 left, Int128 right) {
  left = abs_int128(left);
  right = abs_int128(right);
  while (right != 0) {
    const Int128 next = left % right;
    left = right;
    right = next;
  }
  return left;
}

std::optional<DecimalValue> divide_decimal(DecimalValue left, DecimalValue right,
                                           bool validate = false) {
  if (right.num == 0)
    return std::nullopt;
  const std::optional<Int128> right_scale = pow10_int(right.scale);
  const std::optional<Int128> left_scale = pow10_int(left.scale);
  if (!right_scale.has_value() || !left_scale.has_value())
    return std::nullopt;

  Int128 numerator = 0;
  Int128 denominator = 0;
  if (!checked_mul(left.num, *right_scale, numerator) ||
      !checked_mul(right.num, *left_scale, denominator)) {
    return std::nullopt;
  }
  if (denominator < 0) {
    numerator = -numerator;
    denominator = -denominator;
  }

  const Int128 divisor = gcd_int128(numerator, denominator);
  numerator /= divisor;
  denominator /= divisor;

  // The MK-61 discards quotient digits beyond its eight-digit mantissa.
  // Keep the calculation in decimal integers, including for negative n/d.
  if (validate && numerator != 0 && denominator != 1) {
    int scale = 0;
    while (abs_int128(numerator / denominator) < 10'000'000 && numerator % denominator != 0 &&
           scale < kMaxFoldedDecimalScale) {
      if (!checked_mul(numerator, 10, numerator))
        return std::nullopt;
      ++scale;
    }
    const Int128 quotient = numerator / denominator;
    if (abs_int128(quotient) >= 10'000'000 || numerator % denominator == 0)
      return normalize_decimal({.num = quotient, .scale = scale});
    return std::nullopt;
  }

  int twos = 0;
  while (denominator % 2 == 0) {
    denominator /= 2;
    ++twos;
  }
  int fives = 0;
  while (denominator % 5 == 0) {
    denominator /= 5;
    ++fives;
  }
  if (denominator != 1)
    return std::nullopt;

  const int scale = std::max(twos, fives);
  if (scale > kMaxFoldedDecimalScale)
    return std::nullopt;
  Int128 padded = numerator;
  for (int index = 0; index < scale - twos; ++index) {
    if (!checked_mul(padded, 2, padded))
      return std::nullopt;
  }
  for (int index = 0; index < scale - fives; ++index) {
    if (!checked_mul(padded, 5, padded))
      return std::nullopt;
  }
  return normalize_decimal(DecimalValue{.num = padded, .scale = scale});
}

std::optional<DecimalValue> decimal_from_expression(const Expression& expression) {
  if (expression.kind != "number")
    return std::nullopt;
  return parse_decimal_literal(expression.raw.empty() ? expression.text : expression.raw);
}

std::string decimal_to_raw(DecimalValue value) {
  value = normalize_decimal(value);
  if (value.num == 0)
    return "0";
  const std::string sign = value.num < 0 ? "-" : "";
  std::string digits = int128_to_string(abs_int128(value.num));
  if (value.scale == 0)
    return sign + digits;
  if (digits.size() <= static_cast<std::size_t>(value.scale)) {
    return sign + "0." + std::string(static_cast<std::size_t>(value.scale) - digits.size(), '0') +
           digits;
  }
  const std::size_t split = digits.size() - static_cast<std::size_t>(value.scale);
  return sign + digits.substr(0, split) + "." + digits.substr(split);
}

int significant_digit_count(const std::string& raw) {
  std::string digits;
  bool in_exponent = false;
  for (char ch : raw) {
    if (ch == 'e' || ch == 'E') {
      in_exponent = true;
      continue;
    }
    if (in_exponent)
      continue;
    if (std::isdigit(static_cast<unsigned char>(ch)) != 0)
      digits.push_back(ch);
  }
  digits.erase(0, std::min(digits.find_first_not_of('0'), digits.size()));
  return digits.empty() ? 1 : static_cast<int>(digits.size());
}

std::optional<Expression> decimal_number_expression(DecimalValue value) {
  value = normalize_decimal(value);
  if (value.scale > kMaxFoldedDecimalScale)
    return std::nullopt;
  const std::string raw = decimal_to_raw(value);
  if (significant_digit_count(raw) > kMaxFoldedSignificantDigits)
    return std::nullopt;
  return number_expression(raw);
}

std::vector<int> decimal_mantissa_digits(DecimalValue value) {
  value = normalize_decimal(value);
  std::vector<int> result(8, 0);
  if (value.num == 0)
    return result;
  const std::string digits = int128_to_string(abs_int128(value.num));
  for (std::size_t index = 0; index < result.size() && index < digits.size(); ++index)
    result[index] = digits[index] - '0';
  return result;
}

DecimalValue decimal_from_digits(const std::vector<int>& digits, int scale) {
  Int128 num = 0;
  for (const int digit : digits)
    num = num * 10 + digit;
  return normalize_decimal(DecimalValue{.num = num, .scale = scale});
}

int bitwise_nibble(int left, int right, const std::string& op) {
  if (op == "and")
    return left & right;
  if (op == "or")
    return left | right;
  return left ^ right;
}

std::optional<DecimalValue> fold_bitwise(DecimalValue left, DecimalValue right,
                                         const std::string& op) {
  const std::vector<int> lhs = decimal_mantissa_digits(left);
  const std::vector<int> rhs = decimal_mantissa_digits(right);
  std::vector<int> digits = {8};
  digits.reserve(8);
  for (std::size_t index = 1; index < 8; ++index) {
    const int digit = bitwise_nibble(lhs.at(index), rhs.at(index), op);
    if (digit > 9)
      return std::nullopt;
    digits.push_back(digit);
  }
  return decimal_from_digits(digits, 7);
}

std::optional<DecimalValue> fold_bitwise_not(DecimalValue value) {
  const std::vector<int> source = decimal_mantissa_digits(value);
  std::vector<int> digits = {8};
  digits.reserve(8);
  for (std::size_t index = 1; index < 8; ++index) {
    const int digit = (~source.at(index)) & 0x0f;
    if (digit > 9)
      return std::nullopt;
    digits.push_back(digit);
  }
  return decimal_from_digits(digits, 7);
}

std::optional<double> numeric_literal_value(const Expression& expression) {
  if (expression.kind != "number")
    return std::nullopt;
  const std::string raw = expression.raw.empty() ? expression.text : expression.raw;
  try {
    std::size_t parsed = 0;
    const double value = std::stod(raw, &parsed);
    if (parsed != raw.size() || !std::isfinite(value))
      return std::nullopt;
    return value;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

bool is_numeric_value(const Expression& expression, double value) {
  const std::optional<double> parsed = numeric_literal_value(expression);
  return parsed.has_value() && *parsed == value;
}

int estimate_number_cost(const std::string& raw) {
  std::string normalized;
  normalized.reserve(raw.size());
  for (const char ch : raw) {
    if (std::isspace(static_cast<unsigned char>(ch)) == 0)
      normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
  }
  const bool negative = !normalized.empty() && normalized.front() == '-';
  const std::string unsigned_text = negative ? normalized.substr(1) : normalized;
  const std::size_t exponent_index = unsigned_text.find('e');
  const std::string mantissa =
      exponent_index == std::string::npos ? unsigned_text : unsigned_text.substr(0, exponent_index);
  const std::string exponent = exponent_index == std::string::npos
                                   ? std::string{}
                                   : unsigned_text.substr(exponent_index + 1);
  int cost = negative ? 1 : 0;
  for (const char ch : mantissa) {
    if (ch == '.' || std::isdigit(static_cast<unsigned char>(ch)) != 0)
      ++cost;
  }
  if (exponent_index != std::string::npos) {
    ++cost;
    if (!exponent.empty() && exponent.front() == '-')
      ++cost;
    for (const char ch : exponent) {
      if (ch != '+' && ch != '-' && std::isdigit(static_cast<unsigned char>(ch)) != 0)
        ++cost;
    }
  }
  return cost;
}

int estimate_expression_cost(const Expression& expression);

int estimate_call_cost(const Expression& expression) {
  const std::string name = lower_ascii(expression.callee);
  if (name == "random") {
    if (expression.args.size() == 1U)
      return estimate_expression_cost(expression.args.front()) + 2;
    if (expression.args.size() == 2U)
      return estimate_expression_cost(expression.args.at(0)) +
             estimate_expression_cost(expression.args.at(1)) + 2;
    return 1;
  }
  if (name == "pi")
    return 1;
  if (name == "e")
    return 2;
  if (name == "pow") {
    if (expression.args.size() >= 2U && is_numeric_value(expression.args.at(1), 2))
      return estimate_expression_cost(expression.args.at(0)) + 1;
    if (expression.args.size() >= 2U && is_numeric_value(expression.args.at(0), 10))
      return estimate_expression_cost(expression.args.at(1)) + 1;
  }
  if (name == "min" || name == "max" || name == "min0" || name == "max0" ||
      name == "bit_and" || name == "bit_or" || name == "bit_xor" || name == "pow") {
    return (expression.args.empty() ? 0 : estimate_expression_cost(expression.args.at(0))) +
           (expression.args.size() < 2U ? 0 : estimate_expression_cost(expression.args.at(1))) + 1;
  }
  return (expression.args.empty() ? 0 : estimate_expression_cost(expression.args.front())) + 1;
}

int estimate_expression_cost(const Expression& expression) {
  if (expression.kind == "string")
    return 0;
  if (expression.kind == "number")
    return estimate_number_cost(expression.raw.empty() ? expression.text : expression.raw);
  if (expression.kind == "identifier")
    return 1;
  if (expression.kind == "indexed")
    return (expression.index == nullptr ? 0 : estimate_expression_cost(*expression.index)) + 1;
  if (expression.kind == "unary")
    return (expression.expr == nullptr ? 0 : estimate_expression_cost(*expression.expr)) + 1;
  if (expression.kind == "binary")
    return (expression.left == nullptr ? 0 : estimate_expression_cost(*expression.left)) +
           (expression.right == nullptr ? 0 : estimate_expression_cost(*expression.right)) + 1;
  if (expression.kind == "call")
    return estimate_call_cost(expression);
  return std::numeric_limits<int>::max() / 4;
}

int estimate_binary_cost(const Expression& left, const Expression& right) {
  return estimate_expression_cost(left) + estimate_expression_cost(right) + 1;
}

const Expression& without_negation(const Expression& expression) {
  const Expression* operand = &expression;
  while (operand->kind == "unary" && operand->op == "-" && operand->expr)
    operand = operand->expr.get();
  return *operand;
}

bool can_reassociate(const Expression& expression) {
  if (expression.kind == "call" &&
      (lower_ascii(expression.callee) == "random" || lower_ascii(expression.callee) == "read"))
    return false;
  // A sign can hide a grouped operand. In a - -(b - c) the subtraction
  // inside the parentheses still has to round before adding a.
  if (expression.kind == "binary" && expression.right) {
    const auto& right = without_negation(*expression.right);
    if (right.kind == "binary" &&
        binary_operator_precedence(expression.op) == binary_operator_precedence(right.op))
      return false;
  }
  for (const auto* child :
       {&expression.index, &expression.expr, &expression.left, &expression.right}) {
    if (*child && !can_reassociate(**child))
      return false;
  }
  return std::all_of(expression.args.begin(), expression.args.end(), can_reassociate);
}

bool expression_safe_to_drop(const Expression& expression) {
  if (expression.kind == "number" || expression.kind == "string" || expression.kind == "identifier")
    return true;
  if (expression.kind == "indexed")
    return expression.index != nullptr && expression_safe_to_drop(*expression.index);
  if (expression.kind == "unary")
    return expression.expr != nullptr && expression_safe_to_drop(*expression.expr);
  if (expression.kind == "binary")
    return expression.op != "/" && expression.op != "%" &&
           expression.left != nullptr && expression.right != nullptr &&
           expression_safe_to_drop(*expression.left) && expression_safe_to_drop(*expression.right);
  return false;
}

std::string expression_key(const Expression& expression) {
  if (expression.kind == "string")
    return "string:" + expression.text;
  if (expression.kind == "number")
    return "number:" + lower_ascii(expression.raw.empty() ? expression.text : expression.raw);
  if (expression.kind == "identifier")
    return "identifier:" + expression.name;
  if (expression.kind == "indexed") {
    return "indexed:" + expression.base + ":" + expression.field.value_or("") + ":" +
           (expression.index == nullptr ? "" : expression_key(*expression.index));
  }
  if (expression.kind == "unary")
    return "unary:" + expression.op + ":" +
           (expression.expr == nullptr ? "" : expression_key(*expression.expr));
  if (expression.kind == "binary") {
    return "binary:" + expression.op + ":" +
           (expression.left == nullptr ? "" : expression_key(*expression.left)) + ":" +
           (expression.right == nullptr ? "" : expression_key(*expression.right));
  }
  if (expression.kind == "call") {
    std::string key = "call:" + expression.callee + ":";
    for (std::size_t index = 0; index < expression.args.size(); ++index) {
      if (index != 0)
        key += ",";
      key += expression_key(expression.args.at(index));
    }
    return key;
  }
  return expression.kind;
}

std::optional<Expression> negate_number_expression(const Expression& expression) {
  if (const auto value = decimal_from_expression(expression))
    if (auto negated = decimal_number_expression(negate_decimal(*value)))
      return negated;
  // Changing the sign of a literal needs no expanded decimal intermediate.
  if (!numeric_literal_value(expression))
    return std::nullopt;
  const auto& raw = expression.raw.empty() ? expression.text : expression.raw;
  return number_expression(raw.starts_with('-') ? raw.substr(1) : "-" + raw);
}

Expression multiply_expressions(Expression left, Expression right) {
  if (is_numeric_value(left, 1))
    return right;
  if (is_numeric_value(right, 1))
    return left;
  return multiply_expression(std::move(left), std::move(right));
}

Expression add_expressions(Expression left, Expression right);

Expression subtract_expressions(Expression left, Expression right) {
  if (is_numeric_value(right, 0))
    return left;
  if (is_numeric_value(left, 0))
    return unary_expression("-", std::move(right));
  const std::optional<double> right_value = numeric_literal_value(right);
  if (right_value.has_value() && *right_value < 0 && right.kind == "number") {
    if (std::optional<Expression> positive = negate_number_expression(right))
      return add_expression(std::move(left), std::move(*positive));
  }
  return subtract_expression(std::move(left), std::move(right));
}

Expression add_expressions(Expression left, Expression right) {
  if (is_numeric_value(left, 0))
    return right;
  if (is_numeric_value(right, 0))
    return left;
  const std::optional<double> right_value = numeric_literal_value(right);
  if (right_value.has_value() && *right_value < 0 && right.kind == "number") {
    if (std::optional<Expression> positive = negate_number_expression(right))
      return subtract_expressions(std::move(left), std::move(*positive));
  }
  return add_expression(std::move(left), std::move(right));
}

bool expression_begins_with_number_entry(const Expression& expression) {
  if (expression.kind == "number")
    return true;
  if (expression.kind == "unary")
    return expression.expr != nullptr &&
           (expression.expr->kind == "number" || expression_begins_with_number_entry(*expression.expr));
  if (expression.kind == "binary")
    return expression.left != nullptr && expression_begins_with_number_entry(*expression.left);
  if (expression.kind == "call")
    return !expression.args.empty() && expression_begins_with_number_entry(expression.args.front());
  return false;
}

std::optional<std::pair<Expression, bool>> signed_term_expression(const LinearTerm& term) {
  const DecimalValue coeff = normalize_decimal(term.coeff);
  const bool negative = coeff.num < 0;
  const DecimalValue magnitude = abs_decimal(coeff);
  std::optional<Expression> coefficient = decimal_number_expression(magnitude);
  if (!coefficient.has_value())
    return std::nullopt;
  return std::pair<Expression, bool>{
      is_decimal_one(magnitude) ? term.expr : multiply_expressions(*coefficient, term.expr),
      negative,
  };
}

std::optional<Expression> build_linear_expression(const LinearForm& form) {
  std::vector<std::pair<Expression, bool>> signed_terms;
  for (const auto& [_, term] : form.terms) {
    if (is_decimal_zero(term.coeff))
      continue;
    auto signed_term = signed_term_expression(term);
    // An unrepresentable coefficient (e.g. 1E-13) is not a cancelled term.
    // Keep the original expression if the rewrite would drop it.
    if (!signed_term)
      return std::nullopt;
    signed_terms.push_back(std::move(*signed_term));
  }

  const DecimalValue constant = normalize_decimal(form.constant);
  const int constant_sign = decimal_sign(constant);
  if (signed_terms.empty())
    return decimal_number_expression(constant);

  const bool has_positive_term =
      std::any_of(signed_terms.begin(), signed_terms.end(),
                  [](const std::pair<Expression, bool>& term) { return !term.second; });
  const bool first_term_leads_with_literal =
      !signed_terms.empty() &&
      expression_begins_with_number_entry(signed_terms.front().second
                                              ? unary_expression("-", signed_terms.front().first)
                                              : signed_terms.front().first);
  const bool start_with_constant =
      (constant_sign > 0 || (constant_sign < 0 && !has_positive_term)) &&
      !first_term_leads_with_literal;

  std::optional<Expression> result;
  if (start_with_constant && constant_sign != 0) {
    result = decimal_number_expression(constant);
    if (!result.has_value())
      return std::nullopt;
  }

  for (const auto& term : signed_terms) {
    if (!result.has_value()) {
      result = term.second ? unary_expression("-", term.first) : term.first;
    } else {
      result =
          term.second ? subtract_expressions(std::move(*result), term.first)
                      : add_expressions(std::move(*result), term.first);
    }
  }

  if (!result.has_value())
    return decimal_number_expression(constant);
  if (!start_with_constant && constant_sign != 0) {
    std::optional<Expression> constant_expr = decimal_number_expression(abs_decimal(constant));
    if (!constant_expr.has_value())
      return std::nullopt;
    result = constant_sign < 0 ? subtract_expressions(std::move(*result), std::move(*constant_expr))
                               : add_expressions(std::move(*result), std::move(*constant_expr));
  }
  return result;
}

LinearForm single_term(Expression expression) {
  const std::string key = expression_key(expression);
  return LinearForm{.constant = decimal(0),
                    .terms = {{key, LinearTerm{.expr = std::move(expression), .coeff = decimal(1)}}}};
}

bool add_linear_term(LinearForm& form, const std::string& key, Expression expr,
                     DecimalValue coeff) {
  DecimalValue next = coeff;
  const auto it = std::find_if(form.terms.begin(), form.terms.end(),
                               [&](const auto& entry) { return entry.first == key; });
  if (it != form.terms.end()) {
    std::optional<DecimalValue> sum = add_decimal(it->second.coeff, coeff);
    if (!sum.has_value())
      return false;
    next = *sum;
  }
  if (is_decimal_zero(next)) {
    if (it != form.terms.end())
      form.terms.erase(it);
    return true;
  }
  if (it == form.terms.end())
    form.terms.emplace_back(key, LinearTerm{.expr = std::move(expr), .coeff = next});
  else
    it->second.coeff = next;
  return true;
}

std::optional<LinearForm> add_linear_forms(LinearForm left, const LinearForm& right) {
  std::optional<DecimalValue> constant = add_decimal(left.constant, right.constant);
  if (!constant.has_value())
    return std::nullopt;
  left.constant = *constant;
  for (const auto& [key, term] : right.terms) {
    if (!add_linear_term(left, key, term.expr, term.coeff))
      return std::nullopt;
  }
  return left;
}

std::optional<LinearForm> scale_linear_form(const LinearForm& form, DecimalValue factor) {
  factor = normalize_decimal(factor);
  if (is_decimal_zero(factor))
    return LinearForm{.constant = decimal(0), .terms = {}};
  std::vector<std::pair<std::string, LinearTerm>> terms;
  for (const auto& [key, term] : form.terms) {
    std::optional<DecimalValue> coeff = multiply_decimal(term.coeff, factor);
    if (!coeff.has_value())
      return std::nullopt;
    terms.emplace_back(key, LinearTerm{.expr = term.expr, .coeff = *coeff});
  }
  std::optional<DecimalValue> constant = multiply_decimal(form.constant, factor);
  if (!constant.has_value())
    return std::nullopt;
  return LinearForm{.constant = *constant, .terms = std::move(terms)};
}

std::optional<LinearForm> linearize_expression(const Expression& expression) {
  if (expression.kind == "string")
    return std::nullopt;
  if (expression.kind == "number") {
    std::optional<DecimalValue> value = decimal_from_expression(expression);
    return value.has_value() ? std::optional<LinearForm>{LinearForm{.constant = *value, .terms = {}}}
                             : std::optional<LinearForm>{single_term(expression)};
  }
  if (expression.kind == "identifier" || expression.kind == "indexed" || expression.kind == "call")
    return single_term(expression);
  if (expression.kind == "unary" && expression.op == "-" && expression.expr != nullptr) {
    std::optional<LinearForm> inner = linearize_expression(*expression.expr);
    return inner.has_value() ? scale_linear_form(*inner, decimal(-1)) : std::nullopt;
  }
  if (expression.kind == "binary" && expression.left != nullptr && expression.right != nullptr) {
    if (expression.op == "+") {
      std::optional<LinearForm> left = linearize_expression(*expression.left);
      std::optional<LinearForm> right = linearize_expression(*expression.right);
      return left.has_value() && right.has_value() ? add_linear_forms(std::move(*left), *right)
                                                   : std::nullopt;
    }
    if (expression.op == "-") {
      std::optional<LinearForm> left = linearize_expression(*expression.left);
      std::optional<LinearForm> right = linearize_expression(*expression.right);
      if (!left.has_value() || !right.has_value())
        return std::nullopt;
      std::optional<LinearForm> negated = scale_linear_form(*right, decimal(-1));
      return negated.has_value() ? add_linear_forms(std::move(*left), *negated) : std::nullopt;
    }
    if (expression.op == "*") {
      if (std::optional<DecimalValue> left_factor = decimal_from_expression(*expression.left)) {
        std::optional<LinearForm> right = linearize_expression(*expression.right);
        return right.has_value() ? scale_linear_form(*right, *left_factor) : std::nullopt;
      }
      if (std::optional<DecimalValue> right_factor = decimal_from_expression(*expression.right)) {
        std::optional<LinearForm> left = linearize_expression(*expression.left);
        return left.has_value() ? scale_linear_form(*left, *right_factor) : std::nullopt;
      }
      return single_term(expression);
    }
    if (expression.op == "/") {
      std::optional<DecimalValue> divisor = decimal_from_expression(*expression.right);
      if (!divisor.has_value())
        return single_term(expression);
      std::optional<DecimalValue> reciprocal = divide_decimal(decimal(1), *divisor);
      if (!reciprocal.has_value())
        return std::nullopt;
      std::optional<LinearForm> left = linearize_expression(*expression.left);
      return left.has_value() ? scale_linear_form(*left, *reciprocal) : std::nullopt;
    }
  }
  return std::nullopt;
}

// A left-associated sum has rounding points too. In (a + b) - b the first
// addition can lose a completely. Only regroup products and sums when every
// intermediate in both forms is an exact eight-digit integer.
std::optional<long long> exact_integer_magnitude(const Expression& e,
                                                 const BoundedFields& fields) {
  constexpr long long limit = 99'999'999;
  if (const auto value = numeric_literal_value(e)) {
    if (std::abs(*value) <= limit && std::trunc(*value) == *value)
      return static_cast<long long>(std::abs(*value));
  } else if (e.kind == "identifier") {
    if (const auto range = integer_bounds(e, {}, fields)) {
      const auto magnitude = std::max(std::abs(range->first), std::abs(range->second));
      if (magnitude <= limit)
        return magnitude;
    }
  } else if (e.kind == "unary" && e.op == "-" && e.expr) {
    return exact_integer_magnitude(*e.expr, fields);
  } else if (e.kind == "binary" && e.left && e.right &&
             (e.op == "+" || e.op == "-" || e.op == "*")) {
    const auto left = exact_integer_magnitude(*e.left, fields);
    const auto right = exact_integer_magnitude(*e.right, fields);
    if (left && right) {
      const auto magnitude = e.op == "*" ? *left * *right : *left + *right;
      if (magnitude <= limit)
        return magnitude;
    }
  }
  return std::nullopt;
}

std::optional<Expression> fold_linear_expression(const Expression& expression,
                                                 const BoundedFields& fields) {
  // Parentheses normally preserve a rounding point. An exact integer
  // tree has no such rounding, and contains only total, call-free reads.
  if (!can_reassociate(expression) && !exact_integer_magnitude(expression, fields))
    return std::nullopt;
  std::optional<LinearForm> form = linearize_expression(expression);
  if (!form.has_value())
    return std::nullopt;
  std::optional<Expression> rebuilt = build_linear_expression(*form);
  if (!rebuilt.has_value() || expression_key(*rebuilt) == expression_key(expression))
    return std::nullopt;
  // The ROM truncates division but may round a product that shifts
  // its mantissa. An exact reciprocal alone does not justify replacing
  // division. Prove the original input and scaled result both fit.
  if (expression.op == "/" && rebuilt->op != "/" &&
      (!exact_integer_magnitude(*expression.left, fields) ||
       !exact_integer_magnitude(*rebuilt, fields)))
    return std::nullopt;
  // Moving a literal across an intact operand preserves all rounding points.
  // In e.g. 3 + 2 * x this keeps the two digit entries apart without В↑.
  if (expression.op == "+" && rebuilt->op == "+" &&
      (expression.left->kind == "number" || expression.right->kind == "number") &&
      expression_key(*expression.left) == expression_key(*rebuilt->right) &&
      expression_key(*expression.right) == expression_key(*rebuilt->left))
    return rebuilt;
  const auto nested = [](const Expression& e) {
    return e.kind == "binary" && (without_negation(*e.left).kind == "binary" ||
                                  without_negation(*e.right).kind == "binary");
  };
  if ((nested(expression) || nested(*rebuilt)) &&
      (!exact_integer_magnitude(expression, fields) || !exact_integer_magnitude(*rebuilt, fields)))
    return std::nullopt;
  return rebuilt;
}

void collect_signed_add_sub_terms(const Expression& expression, bool negative,
                                  std::vector<SignedExpressionTerm>& terms) {
  if (expression.kind == "unary" && expression.op == "-" && expression.expr != nullptr) {
    collect_signed_add_sub_terms(*expression.expr, !negative, terms);
    return;
  }
  if (expression.kind == "binary" && expression.left != nullptr && expression.right != nullptr &&
      (expression.op == "+" || expression.op == "-")) {
    collect_signed_add_sub_terms(*expression.left, negative, terms);
    collect_signed_add_sub_terms(*expression.right, expression.op == "-" ? !negative : negative,
                                 terms);
    return;
  }
  terms.push_back(SignedExpressionTerm{.expr = expression, .negative = negative});
}

std::optional<Expression> build_signed_add_sub_expression(
    const std::vector<SignedExpressionTerm>& terms) {
  std::optional<Expression> result;
  for (const SignedExpressionTerm& term : terms) {
    if (!result.has_value()) {
      result = term.negative ? unary_expression("-", term.expr) : term.expr;
      continue;
    }
    result = term.negative ? subtract_expressions(std::move(*result), term.expr)
                           : add_expressions(std::move(*result), term.expr);
  }
  return result;
}

std::optional<Expression> fold_signed_add_sub_expression(const Expression& expression) {
  if (!can_reassociate(expression))
    return std::nullopt;
  std::vector<SignedExpressionTerm> terms;
  collect_signed_add_sub_terms(expression, false, terms);
  if (terms.size() < 2)
    return std::nullopt;
  std::optional<Expression> rebuilt = build_signed_add_sub_expression(terms);
  if (!rebuilt.has_value() || expression_key(*rebuilt) == expression_key(expression))
    return std::nullopt;
  return rebuilt;
}

std::optional<DecimalValue> truncate_decimal(DecimalValue value) {
  value = normalize_decimal(value);
  if (value.scale == 0)
    return value;
  const std::optional<Int128> divisor = pow10_int(value.scale);
  if (!divisor.has_value())
    return std::nullopt;
  return normalize_decimal(DecimalValue{.num = value.num / *divisor, .scale = 0});
}

std::optional<DecimalValue> fractional_decimal(DecimalValue value) {
  std::optional<DecimalValue> integer = truncate_decimal(value);
  return integer.has_value() ? subtract_decimal(value, *integer) : std::nullopt;
}

// Keep the same intermediate words as a - int(a / b) * b. An exact
// common-scale remainder skips both the product and signed alignment.
std::optional<DecimalValue> calculator_remainder(DecimalValue a, DecimalValue b) {
  const auto digits = [](DecimalValue x) {
    return static_cast<int>(int128_to_string(abs_int128(x.num)).size());
  };
  const auto word = [&](DecimalValue x, bool round) -> std::optional<DecimalValue> {
    const int extra = digits(x) - kMaxFoldedSignificantDigits;
    if (extra <= 0)
      return x;
    const auto divisor = pow10_int(extra);
    if (!divisor)
      return std::nullopt;
    const auto last = abs_int128(x.num % *divisor);
    x.num = x.num / *divisor + (round && last >= *divisor / 2 ? decimal_sign(x) : 0);
    x.scale -= extra;
    if (x.scale < 0) {
      const auto factor = pow10_int(-x.scale);
      if (!factor || !checked_mul(x.num, *factor, x.num))
        return std::nullopt;
      x.scale = 0;
    }
    return normalize_decimal(x);
  };
  const auto division = divide_decimal(a, b, true);
  const auto result = division ? word(*division, false) : std::nullopt;
  const auto quotient = result ? truncate_decimal(*result) : std::nullopt;
  if (!quotient)
    return std::nullopt;
  const auto product = multiply_decimal(*quotient, b);
  if (!product)
    return std::nullopt;
  // The ROM rounds the discarded digit only when the multiplication
  // shifts the mantissa one place to the right.
  const bool shifted = digits(*product) - product->scale ==
                       digits(*quotient) + digits(b) - b.scale;
  const auto scaled = word(*product, shifted);
  return scaled ? calculator_sum(a, negate_decimal(*scaled)) : std::nullopt;
}

std::optional<DecimalValue> pow10_decimal(DecimalValue exponent) {
  exponent = normalize_decimal(exponent);
  if (exponent.scale != 0 || exponent.num < -kMaxLiteralExponent ||
      exponent.num > kMaxLiteralExponent) {
    return std::nullopt;
  }
  const int power = static_cast<int>(exponent.num);
  if (power >= 0) {
    std::optional<Int128> num = pow10_int(power);
    return num.has_value() ? std::optional<DecimalValue>{normalize_decimal(
                                  DecimalValue{.num = *num, .scale = 0})}
                           : std::nullopt;
  }
  return normalize_decimal(DecimalValue{.num = 1, .scale = -power});
}

std::optional<DecimalValue> pow_decimal_integer(DecimalValue base, DecimalValue exponent) {
  exponent = normalize_decimal(exponent);
  if (decimal_sign(base) <= 0 || exponent.scale != 0 ||
      exponent.num < -kMaxLiteralExponent || exponent.num > kMaxLiteralExponent) {
    return std::nullopt;
  }
  const int magnitude = static_cast<int>(abs_int128(exponent.num));
  DecimalValue result = decimal(1);
  for (int index = 0; index < magnitude; ++index) {
    std::optional<DecimalValue> next = multiply_decimal(result, base);
    if (!next.has_value() || next->scale > kMaxFoldedDecimalScale)
      return std::nullopt;
    result = *next;
  }
  return exponent.num >= 0 ? std::optional<DecimalValue>{result}
                           : divide_decimal(decimal(1), result);
}

int compare_decimal(DecimalValue left, DecimalValue right) {
  const int scale = std::max(left.scale, right.scale);
  const std::optional<Int128> left_multiplier = pow10_int(scale - left.scale);
  const std::optional<Int128> right_multiplier = pow10_int(scale - right.scale);
  if (!left_multiplier.has_value() || !right_multiplier.has_value())
    return 0;
  const Int128 lhs = left.num * *left_multiplier;
  const Int128 rhs = right.num * *right_multiplier;
  if (lhs < rhs)
    return -1;
  if (lhs > rhs)
    return 1;
  return 0;
}

std::optional<DecimalValue> square_root_decimal(DecimalValue value, bool validate) {
  if (value.num < 0)
    return std::nullopt;
  if (value.num == 0)
    return decimal(0);
  if (value.scale % 2 != 0) {
    if (!checked_mul(value.num, 10, value.num))
      return std::nullopt;
    ++value.scale;
  }
  // Match the eight displayed digits for diagnostics. Code generation
  // only substitutes perfect squares, without introducing rounding.
  constexpr std::int64_t first = 10'000'000, last = 99'999'999;
  while (validate && value.num < first * first) {
    value.num *= 100;
    value.scale += 2;
  }
  std::int64_t low = 0, high = last;
  while (low <= high) {
    const auto mid = (low + high) / 2;
    const Int128 square = mid * mid;
    if (square == value.num)
      return normalize_decimal({.num = mid, .scale = value.scale / 2});
    if (square < value.num)
      low = mid + 1;
    else
      high = mid - 1;
  }
  if (validate && value.num < (last + 1) * (last + 1))
    return normalize_decimal({.num = high, .scale = value.scale / 2});
  return std::nullopt;
}

std::optional<Expression> fold_pure_constant_call(const std::string& callee,
                                                  const std::vector<Expression>& args,
                                                  bool grd_angle_mode,
                                                  int& grd_assumptions, bool validate) {
  const std::string name = lower_ascii(callee);
  // Selecting a literal requires no decimal alignment. In particular a
  // difference of 100 orders exceeds both Int128 and the ROM's К max.
  // Eight-digit input words are strictly ordered by their double values.
  if ((name == "min" || name == "max") && args.size() == 2) {
    const auto a = numeric_literal_value(args[0]);
    const auto b = numeric_literal_value(args[1]);
    if (a && b)
      return args[(name == "min" ? *a <= *b : *a >= *b) ? 0 : 1];
  }
  // Keep the compact calculator instructions in emitted code. Diagnostics
  // use the eight digits returned by F π and 1 F e^x, not host constants.
  if (validate && args.empty() && (name == "pi" || name == "e"))
    return number_expression(name == "pi" ? "3.1415926" : "2.7182818");
  if (name == "int" && args.size() == 1 && args.front().kind == "binary" &&
      args.front().op == "/") {
    // A repeating quotient need not be representable to truncate it. For
    // six-digit integers a non-integral n/d is at least 1/|d| from either
    // integer boundary, more than ten units of its last displayed digit.
    const auto n = decimal_from_expression(*args.front().left);
    const auto d = decimal_from_expression(*args.front().right);
    if (n && d && !n->scale && !d->scale && d->num != 0 &&
        abs_int128(n->num) < 1'000'000 && abs_int128(d->num) < 1'000'000)
      return decimal_number_expression({.num = n->num / d->num, .scale = 0});
  }
  std::vector<DecimalValue> values;
  values.reserve(args.size());
  for (const Expression& arg : args) {
    std::optional<DecimalValue> value = decimal_from_expression(arg);
    if (!value.has_value())
      return std::nullopt;
    values.push_back(*value);
  }

  if (grd_angle_mode && values.size() == 1U) {
    if (name == "acos" && is_decimal_zero(values.front())) {
      ++grd_assumptions;
      return number_expression("100");
    }
    if (name == "cos" && compare_decimal(values.front(), decimal(100)) == 0) {
      ++grd_assumptions;
      return number_expression("0");
    }
  }

  std::optional<DecimalValue> result;
  if (name == "grid_norm" || name == "grid_wrap") {
    const auto width = emit::grid_norm_call_width(args);
    if (!width)
      return std::nullopt;
    const auto integer = truncate_decimal(values.front());
    if (!integer || abs_int128(integer->num) > 99'999'999)
      return std::nullopt;
    const auto remainder = integer->num % *width;
    result = decimal(static_cast<int>(remainder > 0 ? remainder : remainder + *width));
  } else if (name == "abs" && values.size() == 1U)
    result = abs_decimal(values.front());
  else if (name == "sign" && values.size() == 1U)
    result = decimal(decimal_sign(values.front()));
  else if (name == "int" && values.size() == 1U)
    result = truncate_decimal(values.front());
  else if (name == "frac" && values.size() == 1U)
    result = fractional_decimal(values.front());
  else if (name == "sqr" && values.size() == 1U)
    result = multiply_decimal(values.front(), values.front());
  else if (name == "sqrt" && values.size() == 1U)
    result = square_root_decimal(values.front(), validate);
  else if (name == "inv" && values.size() == 1U)
    result = divide_decimal(decimal(1), values.front(), validate);
  else if (name == "pow10" && values.size() == 1U)
    result = pow10_decimal(values.front());
  else if (name == "pow" && values.size() == 2U) {
    // Only the integer chain accepts a negative base on this machine.
    // Keep the emitted F x^y domain and the cost model unchanged.
    const auto exponent = emit::integer_power_exponent(numeric_literal_value(args[1]));
    if (validate && decimal_sign(values[0]) < 0 && exponent) {
      result = pow_decimal_integer(negate_decimal(values[0]), values[1]);
      if (result && *exponent % 2 != 0)
        result = negate_decimal(*result);
    } else {
      result = pow_decimal_integer(values[0], values[1]);
    }
  }
  else if (name == "max0" && values.size() == 2U)
    result = (is_decimal_zero(values.at(0)) || is_decimal_zero(values.at(1)))
                 ? decimal(0)
                 : (compare_decimal(values.at(0), values.at(1)) >= 0 ? values.at(0)
                                                                      : values.at(1));
  else if (name == "min0" && values.size() == 2U)
    result = (is_decimal_zero(values.at(0)) || is_decimal_zero(values.at(1)))
                 ? decimal(0)
                 : (compare_decimal(values.at(0), values.at(1)) <= 0 ? values.at(0)
                                                                      : values.at(1));
  else if (name == "max" && values.size() == 2U)
    result = compare_decimal(values.at(0), values.at(1)) >= 0 ? values.at(0) : values.at(1);
  else if (name == "min" && values.size() == 2U)
    result = compare_decimal(values.at(0), values.at(1)) <= 0 ? values.at(0) : values.at(1);
  else if (name == "bit_and" && values.size() == 2U)
    result = fold_bitwise(values.at(0), values.at(1), "and");
  else if (name == "bit_or" && values.size() == 2U)
    result = fold_bitwise(values.at(0), values.at(1), "or");
  else if (name == "bit_xor" && values.size() == 2U)
    result = fold_bitwise(values.at(0), values.at(1), "xor");
  else if (name == "bit_not" && values.size() == 1U)
    result = fold_bitwise_not(values.front());

  return result.has_value() ? decimal_number_expression(*result) : std::nullopt;
}

class ConstantFolder {
 public:
  ConstantFolder(bool grd_angle_mode, const std::map<std::string, Expression>& constants,
                 ConstantFoldMode mode, bool recognize_centered_packed_scores)
      : grd_angle_mode_(grd_angle_mode), constants_(constants), mode_(mode),
        recognize_centered_packed_scores_(recognize_centered_packed_scores) {}

  ConstantFoldResult fold_program(V2Program& program) {
    program_ = &program;
    for (const auto& rule : program.rules) {
      functions_.insert(rule.name);
      written_.insert(rule.params.begin(), rule.params.end());
      if (mode_ == ConstantFoldMode::Full && rule.params.empty() && rule.body.size() == 1 &&
          rule.body.front().kind == "v2_return" && rule.body.front().expr) {
        auto value = parse_expression(*rule.body.front().expr, rule.line);
        if (value.kind == "unary" && value.op == "-" && value.expr && value.expr->kind == "number") {
          if (auto literal = negate_number_expression(*value.expr))
            value = *literal;
        }
        if (value.kind == "number")
          literal_returns_.emplace(rule.name, std::move(value));
      }
    }
    for (const auto& field : program.state)
      if (!field.bank &&
          (field.type == "counter" || field.type == "flag" || field.type == "packed"))
        fields_.emplace(field.name, &field);
    // A counter can momentarily cross its declared limit before the guard
    // that resets it (e.g. minute++ followed by if minute >= 60).
    const auto record_writes = [&](const V2Statement& s) {
      visit_writes(s, [&](const auto& name) { written_.insert(name); });
    };
    for (const auto& rule : program.rules)
      visit_statements(rule.body, record_writes);
    call_writes_ = written_;
    // A call can occur inside an operand. For loops and branches invalidate
    // writes across the whole region, including the loop back edge. For a
    // straight-line assignment its RHS still sees the previous value.
    for (const auto& s : program.body) {
      if (!s.body.empty() || !s.then_body.empty() || !s.else_body.empty() ||
          !s.cases.empty() || s.otherwise) {
        const std::span region(&s, 1);
        visit_statements(region, record_writes);
      }
    }
    // Retain a declared interval across stores only when every store
    // preserves it, including calls and writes on a loop back edge.
    const auto unstable = unstable_scalar_ranges(program, constants_);
    for (const auto& [name, field] : fields_)
      if ((field->type == "counter" || field->type == "flag") && !unstable.contains(name))
        invariant_.insert(name);
    indirect_writes_ = written_;
    ranges_ = fields_;
    for (const auto& name : written_)
      if (!invariant_.contains(name))
        ranges_.erase(name);
    visit_statements(program.body, record_writes);
    // The two-argument score is a main-program helper with its center
    // stored in lowering context. Setup needs the complete expression.
    const bool recognize_scores = recognize_centered_packed_scores_;
    recognize_centered_packed_scores_ = false;
    for (V2StateField& field : program.state) {
      if (field.initial.has_value())
        fold_expression_text(*field.initial, field.line);
    }
    recognize_centered_packed_scores_ = recognize_scores;
    if (mode_ == ConstantFoldMode::Full) {
      for (const auto& [name, field] : fields_) {
        if (field->type != "packed" || written_.contains(name) || !field->initial ||
            field->initial_stack)
          continue;
        const auto initial = parse_expression(*field->initial, field->line);
        if (initial.kind == "number")
          fixed_values_.emplace(name, initial);
        else if (initial.kind == "unary" && initial.op == "-" && initial.expr &&
                 initial.expr->kind == "number")
          if (auto literal = negate_number_expression(*initial.expr))
            fixed_values_.emplace(name, *literal);
      }
      // Exponents and indices can use read-only counters too. Keep this
      // information local to the proof, not to ordinary range folding.
      immutable_values_ = fixed_values_;
      for (const auto& [name, field] : fields_) {
        if (field->type == "packed" || written_.contains(name) ||
            !field->initial || field->initial_stack)
          continue;
        if (auto literal = fold_numeric_constant(parse_expression(*field->initial, field->line),
                                                constants_))
          immutable_values_.emplace(name, *literal);
      }
      collect_bank_exponents(program);
      for (const auto& rule : program.rules) {
        if (rule.body.size() != 1 ||
            rule.body.front().kind != "v2_return" || !rule.body.front().expr)
          continue;
        const auto value = parse_expression(*rule.body.front().expr, rule.line);
        const auto scalar = [&](const Expression& e) {
          return scalar_read(e) || (e.kind == "identifier" &&
                 std::find(rule.params.begin(), rule.params.end(), e.name) != rule.params.end());
        };
        if (is_comparison_operator(value.op) && value.left && value.right &&
            scalar(*value.left) && scalar(*value.right))
          scalar_predicates_.insert(rule.name);
        return_formulas_.emplace(rule.name, ReturnFormula{rule.params, value});
      }
    }
    fold_statements(program.body);
    // Keep ordinary min/max visible to algebraic identities such as
    // min(i, max(i, j)) = i before selecting the shorter hardware form.
    if (mode_ == ConstantFoldMode::Full) {
      fold_selected_element(program.body);
      fold_single_pass_extrema(program.body);
      fold_terminal_extrema(program.body);
      fold_prompt_region(program.body);
    }
    for (const auto& name : written_)
      if (!invariant_.contains(name))
        ranges_.erase(name);
    for (auto& rule : program.rules) {
      folding_rule_ = &rule;
      fold_statements(rule.body);
    }
    folding_rule_ = nullptr;
    return result_;
  }

  std::optional<Expression> numeric_constant(const Expression& expression, ConstantFoldCost cost,
                                             bool validate = false) {
    // A named constant must become one literal even when its decimal spelling
    // costs more keystrokes than evaluating the original arithmetic.
    evaluating_constant_ = cost == ConstantFoldCost::Ignore;
    validating_ = validate;
    auto result = fold_expression(expression);
    if (result.kind == "number")
      return result;
    return std::nullopt;
  }

 private:
  bool grd_angle_mode_ = false;
  const std::map<std::string, Expression>& constants_;
  ConstantFoldMode mode_ = ConstantFoldMode::Full;
  bool recognize_centered_packed_scores_ = false;
  bool evaluating_constant_ = false;
  bool validating_ = false;
  ReachingValues<IntegerBounds> rolls_;
  static std::string location_key(const Expression& e) {
    if (e.kind == "identifier")
      return e.name;
    if (e.kind == "indexed" && e.index)
      return bank_member_key(e.base, e.field) + "[" + expression_key(*e.index) + "]";
    return {};
  }
  const V2Program* program_ = nullptr;
  const V2Rule* folding_rule_ = nullptr;
  std::set<std::string> functions_;
  std::set<std::string> scalar_predicates_;
  std::map<std::string, Expression> literal_returns_;
  std::set<std::string> written_;
  std::set<std::string> indirect_writes_;
  std::set<std::string> call_writes_;
  std::set<std::string> invariant_;
  std::map<std::string, Expression> fixed_values_;
  std::map<std::string, Expression> immutable_values_;
  struct ReturnFormula {
    std::vector<std::string> params;
    Expression value;
  };
  std::map<std::string, ReturnFormula> return_formulas_;
  BoundedFields fields_;
  BoundedFields ranges_;
  ConstantFoldResult result_;

  Expression folded(Expression expression) {
    ++result_.applied;
    return expression;
  }

  void visit_writes(const V2Statement& s, const auto& visit) const {
    if (s.target && (s.kind == "v2_assign" || s.kind == "v2_update" || s.kind == "v2_read")) {
      // Short-circuit expressions materialize their result by assigning
      // 0 or 1 to a flag on each path. Both writes preserve its range.
      const auto field = fields_.find(*s.target);
      if (s.kind != "v2_assign" || (s.expr != "0" && s.expr != "1") ||
          field == fields_.end() || field->second->type != "flag")
        visit(*s.target);
    }
    for (const auto& output : s.outputs)
      visit(output.target);
    for (const auto& name : s.clobbers)
      visit(name);
  }

  // Constant subscripts already have storage names. A dynamic store
  // anywhere (including in a callee) can change any member of its bank.
  void collect_bank_exponents(const V2Program& program) {
    std::set<std::string> indirect;
    for (const auto& name : written_) {
      if (name.find('[') == std::string::npos)
        continue;
      const auto target = parse_expression(name, 0);
      if (target.kind == "indexed")
        indirect.insert(bank_member_key(target.base, target.field));
    }
    for (const auto& field : program.state) {
      if (!field.bank || !field.initial || field.initial_stack ||
          indirect.contains(state_bank_key(field)))
        continue;
      const auto& bank = *field.bank;
      const auto values = indexed_initializer_list_values(*field.initial, bank.max - bank.min + 1);
      if (!values && field.initial->starts_with('['))
        continue;
      for (int i = bank.min; i <= bank.max; ++i) {
        const auto name = state_bank_element_name(field, i);
        if (written_.contains(name))
          continue;
        const auto& text = values ? values->at(static_cast<std::size_t>(i - bank.min)) : *field.initial;
        // Each list item may name an initial stack slot. This is setup
        // syntax, not an expression or a known exponent.
        if (text.starts_with("stack."))
          continue;
        const auto init = fold_numeric_constant(parse_expression(text, field.line), constants_);
        if (init) {
          immutable_values_.emplace(name, *init);
          // A subscript such as 1+0 may only become constant on this pass,
          // after the first conversion of bank accesses to storage names.
          immutable_values_.emplace(state_bank_key(field) + "[" + std::to_string(i) + "]", *init);
        }
      }
    }
  }

  // Evaluate the index and the exponent with the same decimal arithmetic.
  // Never substitute through an effect, a mutable slot or a recursive call.
  std::optional<Expression> immutable_number(const Expression& e, unsigned& budget,
      const std::map<std::string, Expression>& locals = {}) {
    if (!budget)
      return std::nullopt;
    --budget;
    if (e.kind == "number")
      return e;
    if (e.kind == "call") {
      const auto fn = return_formulas_.find(e.callee);
      if (fn == return_formulas_.end() || fn->second.params.size() != e.args.size())
        return std::nullopt;
      // Even an unused parameter is evaluated. Require every argument to
      // be an immutable number before removing the call (including draws).
      std::map<std::string, Expression> arguments;
      for (std::size_t i = 0; i < e.args.size(); ++i) {
        auto arg = immutable_number(e.args[i], budget, locals);
        if (!arg)
          return std::nullopt;
        arguments.emplace(fn->second.params[i], std::move(*arg));
      }
      return immutable_number(fn->second.value, budget, arguments);
    }
    if (e.kind == "unary" && e.op == "-" && e.expr) {
      if (auto n = immutable_number(*e.expr, budget, locals))
        return negate_number_expression(*n);
    }
    if (e.kind == "binary" && e.left && e.right &&
        (e.op == "+" || e.op == "-" || e.op == "*" || e.op == "/" || e.op == "%")) {
      auto a = immutable_number(*e.left, budget, locals);
      auto b = immutable_number(*e.right, budget, locals);
      if (a && b)
        return fold_numeric_binary(e.op, *a, *b);
    }
    if (e.kind != "identifier" && e.kind != "indexed")
      return std::nullopt;
    if (e.kind == "identifier")
      if (const auto local = locals.find(e.name); local != locals.end())
        return local->second;
    auto key = e.name;
    if (e.kind == "indexed") {
      if (!e.index)
        return std::nullopt;
      const auto index = immutable_number(*e.index, budget, locals);
      const auto i = index ? numeric_index_value(*index) : std::nullopt;
      if (!i)
        return std::nullopt;
      key = bank_member_key(e.base, e.field) + "[" + std::to_string(*i) + "]";
    }
    if (const auto it = immutable_values_.find(key); it != immutable_values_.end())
      return it->second;
    if (const auto it = constants_.find(key); it != constants_.end())
      return immutable_number(it->second, budget);
    return std::nullopt;
  }

  std::optional<Expression> immutable_exponent(const Expression& e) {
    if (!program_ || e.kind == "number")
      return std::nullopt;
    unsigned budget = 64;
    auto value = immutable_number(e, budget);
    return value && emit::integer_power_exponent(numeric_literal_value(*value)) ? value
                                                                              : std::nullopt;
  }

  // Only identities that keep the base evaluation count unchanged are
  // allowed. All three source spellings use the same hardware square.
  const Expression* square_base(const Expression& e) const {
    if (e.kind == "binary" && e.op == "*" && e.left && e.right &&
        scalar_read(*e.left) && expression_key(*e.left) == expression_key(*e.right))
      return e.left.get();
    if (e.kind == "call" && !functions_.contains(e.callee) &&
        ((e.callee == "sqr" && e.args.size() == 1) ||
         (e.callee == "pow" && e.args.size() == 2 && is_numeric_value(e.args[1], 2))))
      return &e.args.front();
    return nullptr;
  }

  static const Expression* negated_operand(const Expression& input) {
    const auto minus_one = [](const Expression& factor) {
      return is_numeric_value(factor, -1) ||
             (factor.op == "-" && factor.expr && is_numeric_value(*factor.expr, 1));
    };
    const Expression* negated = input.op == "-" ? input.expr.get() : nullptr;
    if (input.left && input.right) {
      if ((input.op == "-" && is_numeric_value(*input.left, 0)) ||
          (input.op == "*" && minus_one(*input.left)))
        negated = input.right.get();
      else if ((input.op == "*" || input.op == "/") && minus_one(*input.right))
        negated = input.left.get();
    }
    return negated;
  }

  bool may_have_extended_order(const Expression& e) const {
    // These functions can forward the operand without normalizing its
    // order. A remainder smaller than its divisor is also the dividend.
    if (e.kind == "call" && !functions_.contains(e.callee) &&
        (e.callee == "abs" || e.callee == "frac" || e.callee == "min" || e.callee == "max"))
      return std::ranges::any_of(e.args, [&](const auto& a) { return may_have_extended_order(a); });
    if (e.op == "%" && e.left)
      return may_have_extended_order(*e.left);
    if (e.callee == "pow" && e.args.size() == 2 && !functions_.contains(e.callee) &&
        emit::integer_power_exponent(numeric_literal_value(e.args[1])).value_or(0) > 1)
      return !integer_bounds(e.args.front(), constants_, ranges_);
    if (const auto* base = square_base(e))
      return !integer_bounds(*base, constants_, ranges_);
    if (e.kind != "binary" || (e.op != "*" && e.op != "/") || !e.left || !e.right)
      return false;
    const auto a = numeric_literal_value(*e.left);
    const auto b = numeric_literal_value(*e.right);
    // Multiplication by a magnitude >= 1 or division by a magnitude <= 1
    // cannot make a normal, nonzero operand smaller.
    if (b && (e.op == "*" ? std::abs(*b) >= 1 : std::abs(*b) <= 1))
      return may_have_extended_order(*e.left);
    if (a && e.op == "*" && std::abs(*a) >= 1)
      return may_have_extended_order(*e.right);
    return !integer_bounds(*e.left, constants_, ranges_) ||
           !integer_bounds(*e.right, constants_, ranges_);
  }

  bool scalar_read(const Expression& e) const {
    return e.kind == "number" || (e.kind == "identifier" && fields_.contains(e.name));
  }

  std::optional<IntegerBounds> roll_bounds(const Expression& e) const {
    if (const auto* fact = rolls_.find(location_key(e)))
      return *fact;
    const auto* value = &e;
    // Inspect a chain of nullary return formulas without changing the
    // number or order of their evaluations. Bound recursion by rule count.
    auto remaining = return_formulas_.size();
    while (value->kind == "call" && value->args.empty() && remaining) {
      const auto fn = return_formulas_.find(value->callee);
      if (fn == return_formulas_.end() || !fn->second.params.empty())
        break;
      value = &fn->second.value;
      --remaining;
    }
    static const std::set<std::string> draws{"random"};
    if (!expression_calls_any(*value, draws) || expression_calls_any(*value, functions_))
      return std::nullopt;
    return integer_bounds(*value, constants_, ranges_);
  }

  // Knowing that an expression depends on a roll suffices to expose
  // immutable operands. Never use the source roll's interval as the
  // range of the enclosing arithmetic.
  bool depends_on_roll(const Expression& e) const {
    if (roll_bounds(e))
      return true;
    if (rolls_.empty() || e.kind != "binary")
      return false;
    bool found = false;
    visit_expression_nodes(e, [&](const Expression& part) {
      if (part.kind == "identifier" || part.kind == "indexed")
        found |= rolls_.find(location_key(part)) != nullptr;
    });
    return found;
  }

  // Calls (including singleton random ranges), indexed reads and partial
  // operations can have effects even if their result has a known range.
  std::optional<IntegerBounds> scalar_bounds(const Expression& e) const {
    // All range-based rewrites must see the same fact, whether the draw
    // lives in a scalar, a fixed bank slot or that slot's lowered name.
    if (!rolls_.empty())
      if (const auto* fact = rolls_.find(location_key(e)))
        return *fact;
    if (ranges_.empty())
      return std::nullopt;
    if (scalar_read(e))
      return integer_bounds(e, constants_, ranges_);
    if (e.kind != "binary" || (e.op != "+" && e.op != "-") || !e.left || !e.right ||
        !scalar_read(*e.left) || !scalar_read(*e.right))
      return std::nullopt;
    const auto range = integer_bounds(e, constants_, ranges_);
    if (range && range->first >= -99999999 && range->second <= 99999999)
      return range;
    return std::nullopt;
  }

  std::optional<Expression> fold_bounded_call(const std::string& name,
                                              const std::vector<Expression>& args) const {
    const auto digit = [&](const Expression& arg) {
      const auto range = scalar_bounds(arg);
      return range && range->first >= 0 && range->second <= 9;
    };
    // Reading the digit just written discards the original number. It
    // must be a pure exact integer, and the digit must fit without carry.
    if (name == "digit_at" && args.size() == 2 && args[0].kind == "call" &&
        lower_ascii(args[0].callee) == "digit_set" && !functions_.contains(args[0].callee) &&
        args[0].args.size() == 3) {
      const auto& write = args[0].args;
      const auto place = numeric_index_value(args[1]);
      const auto prior = scalar_bounds(write[0]);
      if (place && *place >= 1 && *place <= 8 && numeric_index_value(write[1]) == place &&
          prior && prior->first >= 0 && prior->second <= 99999999 && digit(write[2]))
        return write[2];
    }
    // Restoring an existing digit is a no-op only for a stable, exact
    // integer and a valid position. In particular do not merge two draws.
    if (name == "digit_set" && args.size() == 3 && args[2].kind == "call" &&
        lower_ascii(args[2].callee) == "digit_at" && !functions_.contains(args[2].callee) &&
        args[2].args.size() == 2 && exact_integer_magnitude(args[0], ranges_) &&
        expression_key(args[0]) == expression_key(args[2].args[0])) {
      const auto place = numeric_index_value(args[1]);
      const auto range = integer_bounds(args[0], constants_, ranges_);
      if (place && *place >= 1 && *place <= 8 && numeric_index_value(args[2].args[1]) == place &&
          range && range->first >= 0)
        return args[0];
    }
    if ((name == "grid_norm" || name == "grid_wrap") && !args.empty() &&
        args[0].kind == "binary" && (args[0].op == "+" || args[0].op == "-")) {
      const auto width = emit::grid_norm_call_width(args);
      const auto& sum = args[0];
      if (width && exact_integer_magnitude(sum, ranges_)) {
        const auto shift = [&](const Expression& offset, const Expression& base) {
          const auto n = numeric_index_value(offset);
          const auto range = scalar_bounds(base);
          return n && *n % *width == 0 && range && range->first >= 1 && range->second <= *width;
        };
        if (shift(*sum.right, *sum.left))
          return *sum.left;
        if (sum.op == "+" && shift(*sum.left, *sum.right))
          return *sum.right;
      }
    }
    if (name == "digit_set" && args.size() == 3 && digit(args[2])) {
      const auto& prior = args[0];
      // Only a pure digit can be discarded. Keep both input statements
      // and the original evaluation of the number being modified.
      if (prior.kind == "call" && prior.callee == name && prior.args.size() == 3 &&
          args[1].kind == "number" && expression_key(args[1]) == expression_key(prior.args[1]) &&
          digit(prior.args[2])) {
        const auto place = numeric_literal_value(args[1]);
        const auto value = scalar_bounds(prior.args[0]);
        if (place && std::trunc(*place) == *place && *place >= 1 && *place <= 8 &&
            value && value->first >= 0 && value->second <= 99999999) {
          if (is_numeric_value(args[1], 1) && prior.args[0].kind == "number") {
            const auto upper = value->first / 10 * 10;
            return upper == 0 ? args[2] : add_expression(number_expression(std::to_string(upper)),
                                                          args[2]);
          }
          return Expression{.kind = "call", .callee = name,
                            .args = {prior.args[0], args[1], args[2]}};
        }
      }
    }
    if (name == "digit_set" && args.size() == 3 && is_numeric_value(args[1], 2) &&
        args[0].kind == "binary" && args[0].op == "+") {
      // Replacing the leading digit of 10*a+b discards a, provided the
      // operands are stable single digits and b cannot carry.
      const auto tens = [&](const Expression& e) {
        return e.kind == "binary" && e.op == "*" &&
               ((is_numeric_value(*e.left, 10) && digit(*e.right)) ||
                (is_numeric_value(*e.right, 10) && digit(*e.left)));
      };
      const auto& left = *args[0].left;
      const auto& right = *args[0].right;
      const auto& units = tens(left) ? right : left;
      if ((tens(left) || tens(right)) && digit(units) && digit(args[2])) {
        if (expression_key(units) == expression_key(args[2]))
          return binary_expression(units, "*", number_expression("11"));
        return add_expression(binary_expression(args[2], "*", number_expression("10")), units);
      }
    }
    if ((name == "digit_set" || name == "digit_at") &&
        args.size() == (name == "digit_set" ? 3U : 2U) && is_numeric_value(args[1], 1)) {
      if (digit(args[0]) && (args.size() == 2 || digit(args[2])))
        return args.size() == 2 ? args[0] : args[2];
    }
    if (args.size() == 1 && (name == "abs" || name == "int" || name == "frac")) {
      if (name == "abs" && args[0].kind == "unary" && args[0].op == "-" && args[0].expr) {
        const auto bounds = scalar_bounds(*args[0].expr);
        if (bounds && bounds->first >= 0)
          return *args[0].expr;
      }
      const auto a = scalar_bounds(args[0]);
      if (a && (args[0].kind == "identifier" || args[0].kind == "indexed")) {
        if (name == "frac")
          return number_expression("0");
        if (name == "int" || a->first >= 0)
          return args[0];
      }
    }
    if (args.size() != 2 || (name != "min" && name != "max"))
      return std::nullopt;
    // Idempotence needs only a stable duplicate, not a bound for the
    // other operand. Preserve the latter exactly once.
    for (unsigned i : {0U, 1U}) {
      const auto& x = args[i];
      const auto& inner = args[1 - i];
      if (scalar_read(x) && inner.callee == name && inner.args.size() == 2 &&
          !expression_calls_any(inner, functions_) &&
          (expression_key(x) == expression_key(inner.args[0]) ||
           expression_key(x) == expression_key(inner.args[1])))
        return inner;
    }
    // A nonnegative shift cannot improve a minimum that already
    // includes the unshifted value (dually for a maximum). Even if the
    // addition rounds back to the original word, the ordering holds.
    // Keep the entire inner call. Only drop bounded scalar arithmetic
    // when intervening calls cannot change either field.
    for (unsigned i : {0U, 1U}) {
      const auto& kept = args[i];
      const auto& shifted = args[1 - i];
      if ((shifted.op != "+" && shifted.op != "-") || !shifted.left || !shifted.right)
        continue;
      for (bool reverse : {false, true}) {
        if (reverse && shifted.op != "+")
          continue;
        const auto& base = reverse ? *shifted.right : *shifted.left;
        const auto& step = reverse ? *shifted.left : *shifted.right;
        if (base.kind != "identifier" || !scalar_read(base) || !scalar_read(step) ||
            call_writes_.contains(base.name) || call_writes_.contains(step.name))
          continue;
        const auto same = [&](const Expression& e) {
          return e.kind == "identifier" && e.name == base.name;
        };
        if (!same(kept) && !(kept.kind == "call" && kept.callee == name &&
                             !functions_.contains(name) && kept.args.size() == 2 &&
                             std::ranges::any_of(kept.args, same)))
          continue;
        const auto delta = scalar_bounds(step);
        if (!delta || delta->first < -99999999 || delta->second > 99999999)
          continue;
        const bool positive = (name == "min") == (shifted.op == "+");
        if (positive ? delta->first >= 0 : delta->second <= 0)
          return kept;
      }
    }
    // The opposite extremum contains the outer operand. Only discard
    // repeatable, finite reads, never a call or a rounded intermediate.
    for (unsigned i : {0U, 1U}) {
      const auto& inner = args[i];
      const auto& x = args[1 - i];
      if (inner.kind == "call" && inner.args.size() == 2 && !functions_.contains(inner.callee) &&
          lower_ascii(inner.callee) == (name == "min" ? "max" : "min") && scalar_bounds(x) &&
          scalar_bounds(inner.args[0]) && scalar_bounds(inner.args[1]) &&
          (expression_key(x) == expression_key(inner.args[0]) ||
           expression_key(x) == expression_key(inner.args[1])))
        return x;
    }
    if (args[0].kind == "identifier" && args[1].kind == "identifier" &&
        args[0].name == args[1].name && scalar_read(args[0]))
      return args[0];
    // Repeated comparisons of scalar reads are deterministic. Keep one
    // evaluation, and never coalesce calls with effectful arguments.
    if (args[0].kind == "call" && scalar_predicates_.contains(args[0].callee) &&
        expression_key(args[0]) == expression_key(args[1]) &&
        std::all_of(args[0].args.begin(), args[0].args.end(),
                    [&](const auto& arg) { return scalar_read(arg); }))
      return args[0];
    const auto a = scalar_bounds(args[0]), b = scalar_bounds(args[1]);
    if (!a || !b)
      return std::nullopt;
    if (a->second <= b->first)
      return args[name == "min" ? 0U : 1U];
    if (b->second <= a->first)
      return args[name == "min" ? 1U : 0U];
    return std::nullopt;
  }

  // Evaluate grouped expressions and comparisons in their original order
  // if all operands are fixed. Even a simple comparison can be asymmetric.
  // Avoid replacing individual register reads with expensive literals.
  std::optional<Expression> fold_fixed_expression(const std::string& op, const Expression& left,
                                                 const Expression& right) const {
    const auto grouped = [](const Expression& e) { return e.kind == "binary" || e.kind == "call"; };
    if (fixed_values_.empty() ||
        (!is_comparison_operator(op) && !grouped(left) && !grouped(right)) ||
        !is_numeric_constant(left, fixed_values_) || !is_numeric_constant(right, fixed_values_))
      return std::nullopt;
    auto value = fold_numeric_constant(binary_expression(left, op, right), fixed_values_);
    if (value && estimate_expression_cost(*value) <= estimate_binary_cost(left, right))
      return value;
    return std::nullopt;
  }

  std::optional<Expression> fold_comparison(const std::string& op, const Expression& left,
                                           const Expression& right) const {
    if (auto result = fold_fixed_expression(op, left, right))
      return result;
    // Only the zero threshold denotes membership. Overlapping intervals
    // with an integral midpoint need one distance test, not one per label.
    if ((op == ">=" || op == "<") && is_numeric_value(right, 0) && left.kind == "call" &&
        lower_ascii(left.callee) == "near_any" && !functions_.contains(left.callee) &&
        !functions_.contains("abs") && left.args.size() >= 4) {
      const auto& x = left.args[0];
      const auto values = scalar_bounds(x);
      const auto radius = numeric_index_value(left.args[1]);
      if (values && radius && *radius >= 0 && *radius <= 99999999) {
        std::set<long long> labels;
        for (std::size_t i = 2; i < left.args.size(); ++i) {
          const auto label = numeric_index_value(left.args[i]);
          if (!label || *label < -99999999 || *label > 99999999 ||
              values->second - *label > 99999999 || *label - values->first > 99999999)
            return std::nullopt;
          labels.insert(*label);
        }
        const auto low = *labels.begin(), high = *labels.rbegin();
        if ((high - low) % 2 == 0 && (high - low) / 2 + *radius <= 99999999 &&
            std::adjacent_find(labels.begin(), labels.end(), [&](auto a, auto b) {
              return b - a > 2LL * *radius + 1;
            }) == labels.end()) {
          const auto center = number_expression(std::to_string((low + high) / 2));
          const auto span = number_expression(std::to_string((high - low) / 2 + *radius));
          Expression distance{.kind = "call", .callee = "abs", .args = {subtract_expression(x, center)}};
          return binary_expression(distance, op == ">=" ? "<=" : ">", span);
        }
      }
    }
    if (op == "==" || op == "!=") {
      if (left.kind == "call" && right.kind == "call" && left.args.size() == 2 &&
          right.args.size() == 2 && !functions_.contains(left.callee) &&
          !functions_.contains(right.callee) &&
          ((lower_ascii(left.callee) == "min" && lower_ascii(right.callee) == "max") ||
           (lower_ascii(left.callee) == "max" && lower_ascii(right.callee) == "min"))) {
        const auto& a = left.args[0];
        const auto& b = left.args[1];
        const auto same = [&](const auto& x, const auto& y) {
          return expression_key(x) == expression_key(right.args[0]) &&
                 expression_key(y) == expression_key(right.args[1]);
        };
        if (scalar_bounds(a) && scalar_bounds(b) && (same(a, b) || same(b, a)))
          return binary_expression(a, op, b);
      }
      // A contiguous set touching a known end of an integer interval
      // needs one comparison. Avoid changing calls, gaps or large products.
      const auto& set = is_numeric_value(right, 0) ? left : right;
      if ((is_numeric_value(right, 0) || is_numeric_value(left, 0)) &&
          set.kind == "call" && set.callee == "eq_any" && !functions_.contains(set.callee) &&
          set.args.size() >= 3 && scalar_read(set.args.front())) {
        const auto range = scalar_bounds(set.args.front());
        if (range) {
          std::set<long long> labels;
          long long product = 1;
          for (std::size_t i = 1; i < set.args.size(); ++i) {
            const auto n = numeric_literal_value(set.args[i]);
            if (!n || std::trunc(*n) != *n || *n < static_cast<double>(range->first) ||
                *n > static_cast<double>(range->second)) {
              labels.clear();
              break;
            }
            const auto label = static_cast<long long>(*n);
            const auto span = std::max(label - range->first, range->second - label);
            if (span > 99999999 / product) {
              labels.clear();
              break;
            }
            product *= std::max(1LL, span);
            labels.insert(label);
          }
          if (!labels.empty() && *labels.rbegin() - *labels.begin() + 1 ==
                                     static_cast<long long>(labels.size())) {
            if (*labels.begin() == range->first)
              return binary_expression(set.args.front(), op == "==" ? "<=" : ">",
                                       number_expression(std::to_string(*labels.rbegin())));
            if (*labels.rbegin() == range->second)
              return binary_expression(set.args.front(), op == "==" ? ">=" : "<",
                                       number_expression(std::to_string(*labels.begin())));
            if (labels.size() >= 3 && labels.size() % 2 == 1 && !functions_.contains("abs")) {
              const auto center = *labels.begin() + static_cast<long long>(labels.size() / 2);
              auto offset = subtract_expression(set.args.front(), number_expression(std::to_string(center)));
              Expression distance{.kind = "call", .callee = "abs", .args = {std::move(offset)}};
              return binary_expression(distance, op == "==" ? "<=" : ">",
                                       number_expression(std::to_string(labels.size() / 2)));
            }
          }
        }
      }
      // K == K - i becomes i == 0 only if the subtraction is exact.
      const auto cancel = [&](const Expression& k, const Expression& sum) {
        return sum.kind == "binary" && (sum.op == "+" || sum.op == "-") &&
               sum.left && sum.right && expression_key(k) == expression_key(*sum.left) &&
               exact_integer_magnitude(sum, ranges_);
      };
      if (cancel(left, right))
        return binary_expression(*right.right, op, number_expression("0"));
      if (cancel(right, left))
        return binary_expression(*left.right, op, number_expression("0"));
    }
    // Every comparison yields exactly 0 or 1. Test the outer relation against
    // both values, using the same decimal comparison as literal folding.
    const bool swapped = is_comparison_operator(right.op);
    const auto& test = swapped ? right : left;
    const auto& literal = swapped ? left : right;
    if (!is_comparison_operator(test.op) || !test.left || !test.right)
      return std::nullopt;
    auto bound = decimal_from_expression(literal);
    if (literal.kind == "unary" && literal.op == "-" && literal.expr) {
      if (auto magnitude = decimal_from_expression(*literal.expr))
        bound = negate_decimal(*magnitude);
    }
    if (!bound)
      return std::nullopt;
    const auto check = [&](int value) {
      const auto a = swapped ? *bound : decimal(value);
      const auto b = swapped ? decimal(value) : *bound;
      const auto diff = calculator_sum(a, negate_decimal(b));
      return comparison_holds(op, diff ? decimal_sign(*diff) : compare_decimal(a, b));
    };
    const bool zero = check(0), one = check(1);
    if (zero == one) {
      // Discard only total, effect-free reads. A call, an indexed read or
      // a division can still be observable even when the answer is fixed.
      if (!scalar_read(*test.left) || !scalar_read(*test.right))
        return std::nullopt;
      return number_expression(one ? "1" : "0");
    }
    Expression result = test;
    if (zero)
      result.op = invert_comparison_op(test.op);
    return result;
  }

  std::optional<Expression> fold_bounded_comparison(const std::string& op, const Expression& left,
                                                    const Expression& right) const {
    const auto truth = [](bool value) { return number_expression(value ? "1" : "0"); };
    if (left.kind == "identifier" && right.kind == "identifier" && left.name == right.name &&
        fields_.contains(left.name))
      return truth(comparison_holds(op, 0));
    const auto bounds = [&](const Expression& e) {
      // A remainder with a literal divisor is total on the proved
      // integer domain. Keep calls and volatile indices observable.
      if (e.op == "%" && e.left && e.right && scalar_read(*e.left) &&
          e.right->kind == "number" && numeric_index_value(*e.right).value_or(0) != 0)
        return integer_bounds(e, constants_, ranges_);
      return scalar_bounds(e);
    };
    const auto a = bounds(left), b = bounds(right);
    if (!a || !b)
      return std::nullopt;
    if (a->second < b->first)
      return truth(comparison_holds(op, -1));
    if (b->second < a->first)
      return truth(comparison_holds(op, 1));
    // The intervals overlap. Equality is possible, and any other
    // possible ordering must agree with it for the result to be fixed.
    const bool equal = comparison_holds(op, 0);
    if ((a->first < b->second && comparison_holds(op, -1) != equal) ||
        (a->second > b->first && comparison_holds(op, 1) != equal))
      return std::nullopt;
    return truth(equal);
  }

  std::optional<Expression> centered_packed_score(const Expression& expression) {
    if (!recognize_centered_packed_scores_ || lower_ascii(expression.callee) != "sqr" ||
        expression.args.size() != 1U)
      return std::nullopt;
    const auto& difference = expression.args.front();
    if (difference.kind != "binary" || difference.op != "-" ||
        !difference.left || !difference.right)
      return std::nullopt;
    const auto& fraction = *difference.left;
    const Expression* bank = nullptr;
    const Expression* index = nullptr;
    if (fraction.kind == "call" && lower_ascii(fraction.callee) == "packed_digit" &&
        fraction.args.size() == 2U) {
      bank = &fraction.args[0];
      index = &fraction.args[1];
    } else if (fraction.kind == "call" && lower_ascii(fraction.callee) == "frac" &&
               fraction.args.size() == 1U) {
      const auto& quotient = fraction.args.front();
      if (quotient.kind == "binary" && quotient.op == "/" && quotient.left &&
          quotient.right && quotient.right->kind == "call" &&
          lower_ascii(quotient.right->callee) == "pow10" && quotient.right->args.size() == 1U) {
        bank = quotient.left.get();
        index = &quotient.right->args.front();
      }
    }
    if (!bank || !index) return std::nullopt;
    const Expression* center = difference.right.get();
    if (center->kind == "identifier") {
      const auto at = constants_.find(center->name);
      if (at == constants_.end()) return std::nullopt;
      center = &at->second;
    }
    const auto exact = decimal_from_expression(*center);
    if (!exact) return std::nullopt;
    const auto literal = decimal_number_expression(*exact);
    if (!literal) return std::nullopt;
    const auto word = expression_to_source(*literal);
    // Current shared scoring helpers carry one literal. Unmatched centers
    // keep their original arithmetic, not the selected helper's center.
    if (result_.packed_score_center && *result_.packed_score_center != word)
      return std::nullopt;
    result_.packed_score_center = word;
    ++result_.centered_packed_scores;
    return Expression{.kind = "call", .callee = "packed_score",
                      .args = {fold_expression(*bank), fold_expression(*index)}};
  }

  std::optional<Expression> fold_macro(const std::string& name,
                                       const std::vector<Expression>& args) {
    // Restrict an immutable mask to the proved domain of its bit index.
    // Read decimal nibbles directly. No floating conversion of the mask.
    if (name == "bit_has" && args.size() == 2 && args[0].kind == "identifier" &&
        args[1].kind == "identifier" && !written_.contains(args[0].name)) {
      const auto it = fields_.find(args[0].name);
      const auto domain = scalar_bounds(args[1]);
      if (domain && domain->first >= 0 && domain->second < 28 && it != fields_.end() &&
          it->second->initial && !it->second->initial_stack && !it->second->bank) {
        const auto mask = parse_expression(*it->second->initial, it->second->line);
        const auto bits = [&](const Expression& e, const auto& self) -> std::optional<unsigned> {
          if (e.kind == "number") {
            if (const auto n = decimal_from_expression(e)) {
              const auto digits = decimal_mantissa_digits(*n);
              if (digits.front() != 8 || n->scale > 7 || n->num < 0)
                return std::nullopt;
              unsigned word = 0;
              for (unsigned i = 1; i < 8; ++i)
                word |= static_cast<unsigned>(digits[i]) << (4 * (i - 1));
              return word;
            }
          }
          if (e.callee == "bit_or" && !functions_.contains(e.callee) && e.args.size() == 2) {
            const auto a = self(e.args[0], self), b = self(e.args[1], self);
            if (a && b)
              return *a | *b;
          }
          return std::nullopt;
        };
        if (auto word = bits(mask, bits)) {
          int only = -1;
          for (int i = static_cast<int>(domain->first); i <= domain->second; ++i)
            if (*word & (1U << i)) {
              if (only >= 0)
                return std::nullopt;
              only = i;
            }
          if (only >= 0)
            return binary_expression(args[1], "==", number_expression(std::to_string(only)));
        }
      }
    }
    // One bit occupies a decimal nibble after the leading 8. Build the
    // exact digits directly, including leading zeroes for the far bits.
    if ((name == "bit_mask" && args.size() == 1) || (name == "bit_has" && args.size() == 2)) {
      const auto index = numeric_index_value(args.back());
      if (!index || *index < 0 || *index >= 28)
        return std::nullopt;
      const auto place = static_cast<std::size_t>(1 + *index / 4);
      const int bit = 1 << (*index % 4);
      if (name == "bit_has") {
        const auto mask = decimal_from_expression(args.front());
        if (!mask)
          return std::nullopt;
        return number_expression((decimal_mantissa_digits(*mask).at(place) & bit) ? "1" : "0");
      }
      std::vector<int> digits(8);
      digits[0] = 8;
      digits[place] = bit;
      return decimal_number_expression(decimal_from_digits(digits, 7));
    }
    const bool digits = name == "digit_at" || name == "digit_set" || name == "digit_add" ||
                        name == "packed_digit" || name == "packed_add";
    const bool small_set = emit::small_set_macro_arity_ok(name, args.size());
    if (name != "sum" && !small_set &&
        ((!digits && !validating_) || emit::packed_grid_macro_arity(name) != args.size()))
      return std::nullopt;
    auto literals = args;
    for (auto& arg : literals) {
      if (arg.kind == "identifier" && fixed_values_.contains(arg.name))
        arg = fixed_values_.at(arg.name);
      if (arg.kind != "number")
        return std::nullopt;
    }
    if (name == "sum") {
      // Check every intermediate, in the same order as the emitted + chain.
      Expression result = number_expression("0");
      for (const auto& arg : literals) {
        auto next = fold_numeric_binary("+", result, arg);
        if (!next)
          return std::nullopt;
        result = std::move(*next);
      }
      return result;
    }
    // Expand through the same arithmetic as emission. Use a separate
    // evaluator so a partial expansion cannot change optimization reports.
    const auto expanded = small_set ? emit::small_set_expression_macro(name, literals)
                                    : emit::packed_grid_expression_macro(name, literals);
    if (!expanded)
      return std::nullopt;
    return validating_ ? validation_literal(*expanded, {}) : fold_numeric_constant(*expanded, {});
  }

  Expression fold_expression(Expression expression) {
    if (expression.kind == "number" || expression.kind == "string") {
      return expression;
    }
    if (expression.kind == "identifier") {
      if (mode_ != ConstantFoldMode::Full)
        return expression;
      const auto constant = constants_.find(expression.name);
      if (validating_ && constant != constants_.end() && constant->second.kind != "number")
        return fold_expression(constant->second);
      return constant == constants_.end() ? expression : constant->second;
    }
    if (expression.kind == "indexed" && expression.index != nullptr) {
      Expression index = fold_expression(*expression.index);
      expression.index = std::make_shared<Expression>(std::move(index));
      return expression;
    }
    if (expression.kind == "unary" && expression.expr != nullptr) {
      // Cancel before changing the inner minus into a multiplication.
      if (mode_ == ConstantFoldMode::Full && expression.op == "-" &&
          expression.expr->kind == "unary" && expression.expr->op == "-" && expression.expr->expr)
        return folded(fold_expression(*expression.expr->expr));
      Expression inner = fold_expression(*expression.expr);
      if (mode_ == ConstantFoldMode::Full && expression.op == "!" && inner.kind == "number")
        return folded(number_expression(is_numeric_value(inner, 0) ? "1" : "0"));
      if (mode_ != ConstantFoldMode::Full || expression.op != "-") {
        expression.expr = std::make_shared<Expression>(std::move(inner));
        return expression;
      }
      if (inner.kind == "number") {
        if (std::optional<Expression> negated = negate_number_expression(inner))
          return folded(*negated);
      }
      if (inner.kind == "unary" && inner.op == "-" && inner.expr != nullptr)
        return folded(*inner.expr);
      // В↑ and /-/ can discard the extended order of an intermediate
      // product or quotient. Arithmetic consumes the complete word in Y.
      if (!validating_ && !evaluating_constant_ && may_have_extended_order(inner))
        return folded(binary_expression(std::move(inner), "*", number_expression("-1")));
      expression.expr = std::make_shared<Expression>(std::move(inner));
      return expression;
    }
    if (expression.kind == "call") {
      if (!expression_calls_any(expression, functions_)) {
        if (const auto score = centered_packed_score(expression))
          return *score;
      }
      // Resolve these sign identities before choosing a representation
      // for the negation. They cost less and avoid a stack transfer.
      if (mode_ == ConstantFoldMode::Full && !validating_ && !evaluating_constant_ &&
          !functions_.contains(expression.callee) && expression.args.size() == 1 &&
          (expression.callee == "abs" || expression.callee == "sign")) {
        const auto& input = expression.args.front();
        // Move the negation past both the extremum and the sign
        // before a negative tiny operand is spilled for К max.
        if ((input.callee == "min" || input.callee == "max") && input.args.size() == 2 &&
            !functions_.contains("min") && !functions_.contains("max")) {
          auto positive = [&](const Expression& arg) -> std::optional<Expression> {
            if (const auto* operand = negated_operand(arg))
              return *operand;
            if (numeric_literal_value(arg).value_or(1) < 0)
              return negate_number_expression(arg);
            return std::nullopt;
          };
          const auto a = positive(input.args[0]), b = positive(input.args[1]);
          if (a && b && (may_have_extended_order(*a) || may_have_extended_order(*b))) {
            Expression opposite{.kind = "call", .callee = input.callee == "min" ? "max" : "min",
                                .args = {*a, *b}};
            auto magnitude = fold_expression(Expression{.kind = "call", .callee = expression.callee,
                                                         .args = {std::move(opposite)}});
            if (expression.callee == "abs")
              return folded(std::move(magnitude));
            return folded(Expression{.kind = "unary", .op = "-",
                                     .expr = std::make_shared<Expression>(std::move(magnitude))});
          }
        }
        // For real x, min(x²,x) has the sign of x and max(x²,x)
        // has the sign of x². Decide this before a comparison spills a
        // hidden-order square to a register. Never duplicate a call.
        if (expression.callee == "sign" && (input.callee == "min" || input.callee == "max") &&
            input.args.size() == 2 && !functions_.contains(input.callee)) {
          for (std::size_t i = 0; i < 2; ++i) {
            const auto* base = square_base(input.args[i]);
            if (base && scalar_read(*base) && expression_key(*base) == expression_key(input.args[1 - i]))
              return folded(Expression{.kind = "call", .callee = "sign",
                                       .args = {input.callee == "min" ? *base : input.args[i]}});
          }
        }
        // Recognize the sign change before normalization inserts a stack
        // lift. В↑ followed by /-/ loses a hidden order below -99.
        const auto* negated = negated_operand(input);
        if (negated && (square_base(*negated) || may_have_extended_order(*negated))) {
          auto operand = fold_expression(*negated);
          if (expression.callee == "abs") {
            if (square_base(operand))
              return folded(std::move(operand));
            return folded(Expression{.kind = "call", .callee = "abs", .args = {std::move(operand)}});
          }
          return folded(unary_expression("-", Expression{.kind = "call", .callee = "sign",
                                                         .args = {std::move(operand)}}));
        }
      }
      for (Expression& arg : expression.args)
        arg = fold_expression(arg);
      if (const auto it = literal_returns_.find(expression.callee);
          it != literal_returns_.end() && expression.args.empty())
        return folded(it->second);
      if (functions_.contains(expression.callee)) {
        // В/О rounds an extended product/quotient to zero even with
        // no intervening store. Inline scalar, effect-free projections
        // before selecting calls, spills or the consumer's sign guard.
        const auto projection = return_formulas_.find(expression.callee);
        if (projection != return_formulas_.end() &&
            projection->second.params.size() == expression.args.size() &&
            std::ranges::all_of(expression.args, [&](const auto& a) { return scalar_read(a); })) {
          const auto& formula = projection->second;
          const auto& result = formula.value;
          // Leave a square of a forwarded parameter in call form.
          // Stack-entry lowering recognizes this unary transform and
          // emits x² directly in X, without a return or parameter stores.
          if (folding_rule_ && formula.params.size() == 1 && result.op == "*" &&
              result.left && result.right && result.left->kind == "identifier" &&
              result.right->kind == "identifier" && result.left->name == formula.params.front() &&
              result.right->name == formula.params.front() &&
              expression.args.front().kind == "identifier" &&
              std::ranges::find(folding_rule_->params, expression.args.front().name) !=
                  folding_rule_->params.end())
            return expression;
          const auto replace = [&](const Expression& part) {
            if (part.kind == "identifier")
              for (std::size_t n = 0; n < formula.params.size(); ++n)
                if (part.name == formula.params[n])
                  return expression.args[n];
            return part;
          };
          // Preserve the reaching roll through a single-return integer
          // projection. Re-enter builtin folding with scalar actuals only.
          if ((result.callee == "int" || result.callee == "frac") &&
              !functions_.contains(result.callee) && result.args.size() == 1) {
            const auto& input = result.args.front();
            if (input.op == "/" && input.left && input.right) {
              auto value = replace(*input.left), divisor = replace(*input.right);
              if (roll_bounds(value) && scalar_read(divisor) && scalar_read(value))
                return folded(fold_expression(Expression{
                    .kind = "call", .callee = result.callee,
                    .args = {binary_expression(value, "/", divisor)}}));
            }
          }
          if ((result.op == "*" || result.op == "/") && result.left && result.right) {
            auto left = replace(*result.left), right = replace(*result.right);
            if (scalar_read(left) && scalar_read(right)) {
              auto expanded = binary_expression(left, result.op, right);
              if (may_have_extended_order(expanded))
                return folded(std::move(expanded));
            }
          }
        }
        // Keep a decimal shift in the expression stack. A call boundary
        // can normalize an extended order to zero before the next shift.
        // Only a single use of the sole parameter is substituted.
        const auto fn = return_formulas_.find(expression.callee);
        if (fn != return_formulas_.end() && fn->second.params.size() == 1 &&
            expression.args.size() == 1) {
          const auto& scale = fn->second.value;
          if ((scale.op == "/" || scale.op == "*") && scale.left && scale.right &&
              scale.left->kind == "identifier" && scale.left->name == fn->second.params[0] &&
              scale.right->kind == "number") {
            const auto factor = numeric_literal_value(*scale.right);
            if (factor && *factor > 0 && (scale.op == "/" ? *factor > 1 : *factor < 1) &&
                !integer_bounds(expression.args.front(), constants_, ranges_))
              return folded(binary_expression(expression.args.front(), scale.op, *scale.right));
          }
        }
        return expression;
      }
      const std::string callee = lower_ascii(expression.callee);
      if ((callee == "min" || callee == "max") && expression.args.size() == 2) {
        for (std::size_t i = 0; i < 2; ++i) {
          auto& limit = expression.args[i];
          if (limit.kind != "identifier" || !roll_bounds(expression.args[1 - i]))
            continue;
          if (const auto it = immutable_values_.find(limit.name); it != immutable_values_.end())
            limit = folded(it->second);
        }
      }
      // For diagnostics a singleton draw has a known numeric value. Do
      // not drop its observable К СЧ when emitting executable code.
      if (validating_ && expression.args.size() == 1) {
        const auto& arg = expression.args.front();
        // The intermediate complement may contain A..F. For a canonical
        // mask the two complements preserve every payload bit and prefix.
        if (callee == "bit_not" && arg.kind == "call" &&
            lower_ascii(arg.callee) == "bit_not" && arg.args.size() == 1) {
          const auto value = numeric_literal_value(arg.args.front());
          if (value && *value >= 8 && *value < 9)
            return folded(arg.args.front());
        }
        if (callee == "int" && arg.kind == "call" && lower_ascii(arg.callee) == "random" &&
            arg.args.empty())
          return folded(number_expression("0"));
        if (is_numeric_value(arg, 1) && (callee == "ln" || callee == "lg" || callee == "acos"))
          return folded(number_expression("0"));
        if (is_numeric_value(arg, 0)) {
          if (callee == "cos" || callee == "exp")
            return folded(number_expression("1"));
          if (callee == "sin" || callee == "tg" || callee == "asin" || callee == "atg")
            return folded(number_expression("0"));
        }
      }
      if (validating_ && callee == "pow" && expression.args.size() == 2 &&
          is_numeric_value(expression.args.front(), 0)) {
        const auto exponent = emit::integer_power_exponent(numeric_literal_value(expression.args.back()));
        if (exponent && *exponent > 0)
          return folded(number_expression("0"));
      }
      const bool decimal_power =
          callee == "pow10" ||
          (callee == "pow" && expression.args.size() == 2U &&
           is_numeric_value(expression.args.front(), 10));
      if (mode_ == ConstantFoldMode::DecimalPowersOnly && !decimal_power)
        return expression;
      // Share the emitter's exact-chain eligibility. F x^y fails on a
      // negative base even when a read-only register holds an integer.
      if (callee == "pow" && expression.args.size() == 2) {
        if (const auto known = immutable_exponent(expression.args[1])) {
          expression.args[1] = *known;
          ++result_.applied;
        }
      }
      // Compare magnitudes before squaring: neither extended-order square
      // may survive a spill or the hardware maximum. Retain evaluation order.
      if ((callee == "min" || callee == "max") && expression.args.size() == 2 &&
          !functions_.contains("abs") && !functions_.contains("sqr")) {
        const auto* a = square_base(expression.args[0]);
        const auto* b = square_base(expression.args[1]);
        if (a && b && scalar_read(*a) && scalar_read(*b) &&
            (may_have_extended_order(expression.args[0]) ||
             may_have_extended_order(expression.args[1]))) {
          Expression choose{.kind = "call", .callee = callee,
                            .args = {Expression{.kind = "call", .callee = "abs", .args = {*a}},
                                     Expression{.kind = "call", .callee = "abs", .args = {*b}}}};
          return folded(Expression{.kind = "call", .callee = "sqr", .args = {std::move(choose)}});
        }
      }
      if ((callee == "int" || callee == "frac") && expression.args.size() == 1) {
        auto& input = expression.args.front();
        if (input.op == "/" && input.left && input.right && depends_on_roll(*input.left)) {
          unsigned budget = 32;
          if (auto d = immutable_number(*input.right, budget); d && input.right->kind != "number")
            input.right = std::make_shared<Expression>(folded(*d));
        }
      }
      if (callee == "int" && expression.args.size() == 1) {
        const auto& input = expression.args.front();
        // Preserve the single draw. For small nonnegative integers,
        // truncating twice by integral factors equals truncating once.
        if (input.op == "/" && input.left && input.right) {
          const auto& lhs = *input.left;
          const auto d = numeric_index_value(*input.right);
          const bool nested = lhs.callee == "int" && !functions_.contains("int") &&
                              lhs.args.size() == 1 && lhs.args[0].op == "/";
          const auto& inner = nested ? lhs.args[0] : lhs;
          if (d && *d > 0 && *d <= 100 && (nested || inner.op == "*") && inner.left && inner.right) {
            const bool reversed = !nested && inner.left->kind == "number";
            const auto factor = numeric_index_value(reversed ? *inner.left : *inner.right);
            const auto& roll = reversed ? *inner.right : *inner.left;
            const auto range = roll_bounds(roll);
            if (factor && *factor > 0 && *factor <= 100 && range && range->first >= 0 &&
                range->second <= 99 && (nested || *d % *factor == 0)) {
              const int divisor = nested ? *d * *factor : *d / *factor;
              if (divisor >= 2 && divisor <= 9 && range->second < 10 * divisor) {
                expression.args.front() =
                    binary_expression(roll, "/", number_expression(std::to_string(divisor)));
                return folded(std::move(expression));
              }
            }
          }
        }
        // These finite reciprocal products are exact in BCD for small rolls.
        if (input.op == "*" && input.left && input.right) {
          const bool left = input.right->kind == "number";
          const auto& value = left ? input.left : input.right;
          const auto& factor = left ? input.right : input.left;
          // A direct draw has no storage key. Use the same exact quotient
          // as for a stored roll, avoiding another К {x} on the RNG path.
          const auto range = roll_bounds(*value);
          if (range && range->first >= 0 && range->second <= 99 && factor->kind == "number") {
            for (int d : {2, 4, 5, 8, 10}) {
              if (range->second >= 10 * d || !is_numeric_value(*factor, 1.0 / d))
                continue;
              expression.args.front() = Expression{
                  .kind = "binary", .op = "/", .left = value,
                  .right = std::make_shared<Expression>(number_expression(std::to_string(d)))};
              return folded(std::move(expression));
            }
          }
        }
      }
      // Normalize identities before a consumer chooses its lowering. Keep
      // effectful operands exactly once (including a singleton К СЧ).
      if (mode_ == ConstantFoldMode::Full && !validating_ && !evaluating_constant_) {
        const auto& args = expression.args;
        if (callee == "abs" && args.size() == 1) {
          if (const auto* n = negated_operand(args.front())) {
            if (const auto range = roll_bounds(*n); range && range->first >= 0)
              return folded(*n);
          }
        }
        if (callee == "pow" && args.size() == 2 && is_numeric_value(args[1], 1))
          return folded(args[0]);
        // Equal pure squares need no comparison or register spill. A
        // store would discard the hidden exponent of a tiny square.
        if ((callee == "min" || callee == "max") && args.size() == 2) {
          const auto* a = square_base(args[0]);
          const auto* b = square_base(args[1]);
          if (a && b && scalar_read(*a) && expression_key(*a) == expression_key(*b))
            return folded(args[0]);
        }
        // К max can order a hidden negative square as a large value.
        // Clamp the magnitude of the base before squaring for a unit bound.
        if (callee == "min" && args.size() == 2 && !functions_.contains("abs") &&
            !functions_.contains("sqr")) {
          for (std::size_t i = 0; i < 2; ++i) {
            const auto* base = square_base(args[i]);
            if (base && scalar_read(*base) && is_numeric_value(args[1 - i], 1) &&
                !scalar_bounds(*base)) {
              Expression magnitude{.kind = "call", .callee = "abs", .args = {*base}};
              Expression clamp{.kind = "call", .callee = "min",
                               .args = {std::move(magnitude), args[1 - i]}};
              return folded(Expression{.kind = "call", .callee = "sqr", .args = {std::move(clamp)}});
            }
          }
        }
        if (callee == "abs" && args.size() == 1 && args[0].op == "-" && args[0].expr &&
            !expression_calls_any(*args[0].expr, functions_)) {
          const auto bounds = integer_bounds(*args[0].expr, constants_, ranges_);
          if (bounds && bounds->first >= 0)
            return folded(*args[0].expr);
        }
        if ((callee == "min" || callee == "max") && args.size() == 2) {
          for (std::size_t n = 0; n < 2; ++n) {
            const auto& value = args[n];
            const auto& limit = args[1 - n];
            // Only discard a stable scalar. A fractional part has magnitude
            // below one even when the argument itself has no integral range.
            if (!scalar_read(limit))
              continue;
            const auto bound = integer_bounds(limit, constants_, ranges_);
            if (!bound)
              continue;
            if (value.callee == "frac" && value.args.size() == 1 && !functions_.contains("frac") &&
                (callee == "min" ? bound->first >= 1 : bound->second <= -1))
              return folded(value);
            if (const auto literal = numeric_literal_value(value);
                literal && (callee == "min" ? *literal <= static_cast<double>(bound->first)
                                             : *literal >= static_cast<double>(bound->second)))
              return folded(value);
            if (limit.kind != "number")
              continue;
            auto bounds = roll_bounds(value);
            if (!bounds && !expression_calls_any(value, functions_))
              bounds = integer_bounds(value, constants_, ranges_);
            if (bounds && (callee == "min" ? bounds->second <= bound->first
                                            : bounds->first >= bound->second))
              return folded(value);
          }
        }
      }
      // Fractional turns are invariant under wrapping by a whole
      // period when both quotients have exact terminating decimals.
      if (callee == "frac" && expression.args.size() == 1) {
        auto& q = expression.args.front();
        if (q.op == "/" && q.left && q.right && q.left->callee == "grid_norm" &&
            !functions_.contains("grid_norm") && q.left->args.size() == 2) {
          const auto& x = q.left->args[0];
          const auto period = numeric_index_value(q.left->args[1]);
          const auto range = scalar_bounds(x);
          if (period && *period >= 2 && *period <= 100 && numeric_index_value(*q.right) == period &&
              range && range->first >= 1 && range->second <= 999999 &&
              exact_decimal_division(std::max<long long>(*period, range->second), *period)) {
            q.left = std::make_shared<Expression>(x);
            ++result_.applied;
          }
        }
      }
      // A ranged draw is already integral. Even a redundant К |x| or
      // the long int() sequence can change Y before the next К СЧ.
      if (!validating_ && !evaluating_constant_ &&
          (((callee == "int" || callee == "abs") && expression.args.size() == 1) ||
           ((callee == "grid_norm" || callee == "grid_wrap") && !expression.args.empty()) ||
           (callee == "digit_at" && expression.args.size() == 2 &&
            is_numeric_value(expression.args[1], 1)))) {
        const auto& input = expression.args[0];
        const auto roll = roll_bounds(input);
        if (roll || !expression_calls_any(input, functions_)) {
          const auto bounds = roll ? roll : integer_bounds(input, constants_, ranges_);
          const auto width = (callee == "grid_norm" || callee == "grid_wrap")
                                 ? emit::grid_norm_call_width(expression.args) : std::nullopt;
          if (bounds && width && bounds->first >= 1 && bounds->second <= *width)
            return folded(input);
          if (bounds && (roll || !expression_is_call_free(input)) &&
              (callee == "int" || (callee == "abs" && bounds->first >= 0) ||
               (callee == "digit_at" && bounds->first >= 0 && bounds->second <= 9)))
            return folded(input);
        }
      }
      // A division can be cheaper than entering its decimal value, while
      // the enclosing fraction can cost more than that same literal.
      if (callee == "frac" && expression.args.size() == 1 && !evaluating_constant_ &&
          expression.args.front().op == "/" && is_numeric_constant(expression, constants_)) {
        if (auto literal = fold_numeric_constant(expression, constants_);
            literal && estimate_expression_cost(*literal) <= estimate_expression_cost(expression))
          return folded(*literal);
      }
      if ((callee == "max" || callee == "min") && expression.args.size() == 2 &&
          !fixed_values_.empty() && is_numeric_constant(expression, fixed_values_)) {
        if (auto value = fold_numeric_constant(expression, fixed_values_))
          return folded(*value);
      }
      if (auto macro = fold_macro(callee, expression.args))
        return folded(*macro);
      // Reuse the same proof as for a left-associated + chain. Keep the
      // original sum for calls, unknown magnitudes and rounded intermediates.
      if (callee == "sum" && expression.args.size() >= 2 && !ranges_.empty()) {
        Expression chain = expression.args.front();
        for (std::size_t i = 1; i < expression.args.size(); ++i)
          chain = add_expression(std::move(chain), expression.args[i]);
        if (exact_integer_magnitude(chain, ranges_))
          if (auto compact = fold_linear_expression(chain, ranges_);
              compact && estimate_expression_cost(*compact) < estimate_expression_cost(chain))
            return folded(*compact);
      }
      int grd_assumptions = 0;
      if (std::optional<Expression> constant =
              fold_pure_constant_call(expression.callee, expression.args, grd_angle_mode_,
                                      grd_assumptions, validating_)) {
        result_.grd_angle_assumptions += grd_assumptions;
        return folded(*constant);
      }
      if (mode_ == ConstantFoldMode::Full && (!rolls_.empty() || !fields_.empty()))
        if (auto simplified = fold_bounded_call(callee, expression.args))
          return folded(*simplified);
      return expression;
    }
    if (expression.kind == "binary" && expression.left != nullptr && expression.right != nullptr) {
      // Only pair repeatable scalar reads, never two calls or a volatile
      // index. Integer bounds also rule out a rounded comparison at a tie.
      if (!immutable_values_.empty() &&
          (expression.op == "*" || expression.op == "%" || expression.op == "/" ||
           expression.op == "+" || expression.op == "-" || is_comparison_operator(expression.op))) {
        for (const bool swapped : {false, true}) {
          auto& side = swapped ? expression.right : expression.left;
          const bool negative = side->op == "-" && side->expr;
          const auto& source = negative ? *side->expr : *side;
          if (source.kind != "identifier")
            continue;
          const auto it = immutable_values_.find(source.name);
          if (it == immutable_values_.end())
            continue;
          const auto n = numeric_literal_value(it->second);
          if (!n)
            continue;
          const auto& other = swapped ? *expression.left : *expression.right;
          // Carry a known decimal shift to the decimal-part guard and
          // a read-only threshold to the RNG-safe comparison emitter.
          if ((expression.op == "*" && *n != 0 && std::abs(*n) < 1) ||
              ((is_comparison_operator(expression.op) ||
                ((expression.op == "%" || expression.op == "/" || expression.op == "+" ||
                  expression.op == "-" || expression.op == "*") && swapped)) &&
               depends_on_roll(other))) {
            const auto value = negative ? negate_number_expression(it->second)
                                        : std::optional<Expression>(it->second);
            if (!value)
              continue;
            side = std::make_shared<Expression>(*value);
            ++result_.applied;
          }
        }
      }
      const auto& lhs = *expression.left;
      const auto& rhs = *expression.right;
      // An odd offset flips parity on this nonnegative, exact domain.
      // Reduce the original roll just once: a second decimal split after
      // the shift changes the next К СЧ even without using К [x].
      if (expression.op == "%" && is_numeric_value(rhs, 2) &&
          (lhs.op == "+" || lhs.op == "-") && lhs.left && lhs.right) {
        const auto range = roll_bounds(*lhs.left);
        const auto shift = numeric_index_value(*lhs.right);
        if (range && range->first >= 0 && range->second <= 99 && shift &&
            *shift >= -99 && *shift <= 99 &&
            range->first + (lhs.op == "-" ? -*shift : *shift) >= 0) {
          // A ranged draw can itself be int(random(width)) + low.
          // Its direct small remainder already uses the subtraction loop.
          // Keeping a one-digit odd offset costs less than inverting parity.
          if (*shift % 2 != 0 && *shift >= 0 && *shift <= 9 && lhs.op == "+")
            if (const auto direct = roll_bounds(lhs); direct && direct->second < 20)
              return expression;
          auto parity = binary_expression(*lhs.left, "%", rhs);
          if (*shift % 2 != 0)
            parity = subtract_expression(number_expression("1"), std::move(parity));
          return folded(std::move(parity));
        }
      }
      // Compare on the integer lattice for exact, terminating scaled rolls.
      if (is_comparison_operator(expression.op) && lhs.op == "/" && lhs.left && lhs.right) {
        const auto range = roll_bounds(*lhs.left);
        const auto d = numeric_index_value(*lhs.right), k = numeric_index_value(rhs);
        if (range && range->first >= 0 && range->second <= 99 && k && *k >= 0 && *k <= 9 &&
            d && *d >= 2 && *d <= 10 && exact_decimal_division(range->second, *d))
          return folded(binary_expression(*lhs.left, expression.op,
                                          number_expression(std::to_string(*d * *k))));
      }
      // Preserve a direct comparison with a small roll. Both the shift and
      // its inverse must be exact; К ЗН after a draw changes the next К СЧ.
      if (is_comparison_operator(expression.op) && (lhs.op == "+" || lhs.op == "-") &&
          lhs.left && lhs.right && rhs.kind == "number") {
        const auto range = roll_bounds(*lhs.left);
        const auto delta = numeric_index_value(*lhs.right);
        const auto target = numeric_index_value(rhs);
        if (range && range->first >= 0 && range->second <= 99 && delta && target &&
            *delta >= -99 && *delta <= 99 && *target >= -99 && *target <= 99) {
          const int threshold = *target + (lhs.op == "-" ? *delta : -*delta);
          if (threshold >= 0 && threshold <= 9)
            return folded(binary_expression(*lhs.left, expression.op,
                                            number_expression(std::to_string(threshold))));
        }
      }
      // Consecutive positive powers of ten only shift the decimal order.
      // Keep them as a single shift when a digit operation reuses its input.
      if (expression.op == "/" && lhs.op == "/" && lhs.left && lhs.right) {
        const auto a = numeric_index_value(*lhs.right);
        const auto b = numeric_index_value(rhs);
        const auto shift = [](int v) {
          if (v < 10)
            return false;
          while (v % 10 == 0)
            v /= 10;
          return v == 1;
        };
        if (a && b && shift(*a) && shift(*b) && *a <= 99999999 / *b)
          return folded(binary_expression(*lhs.left, "/", number_expression(std::to_string(*a * *b))));
      }
      if (expression.op == "*" && !functions_.contains("frac")) {
        // Only terminating small quotients: frac(7/3)*3 is not 7%3.
        // Leave the draw in place and use the exact integer remainder.
        for (const bool swapped : {false, true}) {
          const auto& factor = swapped ? lhs : rhs;
          const auto& part = swapped ? rhs : lhs;
          if (part.callee != "frac" || part.args.size() != 1 || part.args[0].op != "/")
            continue;
          const auto& q = part.args[0];
          const auto d = numeric_index_value(factor);
          if (!d || (*d != 2 && *d != 4 && *d != 5 && *d != 8 && *d != 10) ||
              numeric_index_value(*q.right) != d)
            continue;
          const auto bounds = roll_bounds(*q.left);
          if (bounds && bounds->first >= 0 && bounds->second <= 99)
            return folded(binary_expression(*q.left, "%", factor));
        }
      }
      if (expression.op == "%" && rhs.kind == "number") {
        const auto d = numeric_literal_value(rhs);
        const auto range = roll_bounds(lhs);
        if (d && range && range->first >= 0 && static_cast<double>(range->second) < std::abs(*d))
          return folded(lhs);
      }
      // Try the whole group before replacing an extremum with its value.
      // Otherwise b * max(3, a) becomes b * 3 and the fixed register read
      // looks cheaper to keep, even when the entire product is known.
      const auto extremum = [](const Expression& e) {
        if (e.kind != "call" || e.args.size() != 2)
          return false;
        const auto name = lower_ascii(e.callee);
        return name == "min" || name == "max";
      };
      if (!fixed_values_.empty() && (extremum(lhs) || extremum(rhs)) &&
          !expression_calls_any(expression, functions_)) {
        if (auto value = fold_fixed_expression(expression.op, lhs, rhs))
          return folded(*value);
      }
      if (mode_ == ConstantFoldMode::Full &&
          (expression.op == "+" || expression.op == "*" || expression.op == "-") &&
          lhs.kind == "call" && rhs.kind == "call" && lhs.args.size() == 2 &&
          rhs.args.size() == 2 && !functions_.contains(lhs.callee) &&
          !functions_.contains(rhs.callee) &&
          ((lhs.callee == "max" && rhs.callee == "min") ||
           (lhs.callee == "min" && rhs.callee == "max"))) {
        const auto& a = lhs.args[0];
        const auto& b = lhs.args[1];
        const auto same = [&](const Expression& x, const Expression& y) {
          return expression_to_source(x) == expression_to_source(rhs.args[0]) &&
                 expression_to_source(y) == expression_to_source(rhs.args[1]);
        };
        if (scalar_read(a) && scalar_read(b) && scalar_bounds(a) && scalar_bounds(b) &&
            (same(a, b) || same(b, a))) {
          auto combined = binary_expression(a, expression.op, b);
          if (expression.op != "-")
            return folded(combined);
          if (!functions_.contains("abs") && exact_integer_magnitude(combined, ranges_)) {
            Expression distance{.kind = "call", .callee = "abs", .args = {combined}};
            return folded(lhs.callee == "max" ? distance : unary_expression("-", distance));
          }
        }
      }
      Expression left = fold_expression(*expression.left);
      if (mode_ == ConstantFoldMode::Full && left.kind == "number") {
        if (expression.op == "&&" && is_numeric_value(left, 0))
          return folded(number_expression("0"));
        if (expression.op == "||" && !is_numeric_value(left, 0))
          return folded(number_expression("1"));
      }
      Expression right = fold_expression(*expression.right);
      // Spatial counts use the entire stack. A fixed digit can be loaded
      // afterwards in one cell without preserving a register across the call.
      if (left.kind == "identifier" && right.kind == "call" &&
          !functions_.contains(right.callee) &&
          (lower_ascii(right.callee) == "line_count" ||
           lower_ascii(right.callee) == "neighbor_count")) {
        const auto fixed = fixed_values_.find(left.name);
        if (fixed != fixed_values_.end() && estimate_expression_cost(fixed->second) == 1)
          left = folded(fixed->second);
      }
      if (mode_ == ConstantFoldMode::Full && is_comparison_operator(expression.op)) {
        if (auto result = fold_comparison(expression.op, left, right))
          return folded(*result);
      }
      // Absorbing the sign preserves evaluation order even with two calls.
      // The subtraction inside a - -(b - c) must still round before adding a.
      if (mode_ == ConstantFoldMode::Full && (expression.op == "+" || expression.op == "-") &&
          right.kind == "unary" && right.op == "-" && right.expr && right.expr->kind == "binary")
        return folded(expression.op == "+" ? subtract_expression(std::move(left), *right.expr)
                                           : add_expression(std::move(left), *right.expr));
      // Algebraic simplifications must not merge two calls into one.
      if (mode_ == ConstantFoldMode::Full &&
          !expression_calls_any(left, functions_) && !expression_calls_any(right, functions_)) {
        if (std::optional<Expression> folded_binary = fold_binary(expression.op, left, right))
          return folded(*folded_binary);
      }
      expression.left = std::make_shared<Expression>(std::move(left));
      expression.right = std::make_shared<Expression>(std::move(right));
      return expression;
    }
    return expression;
  }

  std::optional<Expression> fold_binary(const std::string& op, const Expression& left,
                                        const Expression& right) {
    if (std::optional<Expression> numeric = fold_numeric_binary(op, left, right);
        numeric && (evaluating_constant_ ||
                    estimate_expression_cost(*numeric) <= estimate_binary_cost(left, right))) {
      return numeric;
    }
    if (is_comparison_operator(op))
      return fold_bounded_comparison(op, left, right);
    if ((op == "*" || op == "/") && right.kind == "number") {
      // Apply the sign to the scale instead of lifting a hidden-order
      // intermediate into X for /-/. This preserves both rounding points.
      const auto* magnitude = negated_operand(left);
      if (magnitude && (square_base(*magnitude) || may_have_extended_order(*magnitude)))
        if (const auto negated = negate_number_expression(right))
          return binary_expression(*magnitude, op, *negated);
    }
    if (auto value = fold_fixed_expression(op, left, right))
      return value;
    // Leave the |value| < |divisor| shortcut to lower_remainder.
    // Dropping the operation here can force a short-circuit result into
    // a register before its consumer and undo branch fusion.
    if (op == "%" && is_numeric_value(right, 1) && scalar_bounds(left))
      return number_expression("0");
    // Truncating remainders compose when the outer divisor divides the
    // inner one. Both divisions must retain the full integer precision.
    if (op == "%" && left.kind == "binary" && left.op == "%") {
      const auto a = numeric_index_value(*left.right), b = numeric_index_value(right);
      const auto magnitude = exact_integer_magnitude(*left.left, ranges_);
      if (a && b && *a > 0 && *b > 0 && *a % *b == 0 && magnitude &&
          exact_decimal_division(*magnitude, *a) && exact_decimal_division(*magnitude, *b))
        return binary_expression(*left.left, "%", right);
    }

    // The absolute sum bounds both the expanded polynomial and (a-b)^2.
    // This excludes rounded products and repeated reads with effects.
    if (op == "-" && left.kind == "binary" && left.op == "+" &&
        right.kind == "binary" && right.op == "*" && right.left->kind == "binary" &&
        right.left->op == "*" && is_numeric_value(*right.left->left, 2) &&
        !functions_.contains("pow")) {
      const auto& a = *right.left->right;
      const auto& b = *right.right;
      const auto square = [](const Expression& e, const Expression& base) {
        return e.kind == "call" && lower_ascii(e.callee) == "pow" && e.args.size() == 2 &&
               is_numeric_value(e.args[1], 2) && expression_key(e.args[0]) == expression_key(base);
      };
      const auto magnitude = exact_integer_magnitude(add_expression(a, b), ranges_);
      if (magnitude && *magnitude <= 9999 &&
          ((square(*left.left, a) && square(*left.right, b)) ||
           (square(*left.left, b) && square(*left.right, a))))
        return Expression{.kind = "call", .callee = "pow",
                          .args = {subtract_expression(a, b), number_expression("2")}};
    }

    if (op == "+") {
      if (is_numeric_value(left, 0))
        return right;
      if (is_numeric_value(right, 0))
        return left;
      // int(x / d)*d + x%d reconstructs x. A rounded quotient
      // (notably for eight-digit x / 2) is not sufficient proof.
      const auto reconstruct = [&](const Expression& product, const Expression& remainder)
          -> std::optional<Expression> {
        if (product.kind != "binary" || product.op != "*" || remainder.kind != "binary" ||
            remainder.op != "%")
          return std::nullopt;
        const auto& x = *remainder.left;
        const auto d = numeric_index_value(*remainder.right);
        const auto magnitude = exact_integer_magnitude(x, ranges_);
        if (!d || !magnitude || !exact_decimal_division(*magnitude, *d))
          return std::nullopt;
        const auto& integer = product.left->kind == "call" ? *product.left : *product.right;
        const auto& factor = product.left->kind == "call" ? *product.right : *product.left;
        if (integer.kind != "call" || lower_ascii(integer.callee) != "int" ||
            integer.args.size() != 1 || numeric_index_value(factor) != d)
          return std::nullopt;
        const auto& quotient = integer.args[0];
        if (quotient.kind == "binary" && quotient.op == "/" &&
            numeric_index_value(*quotient.right) == d && expression_key(*quotient.left) == expression_key(x))
          return x;
        return std::nullopt;
      };
      if (auto result = reconstruct(left, right))
        return result;
      if (auto result = reconstruct(right, left))
        return result;
      Expression expression = add_expression(left, right);
      if (std::optional<Expression> signed_expr = fold_signed_add_sub_expression(expression);
          signed_expr.has_value() &&
          estimate_expression_cost(*signed_expr) < estimate_binary_cost(left, right)) {
        return signed_expr;
      }
      if (std::optional<Expression> linear = fold_linear_expression(expression, ranges_);
          linear.has_value() &&
          estimate_expression_cost(*linear) <= estimate_binary_cost(left, right)) {
        return linear;
      }
      return std::nullopt;
    }
    if (op == "-") {
      if (is_numeric_value(right, 0))
        return left;
      if (is_numeric_value(left, 0)) {
        if (may_have_extended_order(right))
          return std::nullopt;
        return unary_expression("-", right);
      }
      Expression expression = subtract_expression(left, right);
      if (std::optional<Expression> signed_expr = fold_signed_add_sub_expression(expression);
          signed_expr.has_value() &&
          estimate_expression_cost(*signed_expr) < estimate_binary_cost(left, right)) {
        return signed_expr;
      }
      if (std::optional<Expression> linear = fold_linear_expression(expression, ranges_);
          linear.has_value() &&
          estimate_expression_cost(*linear) <= estimate_binary_cost(left, right)) {
        return linear;
      }
      return std::nullopt;
    }
    if (op == "*") {
      if (is_numeric_value(left, 1))
        return right;
      if (is_numeric_value(right, 1))
        return left;
      if (is_numeric_value(left, 0) && expression_safe_to_drop(right))
        return number_expression("0");
      if (is_numeric_value(right, 0) && expression_safe_to_drop(left))
        return number_expression("0");
      Expression expression = multiply_expression(left, right);
      if (std::optional<Expression> linear = fold_linear_expression(expression, ranges_);
          linear.has_value() &&
          estimate_expression_cost(*linear) <= estimate_binary_cost(left, right)) {
        return linear;
      }
      return std::nullopt;
    }
    if (op == "/") {
      if (is_numeric_value(right, 1))
        return left;
      Expression expression = divide_expression(left, right);
      if (std::optional<Expression> linear = fold_linear_expression(expression, ranges_);
          linear.has_value() &&
          estimate_expression_cost(*linear) <= estimate_binary_cost(left, right)) {
        return linear;
      }
      return std::nullopt;
    }
    return std::nullopt;
  }

  std::optional<Expression> fold_numeric_binary(const std::string& op, const Expression& left,
                                                const Expression& right) {
    std::optional<DecimalValue> lhs = decimal_from_expression(left);
    std::optional<DecimalValue> rhs = decimal_from_expression(right);
    if (!lhs.has_value() || !rhs.has_value())
      return std::nullopt;
    if (is_comparison_operator(op)) {
      const auto diff = calculator_sum(*lhs, negate_decimal(*rhs));
      if (!diff)
        return std::nullopt;
      return number_expression(comparison_holds(op, decimal_sign(*diff)) ? "1" : "0");
    }
    if (op == "&&" || op == "||")
      return number_expression(is_decimal_zero(*rhs) ? "0" : "1");
    std::optional<DecimalValue> result;
    if (op == "+" || op == "-") {
      result = calculator_sum(*lhs, op == "+" ? *rhs : negate_decimal(*rhs));
      // Preserve the larger literal's spelling when alignment discarded
      // the smaller operand (1E12 need not become a thirteen-digit integer).
      if (result && result->num == lhs->num && result->scale == lhs->scale)
        return left;
      if (result && result->num == (op == "+" ? rhs->num : -rhs->num) &&
          result->scale == rhs->scale)
        return op == "+" ? right : negate_number_expression(right);
    } else if (op == "*")
      result = multiply_decimal(*lhs, *rhs);
    else if (op == "/")
      result = divide_decimal(*lhs, *rhs, validating_);
    else if (op == "%" && rhs->num != 0)
      result = calculator_remainder(*lhs, *rhs);
    return result.has_value() ? decimal_number_expression(*result) : std::nullopt;
  }

  void fold_expression_text(std::optional<std::string>& text, int line) {
    if (!text.has_value())
      return;
    fold_expression_text(*text, line);
  }

  void fold_expression_text(std::string& text, int line) {
    if (text.empty())
      return;
    try {
      Expression parsed = parse_expression(text, line);
      Expression next = fold_expression(std::move(parsed));
      text = expression_to_source(next);
    } catch (const std::exception&) {
      return;
    }
  }

  void fold_display_items(std::vector<DisplayItem>& items) {
    for (DisplayItem& item : items) {
      if (!item.expr.has_value())
        continue;
      item.expr = fold_expression(std::move(*item.expr));
      item.name = expression_to_source(*item.expr);
    }
  }

  // A leaf may have a prelude containing lifted calls. Only simple reads
  // without a prelude can be dropped or coalesced across a short circuit.
  bool simple_test(const V2Statement& s) const {
    return s.body.empty() && s.predicate && s.predicate->kind == "v2_compare" &&
           scalar_read(parse_expression(s.predicate->left, s.line)) &&
           scalar_read(parse_expression(s.predicate->right, s.line));
  }

  void fold_logical_group(V2Statement& group) {
    const bool conjunction = group.op == "&&";
    if ((!conjunction && group.op != "||") || group.body.empty())
      return;
    std::vector<V2Statement> kept;
    bool pure_prefix = true;
    for (auto& child : group.body) {
      if (simple_test(child)) {
        auto& p = *child.predicate;
        const auto fixed = fixed_values_.find(p.left);
        if (p.op == "!=" && p.right == "0" &&
            (p.left == "1" || p.left == "0" || fixed != fixed_values_.end())) {
          const bool truth = fixed == fixed_values_.end() ? p.left == "1"
                                                         : !is_numeric_value(fixed->second, 0);
          const bool value = truth != child.negated;
          if (value != conjunction) {
            if (pure_prefix) {
              kept.clear();
              p.left = truth ? "1" : "0";
            }
            kept.push_back(std::move(child));
            break;
          }
          if (!kept.empty() || &child != &group.body.back())
            continue;
        }
        if (!kept.empty() && simple_test(kept.back())) {
          auto& previous = *kept.back().predicate;
          if (!child.negated && !kept.back().negated &&
              previous.left == p.left && previous.right == p.right &&
              ((!conjunction && ((previous.op == "<" && p.op == ">") ||
                                  (previous.op == ">" && p.op == "<"))) ||
               (conjunction && ((previous.op == "<=" && p.op == ">=") ||
                                 (previous.op == ">=" && p.op == "<="))))) {
            previous.op = conjunction ? "==" : "!=";
            continue;
          }
          if (kept.back().negated == child.negated && previous.op == p.op &&
              previous.left == p.left && previous.right == p.right)
            continue;
        }
      } else {
        pure_prefix = false;
      }
      kept.push_back(std::move(child));
    }
    if (kept.size() != group.body.size())
      ++result_.applied;
    if (kept.size() == 1) {
      kept.front().negated = kept.front().negated != group.negated;
      group = std::move(kept.front());
    } else {
      group.body = std::move(kept);
    }
  }

  // A direct assignment can re-establish the declared interval after a
  // temporary overflow. Only propagate it along a straight-line lifetime.
  bool restores_range(const V2Statement& s, const std::string& name) const {
    if (indirect_writes_.contains(name) || !fields_.contains(name) ||
        fields_.at(name)->type == "packed")
      return false;
    // The declared counter interval is the keyboard input contract. A
    // later update or unknown store can still invalidate that interval.
    if (s.kind == "v2_read")
      return true;
    if (s.kind != "v2_assign" || !s.expr)
      return false;
    const auto value = parse_expression(*s.expr, s.line);
    if (expression_calls_any(value, functions_))
      return false;
    const auto target = integer_bounds(Expression{.kind = "identifier", .name = name},
                                       constants_, fields_);
    const auto stored = integer_bounds(value, constants_, ranges_);
    return target && stored && stored->first >= target->first && stored->second <= target->second;
  }

  // A match compares exact decimal labels, unlike an ordinary comparison
  // based on ROM subtraction. Only use literals that fit the mantissa.
  // Leave calculated labels in place so their effects run in source order.
  void fold_fixed_match(V2Statement& statement) {
    if (!statement.expr)
      return;
    const auto fixed = fixed_values_.find(*statement.expr);
    const auto literal = [](const Expression& e) -> std::optional<double> {
      const auto& text = e.raw.empty() ? e.text : e.raw;
      if (significant_digit_count(text) > kMaxFoldedSignificantDigits)
        return std::nullopt;
      return numeric_literal_value(e);
    };
    const auto selector = fixed == fixed_values_.end()
        ? literal(parse_expression(*statement.expr, statement.line))
        : literal(fixed->second);
    if (!selector)
      return;
    V2StatementPtr selected;
    for (const auto& branch : statement.cases) {
      if (!branch.ranges.empty() || !branch.action)
        return;
      for (const auto& label : branch.values) {
        const auto value = literal(number_expression(label));
        if (!value)
          return;
        if (!selected && *selector == *value)
          selected = branch.action;
      }
    }
    if (!selected)
      selected = statement.otherwise;
    V2Statement block{.kind = "v2_block", .line = statement.line};
    if (selected)
      block.body.push_back(*selected);
    statement = std::move(block);
    ++result_.applied;
  }

  // Only a continue can leave these branches. No call, input, indexed
  // access, partial operation or early exit may disappear with the loop.
  bool inert_iteration(const V2Statement& s) const {
    if (s.kind == "v2_continue")
      return true;
    if (s.kind == "v2_update" && s.target && (s.op == "+=" || s.op == "-=") && s.expr == "0") {
      const auto it = fields_.find(*s.target);
      return it != fields_.end() && !it->second->bank &&
             (it->second->type == "packed" || it->second->type == "counter");
    }
    const auto inert = [&](const V2Statement& child) { return inert_iteration(child); };
    return s.kind == "v2_if" && simple_test(s) &&
           std::all_of(s.then_body.begin(), s.then_body.end(), inert) &&
           std::all_of(s.else_body.begin(), s.else_body.end(), inert);
  }

  // A for with continue keeps its unconditional step in a separate block.
  struct FixedRange {
    long long trips;
    long long exit;
  };

  std::optional<FixedRange> fixed_range(const V2Statement& init, const V2Statement& loop) const {
    if (init.kind != "v2_assign" || !init.target || !init.expr ||
        loop.kind != "v2_control_loop" || loop.body.size() != 1 || loop.else_body.size() != 1)
      return std::nullopt;
    const auto& test = loop.body.front();
    const auto& update = loop.else_body.front();
    if (test.kind != "v2_condition" || test.negated || !simple_test(test) ||
        test.predicate->left != *init.target || update.kind != "v2_update" ||
        update.target != init.target || !update.expr)
      return std::nullopt;
    const bool down = test.predicate->op == ">=" && update.op == "-=";
    if (!down && !(test.predicate->op == "<=" && update.op == "+="))
      return std::nullopt;
    const auto first = numeric_index_value(parse_expression(*init.expr, init.line));
    const auto last = numeric_index_value(parse_expression(test.predicate->right, test.line));
    const auto step = numeric_index_value(parse_expression(*update.expr, update.line));
    if (!first || !last || !step || *step <= 0)
      return std::nullopt;
    // Keep every intermediate difference and increment exact on the ROM.
    const long long direction = down ? -1 : 1;
    const auto distance = direction * (static_cast<long long>(*last) - *first);
    const auto trips = distance < 0 ? 0 : distance / *step + 1;
    const auto exit = *first + direction * trips * *step;
    if (std::abs(static_cast<long long>(*first)) > 9999999 ||
        std::abs(static_cast<long long>(*last)) > 9999999 || *step > 9999999 ||
        std::abs(exit) > 9999999)
      return std::nullopt;
    return FixedRange{trips, exit};
  }

  // Compute the first out-of-range value, even if the caller observes it.
  // Dead-state elimination can then discard the initializer if appropriate.
  void fold_inert_range(V2Statement& init, V2Statement& loop) {
    const auto range = fixed_range(init, loop);
    if (!range || !std::all_of(loop.then_body.begin(), loop.then_body.end(),
                               [&](const V2Statement& child) { return inert_iteration(child); }))
      return;
    init.expr = std::to_string(range->exit);
    loop = V2Statement{.kind = "v2_block", .line = loop.line};
    ++result_.applied;
  }

  // Use signed fixed-point intervals for exact arithmetic, including
  // negative values after a subtraction. Bound decimal places too:
  // dropping an operation that rounds can change a later comparison.
  struct ExactRange {
    long long low, high, unit = 1; // endpoints in units of 1/unit

    bool fits() const {
      return low >= -9'999'999 && low <= high && high <= 9'999'999 && unit <= 1'000'000;
    }

    bool include(ExactRange other) {
      align(other);
      low = std::min(low, other.low);
      high = std::max(high, other.high);
      return fits();
    }

    void align(ExactRange& b) {
      const auto scale = std::max(unit, b.unit);
      for (auto* p : {this, &b}) {
        p->low *= scale / p->unit;
        p->high *= scale / p->unit;
        p->unit = scale;
      }
    }
  };
  using Bounds = std::map<std::string, ExactRange>;

  // Only total, side-effect-free operations enter this proof. In particular
  // never infer that an unused argument can skip a read, draw or partial
  // operation. A missing proof leaves the entire computation intact.
  std::optional<ExactRange> exact_range(Expression& e, const Bounds& env, int& budget,
                                        bool simplify = false) const {
    if (--budget < 0)
      return std::nullopt;
    if (e.kind == "number") {
      const auto n = decimal_from_expression(e);
      if (!n || n->num < -9'999'999 || n->num > 9'999'999 || n->scale > 6)
        return std::nullopt;
      const auto value = static_cast<long long>(n->num);
      long long unit = 1;
      for (int i = 0; i < n->scale; ++i)
        unit *= 10;
      return ExactRange{value, value, unit};
    }
    if (e.kind == "identifier" ||
        (e.kind == "indexed" && e.index && e.index->kind == "identifier")) {
      if (const auto it = env.find(location_key(e)); it != env.end())
        return it->second;
    }
    std::vector<ExactRange> args;
    const auto arg = [&](Expression& part) {
      const auto range = exact_range(part, env, budget, simplify);
      if (range)
        args.push_back(*range);
      return range.has_value();
    };
    if (e.kind == "binary" && e.left && e.right) {
      if (!arg(*e.left) || !arg(*e.right))
        return std::nullopt;
    } else if (e.kind == "call") {
      for (auto& a : e.args)
        if (!arg(a))
          return std::nullopt;
      if (functions_.contains(e.callee)) {
        const auto fn = return_formulas_.find(e.callee);
        if (fn == return_formulas_.end() || fn->second.params.size() != args.size())
          return std::nullopt;
        auto locals = env;
        for (std::size_t i = 0; i < args.size(); ++i)
          locals[fn->second.params[i]] = args[i];
        auto body = fn->second.value;
        return exact_range(body, locals, budget);
      }
    }
    if (e.callee == "frac" && args.size() == 1) {
      const auto& a = args.front();
      if (a.low == a.high)
        return ExactRange{a.low % a.unit, a.low % a.unit, a.unit};
      return ExactRange{a.low < 0 ? 1 - a.unit : 0, a.high > 0 ? a.unit - 1 : 0, a.unit};
    }
    if (e.callee == "abs" && args.size() == 1) {
      auto a = args.front();
      if (a.low < 0)
        return ExactRange{std::max(0LL, -a.high), std::max(-a.low, a.high), a.unit};
      if (simplify) {
        auto operand = std::move(e.args.front());
        e = std::move(operand);
      }
      return args.front();
    }
    if ((e.callee == "grid_norm" || e.callee == "grid_wrap") && !args.empty()) {
      if (const auto width = emit::grid_norm_call_width(e.args); width && *width <= 9'999'999)
        return ExactRange{1, *width};
    }
    if (args.size() == 2 && is_comparison_operator(e.op))
      return ExactRange{0, 1};
    if (args.size() != 2)
      return std::nullopt;
    auto a = args.front(), b = args.back();
    ExactRange result{};
    if (e.op == "*") {
      const auto [low, high] = std::minmax(
          {a.low * b.low, a.low * b.high, a.high * b.low, a.high * b.high});
      result = {low, high, a.unit * b.unit};
    } else if (e.op == "/" && b.unit == 1 && b.low == b.high &&
               b.low > 0 && 100 % b.low == 0) {
      const auto scale = 10 % b.low == 0 ? 10 : 100;
      result = {a.low * (scale / b.low), a.high * (scale / b.low), a.unit * scale};
    } else {
      a.align(b);
      if (!a.fits() || !b.fits())
        return std::nullopt;
      if (e.op == "+" || e.callee == "sum")
        result = {a.low + b.low, a.high + b.high, a.unit};
      else if (e.op == "-") {
        result = {a.low - b.high, a.high - b.low, a.unit};
        // The same pure operand denotes the same value in this region.
        // Interval subtraction alone would lose x - x and x - max(x,y).
        if (expression_key(*e.left) == expression_key(*e.right)) {
          result = {0, 0, a.unit};
        } else if (e.right->args.size() == 2 && !functions_.contains(e.right->callee) &&
                   std::ranges::any_of(e.right->args, [&](const auto& operand) {
                     return expression_key(*e.left) == expression_key(operand);
                   })) {
          if (e.right->callee == "max")
            result.high = std::min(0LL, result.high);
          if (e.right->callee == "min")
            result.low = std::max(0LL, result.low);
        }
      } else if (e.callee == "min" || e.callee == "max") {
        const bool minimum = e.callee == "min";
        const auto choose = [minimum](auto x, auto y) {
          return minimum ? std::min(x, y) : std::max(x, y);
        };
        result = {choose(a.low, b.low), choose(a.high, b.high), a.unit};
        if (simplify) {
          if (a.high <= b.low || b.high <= a.low) {
            auto selected = e.args[minimum == (a.high <= b.low) ? 0 : 1];
            e = std::move(selected);
          } else if ((a.low > 0 || a.high < 0) && (b.low > 0 || b.high < 0) &&
                     !functions_.contains(e.callee + "0")) {
            e.callee += "0";
          }
        }
      } else {
        return std::nullopt;
      }
    }
    return result.fits() ? std::optional{result} : std::nullopt;
  }

  Bounds initial_bounds(int& budget) const {
    Bounds env;
    for (const auto& [name, field] : fields_) {
      if (!field->initial || field->initial_stack || field->bank)
        continue;
      auto initial = parse_expression(*field->initial, field->line);
      if (initial.kind == "number")
        if (const auto value = exact_range(initial, env, budget))
          env[name] = *value;
    }
    return env;
  }

  using StatementIterator = std::vector<V2Statement>::iterator;

  bool read_bounds(StatementIterator& start, StatementIterator end, Bounds& env) const {
    for (; start != end && start->kind == "v2_read"; ++start) {
      if (!start->target)
        return false;
      const auto range = integer_bounds(Expression{.kind = "identifier", .name = *start->target},
                                        constants_, fields_);
      if (!range || range->first < 0 || range->second > 9'999'999)
        return false;
      env[*start->target] = {range->first, range->second};
    }
    return true;
  }

  bool store_bounds(const V2Statement& s, Bounds& env, int& budget) const {
    if (!s.target || !s.expr || !fields_.contains(*s.target) ||
        (s.kind != "v2_assign" && (s.kind != "v2_update" || (s.op != "+=" && s.op != "-="))))
      return false;
    auto rhs = parse_expression(*s.expr, s.line);
    if (s.kind == "v2_update")
      rhs = binary_expression(Expression{.kind = "identifier", .name = *s.target},
                              s.op == "+=" ? "+" : "-", rhs);
    if (const auto value = exact_range(rhs, env, budget)) {
      env[*s.target] = *value;
      return true;
    }
    return false;
  }

  // Track a selected bank slot like a scalar while its index stays
  // unchanged. The entry value covers every reachable initializer.
  // Stop before a different (possibly aliasing) store or an opaque call.
  void fold_selected_element(std::vector<V2Statement>& body) {
    if (body.empty() || !program_ || body.back().kind != "v2_stop" ||
        body.back().items || !body.back().target)
      return;
    auto first = std::ranges::find_if(body, [](const auto& s) { return s.kind != "v2_read"; });
    if (first == body.end() || !first->target || first->target->find('[') == std::string::npos ||
        (first->kind != "v2_assign" && first->kind != "v2_update"))
      return;
    const auto slot = parse_expression(*first->target, first->line);
    if (!slot.index || slot.index->kind != "identifier")
      return;
    const auto bank = bank_member_key(slot.base, slot.field);
    const auto it = std::ranges::find_if(program_->state, [&](const auto& field) {
      return field.bank && state_bank_key(field) == bank;
    });
    if (it == program_->state.end() || it->type != "packed" || !it->initial || it->initial_stack)
      return;

    int budget = 128;
    auto env = initial_bounds(budget);
    auto start = body.begin();
    if (!read_bounds(start, first, env))
      return;
    const auto index = env.find(slot.index->name);
    const auto& bounds = *it->bank;
    if (index == env.end() || index->second.unit != 1 || index->second.low < bounds.min ||
        index->second.high > bounds.max)
      return;
    const auto values = indexed_initializer_list_values(*it->initial, bounds.max - bounds.min + 1);
    const auto key = location_key(slot);
    for (auto i = index->second.low; i <= index->second.high; ++i) {
      const auto& text = values ? values->at(static_cast<std::size_t>(i - bounds.min)) : *it->initial;
      if (text.starts_with("stack."))
        return;
      auto initial = parse_expression(text, it->line);
      if (initial.kind != "number")
        return;
      auto range = exact_range(initial, env, budget);
      if (!range)
        return;
      auto [cell, added] = env.emplace(key, *range);
      if (!added && !cell->second.include(*range))
        return;
    }
    for (auto step = first; step != body.end(); ++step) {
      const bool stop = step->kind == "v2_stop";
      if (step->kind == "v2_show") {
        if (!step->items || step->items->size() != 1 || step->items->front().kind != "source")
          return;
        auto item = parse_expression(step->items->front().name, step->line);
        if (!expression_is_call_free(item) || !exact_range(item, env, budget))
          return;
        continue;
      }
      const bool update = step->kind == "v2_update";
      if (!step->target || (!stop && (!step->expr || (!update && step->kind != "v2_assign"))) ||
          (update && step->op != "+=" && step->op != "-="))
        return;
      auto& text = stop ? *step->target : *step->expr;
      auto e = parse_expression(text, step->line);
      if (expression_calls_any(e, functions_))
        return;
      const auto original = expression_key(e);
      auto range = exact_range(e, env, budget, true);
      if (!range)
        return;
      if (expression_key(e) != original) {
        text = expression_to_source(e);
        ++result_.applied;
      }
      if (stop || *step->target == slot.index->name)
        return;
      const auto dest = parse_expression(*step->target, step->line);
      const auto name = location_key(dest);
      if (name != key && !fields_.contains(name) && !name.starts_with("__display_expr_"))
        return;
      if (update) {
        auto sum = binary_expression(dest, step->op == "+=" ? "+" : "-", e);
        range = exact_range(sum, env, budget);
        if (!range)
          return;
      }
      env[name] = *range;
    }
  }

  void simplify_extrema(V2Statement& s, const Bounds& state, int& budget) {
    if (!s.expr || (s.expr->find("min(") == std::string::npos &&
                    s.expr->find("max(") == std::string::npos))
      return;
    auto e = parse_expression(*s.expr, s.line);
    const auto key = expression_key(e);
    if (exact_range(e, state, budget, true) && expression_key(e) != key) {
      s.expr = expression_to_source(e);
      ++result_.applied;
    }
  }

  // On a single iteration an initial guarded break leaves the entry
  // values intact. Join that exit with normal completion (including the
  // step). First prove that the body cannot change the loop counter.
  void fold_single_pass_extrema(std::vector<V2Statement>& body) {
    const auto loop = std::ranges::find(body, "v2_control_loop", &V2Statement::kind);
    if (loop == body.end() || loop == body.begin() || loop->then_body.size() < 2)
      return;
    const auto& init = loop[-1];
    const auto range = fixed_range(init, *loop);
    const auto& guard = loop->then_body.front();
    if (!range || range->trips != 1 || guard.kind != "v2_if" || !simple_test(guard) ||
        guard.then_body.size() != 1 || guard.then_body.front().kind != "v2_break" ||
        !guard.else_body.empty())
      return;

    int budget = 128;
    auto env = initial_bounds(budget);
    auto start = body.begin();
    if (!read_bounds(start, loop, env))
      return;
    for (; start != loop; ++start)
      if (!store_bounds(*start, env, budget))
        return;

    auto normal = env;
    const auto first = loop->then_body.begin() + 1;
    for (auto it = first; it != loop->then_body.end(); ++it)
      if (it->target == init.target || !store_bounds(*it, normal, budget))
        return;
    if (!store_bounds(loop->else_body.front(), normal, budget))
      return;
    auto taken = env;
    for (auto it = first; it != loop->then_body.end(); ++it) {
      auto next = taken;
      if (!store_bounds(*it, next, budget))
        return;
      simplify_extrema(*it, taken, budget);
      taken = std::move(next);
    }
    for (auto& [name, a] : env)
      if (!a.include(normal.at(name)))
        return;
    for (auto it = loop + 1; it != body.end(); ++it) {
      auto next = env;
      if (!store_bounds(*it, next, budget))
        break;
      simplify_extrema(*it, env, budget);
      env = std::move(next);
    }
  }

  // Prove only the evaluated prefix of a condition. A lifted call in a
  // predicate, or any operand outside the exact domain, ends the proof.
  std::optional<bool> exact_test(const V2Statement& s, const Bounds& env, int& budget) const {
    if (--budget < 0)
      return std::nullopt;
    if (s.op == "&&" || s.op == "||") {
      const bool conjunction = s.op == "&&";
      for (const auto& term : s.body) {
        const auto value = exact_test(term, env, budget);
        if (!value)
          return std::nullopt;
        if (*value != conjunction)
          return *value != s.negated;
      }
      return conjunction != s.negated;
    }
    if (!s.body.empty() || !s.predicate || s.predicate->kind != "v2_compare")
      return std::nullopt;
    const auto& p = *s.predicate;
    auto left = parse_expression(p.left, s.line);
    auto right = parse_expression(p.right, s.line);
    auto a = exact_range(left, env, budget), b = exact_range(right, env, budget);
    if (!a || !b)
      return std::nullopt;
    a->align(*b);
    if (p.op == "==" || p.op == "!=") {
      if (a->high < b->low || b->high < a->low)
        return (p.op == "!=") != s.negated;
      if (a->low == a->high && a->low == b->low && b->low == b->high)
        return (p.op == "==") != s.negated;
    }
    return std::nullopt;
  }

  // A sequence of total writes to the same scalar before the first
  // observation can be replaced by its final constant, or by its last
  // independent definition. No read, draw or partial operation is erased.
  void fold_prompt_region(std::vector<V2Statement>& body) {
    if (body.size() < 3 || body.back().kind != "v2_stop" || !body.back().target ||
        body.back().items || body[body.size() - 2].kind != "v2_show")
      return;
    const auto prompt = body.end() - 2;
    if (!prompt->items || prompt->items->size() != 1)
      return;
    auto& item = prompt->items->front();
    if (item.kind != "source" || item.width || item.pad)
      return;
    int budget = 128;
    auto env = initial_bounds(budget);
    auto start = body.begin();
    if (!read_bounds(start, prompt, env))
      return;
    // Display lowering may already have extracted the formula into a
    // private assignment. Keep that assignment at its observation point.
    const bool materialized = start != prompt && !item.expr && !fields_.contains(item.name) &&
                              prompt[-1].kind == "v2_assign" && prompt[-1].target == item.name &&
                              prompt[-1].expr;
    const auto end = materialized ? prompt - 1 : prompt;
    if (start == end)
      return;
    std::string name;
    V2Statement last;
    for (auto it = start; it != end; ++it) {
      const auto* s = &*it;
      if (s->is_if()) {
        const auto& test = s->has_logical_condition() && s->body.size() == 1 ? s->body.front() : *s;
        const auto value = exact_test(test, env, budget);
        if (!value)
          return;
        const auto& arm = *value ? s->then_body : s->else_body;
        if (arm.size() != 1)
          return;
        s = &arm.front();
      }
      if (s->kind == "v2_block" && s->body.size() == 1)
        s = &s->body.front();
      if (!store_bounds(*s, env, budget))
        return;
      if (name.empty()) {
        name = *s->target;
        const auto& f = *fields_.at(name);
        if (f.type != "packed" || f.bank || f.initial_stack)
          return;
      } else if (*s->target != name) {
        return;
      }
      last = *s;
    }
    auto& result = env.at(name);
    if (result.low == result.high) {
      int scale = 0;
      for (auto unit = result.unit; unit > 1; unit /= 10)
        ++scale;
      last = V2Statement{.kind = "v2_assign", .target = name,
                         .expr = decimal_to_raw({result.low, scale}), .line = last.line};
    } else {
      if (last.kind != "v2_assign" || end == start + 1)
        return;
      auto inputs = env;
      inputs.erase(name);
      auto rhs = parse_expression(*last.expr, last.line);
      if (!exact_range(rhs, inputs, budget, true))
        return;
      last.expr = expression_to_source(rhs);
    }
    // Preserve the actual store across pause. Only small exact numbers
    // survive the display unchanged, so do not import general range facts.
    auto display = parse_expression(materialized ? *end->expr : item.name, prompt->line);
    auto output = parse_expression(*body.back().target, body.back().line);
    // In particular a function called by the display might mutate a
    // global used in the terminal expression. Require a pure display.
    if (!exact_range(display, env, budget, true))
      return;
    if (materialized) {
      end->expr = expression_to_source(display);
    } else if (item.expr) {
      item.name = expression_to_source(display);
      item.expr = display;
    }
    if (exact_range(output, env, budget, true))
      body.back().target = expression_to_source(output);
    *start = std::move(last);
    body.erase(start + 1, end);
    ++result_.applied;
  }

  // A fixed-point interval forgets the relation between y and y - d.
  // Keep the direction as well when a counter is copied and then moved
  // monotonically. Restrict the proof to exact decimal shifts and retain
  // every store and input (ordinary liveness can remove dead stores).
  bool fold_ordered_extremum(std::vector<V2Statement>& body, StatementIterator start,
                              const Bounds& env) {
    auto output = parse_expression(*body.back().target, body.back().line);
    if ((output.callee != "min" && output.callee != "max") ||
        functions_.contains(output.callee) || output.args.size() != 2 ||
        output.args[0].kind != "identifier" || output.args[1].kind != "identifier")
      return false;
    for (unsigned side : {0U, 1U}) {
      const auto& base = output.args[side].name;
      const auto& target = output.args[1 - side].name;
      if (base == target || !env.contains(base) || !fields_.contains(target))
        continue;
      auto total = env.at(base);
      total.high = std::max(-total.low, total.high);
      int budget = 128;
      std::string direction;
      bool established = false;
      auto stable = env;
      auto it = start;
      for (; it != body.end() - 1; ++it) {
        if (!it->expr || it->target != target ||
            (it->kind != "v2_assign" && it->kind != "v2_update"))
          break;
        stable.erase(target);
        auto term = parse_expression(*it->expr, it->line);
        auto op = it->op.value_or("");
        if (it->kind == "v2_assign") {
          if (term.kind == "identifier" && term.name == base) {
            established = true;
            continue;
          }
          if (!term.left || !term.right || term.left->kind != "identifier" ||
              (term.left->name != base && !(established && term.left->name == target)))
            break;
          op = term.op + "=";
          auto rhs = *term.right;
          term = std::move(rhs);
        } else if (!established) {
          break;
        }
        if ((op != "+=" && op != "-=") || (!direction.empty() && op != direction))
          break;
        auto delta = exact_range(term, stable, budget);
        if (!delta || delta->low < 0)
          break;
        total.align(*delta);
        total.high += delta->high;
        if (!total.fits())
          break;
        direction = op;
        established = true;
      }
      if (it == body.end() - 1 && established) {
        const bool take_updated = (output.callee == "min") == (direction == "-=");
        body.back().target = take_updated ? target : base;
        ++result_.applied;
        return true;
      }
    }
    return false;
  }

  // Propagate facts from entry through straight-line definitions and
  // simple match joins. When a terminal extremum no longer observes any
  // written value, the pure region feeding it is dead. Keep all inputs.
  void fold_terminal_extrema(std::vector<V2Statement>& body) {
    if (body.empty() || body.back().kind != "v2_stop" || body.back().items || !body.back().target)
      return;
    auto& output = *body.back().target;
    if (output.find("min(") == std::string::npos && output.find("max(") == std::string::npos)
      return;
    int budget = 128;
    auto env = initial_bounds(budget);
    std::set<std::string> written;
    const auto store = [&](const V2Statement& s, Bounds& state) {
      if (!store_bounds(s, state, budget))
        return false;
      written.insert(*s.target);
      return true;
    };
    auto start = body.begin();
    if (!read_bounds(start, body.end() - 1, env))
      return;
    if (fold_ordered_extremum(body, start, env))
      return;
    for (auto it = start; it != body.end() - 1; ++it) {
      if (it->kind != "v2_match") {
        if (!store(*it, env))
          return;
        continue;
      }
      if (!it->expr || !env.contains(*it->expr))
        return;
      // An exhaustive match has no edge from the incoming state to
      // the join. Keep that edge only when the default arm is missing.
      auto joined = env;
      bool seeded = !it->otherwise;
      const auto merge = [&](const V2StatementPtr& action) {
        auto arm = env;
        if (!action || !store(*action, arm))
          return false;
        // First prove the update on its original operands. A shorter
        // machine extremum can hide a relation such as r - max(r, x).
        simplify_extrema(*action, env, budget);
        if (!seeded) {
          joined = std::move(arm);
          seeded = true;
          return true;
        }
        for (auto& [name, current] : joined)
          if (!arm.contains(name) || !current.include(arm.at(name)))
            return false;
        return true;
      };
      for (const auto& branch : it->cases) {
        for (const auto& label : branch.values)
          if (parse_expression(label, branch.line).kind != "number")
            return;
        if (!merge(branch.action))
          return;
      }
      if (it->otherwise && !merge(it->otherwise))
        return;
      env = std::move(joined);
    }
    auto formula = parse_expression(output, body.back().line);
    const auto original = expression_key(formula);
    if (!exact_range(formula, env, budget, true) || expression_key(formula) == original)
      return;
    bool live = false;
    visit_variable_names(formula, [&](const auto& name) { live |= written.contains(name); });
    if (expression_calls_any(formula, functions_))
      return;
    output = expression_to_source(formula);
    if (!live)
      body.erase(start, body.end() - 1);
    ++result_.applied;
  }

  void fold_statements(std::vector<V2Statement>& statements) {
    if (statements.empty())
      return;
    auto outer = std::move(rolls_);
    rolls_.clear();
    for (auto it = statements.begin(); it != statements.end(); ++it) {
      const bool conditional = it->kind == "v2_if" || it->kind == "v2_logical_if";
      // Retain every independent draw until its slot is overwritten. A
      // scalar copy gets its own fact and survives writes to the original.
      V2StateField inferred;
      if (it != statements.begin()) {
        const auto& prev = *std::prev(it);
        if (prev.kind == "v2_assign" && prev.target && prev.expr &&
            !call_writes_.contains(*prev.target)) {
          const auto roll = preceding_roll(program_, statements,
                                           static_cast<std::size_t>(it - statements.begin()));
          const auto location = parse_expression(*prev.target, prev.line);
          const bool scalar = fields_.contains(*prev.target) &&
                              fields_.at(*prev.target)->type == "packed";
          // Equality of two successive subscripts needs stability, not a
          // literal value. This applies to counters as well as packed indices.
          const bool element = location.kind == "indexed" && location.index &&
                               (numeric_index_value(*location.index) ||
                                (location.index->kind == "identifier" &&
                                 fields_.contains(location.index->name) &&
                                 !written_.contains(location.index->name))) &&
                               !call_writes_.contains(location.base);
          // Lowering a constant bank slot gives it a scalar name even
          // when its declaration still lives on the parent bank.
          const auto rhs = roll ? *roll : parse_expression(*prev.expr, prev.line);
          if ((location.kind == "identifier" || element) && !expression_calls_any(rhs, functions_)) {
            std::optional<IntegerBounds> range;
            if (roll)
              range = integer_bounds(rhs, constants_, ranges_);
            else if (const auto* source = rolls_.find(location_key(rhs)))
              range = *source;
            rolls_.define(location_key(location), range);
          }
          if (scalar && !expression_calls_any(rhs, functions_)) {
            if (const auto range = integer_bounds(rhs, constants_, ranges_);
                range && range->first >= -99999999 && range->second <= 99999999) {
              inferred = V2StateField{.name = *prev.target, .type = "counter",
                                      .min = static_cast<int>(range->first),
                                      .max = static_cast<int>(range->second)};
              ranges_[inferred.name] = &inferred;
            }
          }
        }
      }
      if (it->kind != "v2_show" && it->kind != "v2_stop" &&
          it->kind != "v2_assign" && it->kind != "v2_preview") {
        rolls_.clear();
        if (!inferred.name.empty())
          ranges_.erase(inferred.name);
      }
      const bool join = conditional || it->kind == "v2_match";
      const bool barrier = join && !ends_in_prompt(program_, *it);
      fold_statement(*it);
      if (mode_ == ConstantFoldMode::Full && it != statements.begin() &&
          it->kind == "v2_control_loop")
        fold_inert_range(*std::prev(it), *it);
      if (barrier && it->kind == "v2_block")
        it->prompt_barrier = true;
      if (it->kind == "v2_assign" && it->target) {
        const auto target = parse_expression(*it->target, it->line);
        rolls_.invalidate(target.kind == "indexed" ? bank_member_key(target.base, target.field)
                                                  : *it->target);
      }
      if (!inferred.name.empty())
        ranges_.erase(inferred.name);
      visit_writes(*it, [&](const auto& name) {
        if (invariant_.contains(name))
          return;
        if (restores_range(*it, name))
          ranges_[name] = fields_.at(name);
        else
          ranges_.erase(name);
      });
      // Selecting a branch with a terminal halt also makes the fallback
      // after the original if unreachable. A resumable pause must keep it.
      if (conditional && it->kind == "v2_block" && !it->body.empty() &&
          it->body.back().kind == "v2_stop") {
        statements.erase(std::next(it), statements.end());
        break;
      }
    }
    rolls_ = std::move(outer);
  }

  void fold_statement(V2Statement& statement) {
    fold_expression_text(statement.target, statement.line);
    fold_expression_text(statement.expr, statement.line);
    for (std::string& arg : statement.args)
      fold_expression_text(arg, statement.line);
    if (statement.predicate.has_value()) {
      fold_expression_text(statement.predicate->left, statement.line);
      fold_expression_text(statement.predicate->right, statement.line);
      fold_expression_text(statement.predicate->collection, statement.line);
      fold_expression_text(statement.predicate->item, statement.line);
    }
    if (statement.items.has_value())
      fold_display_items(*statement.items);
    for (V2RawInput& input : statement.inputs)
      fold_expression_text(input.expr, input.line);
    fold_statements(statement.body);
    fold_statements(statement.then_body);
    fold_statements(statement.else_body);
    for (V2MatchCase& match_case : statement.cases) {
      for (std::string& value : match_case.values)
        fold_expression_text(value, match_case.line);
      if (match_case.action != nullptr)
        fold_statement(*match_case.action);
    }
    if (statement.otherwise != nullptr)
      fold_statement(*statement.otherwise);
    if (mode_ != ConstantFoldMode::Full)
      return;
    if (statement.kind == "v2_match") {
      fold_fixed_match(statement);
      return;
    }
    if (statement.kind == "v2_condition" && !statement.predicate)
      fold_logical_group(statement);
    if (statement.kind == "v2_logical_if" && statement.body.size() == 1 &&
        statement.body.front().predicate && statement.body.front().body.empty()) {
      const auto& test = statement.body.front();
      const auto& p = *test.predicate;
      // ValueExpressions has already expanded a logical display value
      // into two stops. Recover the cheaper arithmetic equality once the
      // short-circuit group has become one side-effect-free comparison.
      const auto returns_digit = [](const auto& arm, const std::string& digit) {
        return arm.size() == 1 && arm.front().kind == "v2_stop" &&
               !arm.front().items && arm.front().target == digit;
      };
      if (!test.negated && (p.op == "!=" || p.op == "==") && simple_test(test) &&
          returns_digit(statement.then_body, "1") && returns_digit(statement.else_body, "0")) {
        statement = V2Statement{.kind = "v2_stop", .target = p.left + " " + p.op + " " + p.right,
                                .line = statement.line};
        ++result_.applied;
        return;
      }
      statement.kind = "v2_if";
      statement.predicate = std::move(statement.body.front().predicate);
      statement.negated = statement.body.front().negated;
      statement.body.clear();
      ++result_.applied;
    }
    if (statement.predicate && statement.predicate->kind == "v2_compare") {
      auto& p = *statement.predicate;
      // Let the enclosing logical group decide if it can remove this
      // test. After an observable prefix the register may already be in X,
      // and materializing a Boolean literal would cost an extra cell.
      if (statement.kind == "v2_condition" && p.op == "!=" && p.right == "0" &&
          fixed_values_.contains(p.left))
        return;
      const auto lhs = parse_expression(p.left, statement.line);
      const auto rhs = parse_expression(p.right, statement.line);
      auto result = fold_numeric_binary(p.op, lhs, rhs);
      if (!result && mode_ == ConstantFoldMode::Full) {
        result = fold_comparison(p.op, lhs, rhs);
        if (result && result->kind == "binary") {
          p.left = expression_to_source(*result->left);
          p.op = result->op;
          p.right = expression_to_source(*result->right);
          ++result_.applied;
          return;
        }
      }
      if (!result)
        result = fold_bounded_comparison(p.op, lhs, rhs);
      if (!result)
        return;
      ++result_.applied;
      if (statement.kind == "v2_if") {
        const bool take = (result->raw == "1") != statement.negated;
        auto chosen = std::move(take ? statement.then_body : statement.else_body);
        statement =
            V2Statement{.kind = "v2_block", .body = std::move(chosen), .line = statement.line};
      } else {
        p.left = result->raw;
        p.op = "!=";
        p.right = "0";
      }
    }
  }
};

}  // namespace

std::string expression_source(const Expression& expression) {
  return expression_to_source(expression);
}

std::optional<Expression> fold_numeric_constant(const Expression& expression,
                                                const std::map<std::string, Expression>& constants,
                                                ConstantFoldCost cost) {
  return ConstantFolder(false, constants, ConstantFoldMode::Full, false)
      .numeric_constant(expression, cost);
}

std::optional<Expression> validation_literal(const Expression& expression,
                                            const std::map<std::string, Expression>& constants) {
  return ConstantFolder(false, constants, ConstantFoldMode::Full, false)
      .numeric_constant(expression, ConstantFoldCost::Ignore, true);
}

bool constant_range_stalls(const Expression& first, const Expression& last, int step,
                           const std::map<std::string, Expression>& constants) {
  const auto a = validation_literal(first, constants);
  const auto b = validation_literal(last, constants);
  if (!a || !b || !step)
    return false;
  const auto start = decimal_from_expression(*a);
  const auto end = decimal_from_expression(*b);
  if (!start || !end || start->scale || end->scale)
    return false;
  const auto within_range = [&](DecimalValue value) {
    const auto diff = calculator_sum(value, negate_decimal(*end));
    return diff && (step > 0 ? diff->num <= 0 : diff->num >= 0);
  };
  if (!within_range(*start))
    return false;
  // Do not require a literal spelling for an intermediate value. For
  // example, 99999999 + 1 and the next step both produce 1E8, which
  // still compares equal to 99999999 after decimal alignment.
  const auto stalls_at = [&](DecimalValue value) {
    const auto next = calculator_sum(value, decimal(step));
    if (!next || !within_range(*next))
      return false;
    const auto again = calculator_sum(*next, decimal(step));
    return again && again->num == next->num && again->scale == next->scale;
  };
  if (stalls_at(*start))
    return true;
  // The endpoint is reachable by exact integer steps only inside the
  // eight-digit interval. Never extrapolate through a rounded increment.
  return abs_int128(start->num) <= 99'999'999 && abs_int128(end->num) <= 99'999'999 &&
         (end->num - start->num) % step == 0 && stalls_at(*end);
}

ConstantFoldResult fold_program_constants(V2Program& program,
                                          const std::map<std::string, Expression>& constants,
                                          ConstantFoldMode mode,
                                          bool recognize_centered_packed_scores) {
  // A user definition shadows its builtin. Do not turn it into an
  // optimized operation merely because the enclosing syntax matches.
  if (recognize_centered_packed_scores &&
      std::any_of(program.rules.begin(), program.rules.end(), [](const auto& rule) {
        const auto name = lower_ascii(rule.name);
        return name == "packed_score" || name == "packed_digit" ||
               name == "sqr" || name == "frac" || name == "pow10";
      }))
    recognize_centered_packed_scores = false;
  // A setup check is not a promise that the operator will leave the switch
  // unchanged. Only the stronger whole-run contract permits trig folding.
  return ConstantFolder(program.expected_mode.has_value() && program.expected_mode->only &&
                            program.expected_mode->mode == "grd",
                        constants, mode,
                        mode == ConstantFoldMode::Full && recognize_centered_packed_scores)
      .fold_program(program);
}

int fold_top_level_constant_choices(V2Program& program) {
  if (program.consts.empty() || std::none_of(program.body.begin(), program.body.end(),
      [](const auto& statement) { return statement.kind == "v2_if"; }))
    return 0;
  const auto digit = [](const Expression& expression) -> std::optional<char> {
    if (expression.kind != "number") return std::nullopt;
    const auto& text = expression.raw.empty() ? expression.text : expression.raw;
    if (text.size() != 1U || text.front() < '0' || text.front() > '9') return std::nullopt;
    return text.front();
  };
  std::map<std::string, char> constants;
  for (const auto& declaration : program.consts) {
    try {
      if (const auto value = digit(parse_expression(declaration.expr, declaration.line)))
        constants.emplace(declaration.name, *value);
    } catch (const std::exception&) {
      // Leave diagnostics to the regular constant resolver.
    }
  }
  if (constants.empty()) return 0;
  const auto decide = [&](const V2Statement& statement) -> std::optional<bool> {
    if (statement.kind != "v2_if" || !statement.predicate ||
        statement.predicate->kind != "v2_compare")
      return std::nullopt;
    const auto& predicate = *statement.predicate;
    if (predicate.op != "==" && predicate.op != "!=") return std::nullopt;
    try {
      const auto left = parse_expression(predicate.left, statement.line);
      const auto right = parse_expression(predicate.right, statement.line);
      const auto compare = [&](const Expression& name, const Expression& number)
          -> std::optional<bool> {
        if (name.kind != "identifier") return std::nullopt;
        const auto named = constants.find(name.name);
        const auto literal = digit(number);
        if (named == constants.end() || !literal) return std::nullopt;
        return ((named->second == *literal) == (predicate.op == "==")) != statement.negated;
      };
      if (const auto value = compare(left, right)) return value;
      return compare(right, left);
    } catch (const std::exception&) {
      return std::nullopt;
    }
  };
  std::vector<V2Statement> body;
  body.reserve(program.body.size());
  int folded = 0;
  for (auto& statement : program.body) {
    if (const auto choice = decide(statement)) {
      auto& chosen = *choice ? statement.then_body : statement.else_body;
      if (chosen.empty() || (!ends_in_prompt(&program, statement) &&
                             ends_in_prompt(&program, chosen.back()))) {
        body.push_back(V2Statement{.kind = "v2_block", .body = std::move(chosen),
                                   .line = statement.line, .prompt_barrier = true});
      } else {
        body.insert(body.end(), std::make_move_iterator(chosen.begin()),
                    std::make_move_iterator(chosen.end()));
      }
      ++folded;
    } else {
      body.push_back(std::move(statement));
    }
  }
  program.body = std::move(body);
  return folded;
}

}  // namespace mkpro::core
