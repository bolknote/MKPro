#include "mkpro/core/state_banks.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace mkpro::core {

namespace {

std::string lower_ascii(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return value;
}

}  // namespace

std::string bank_member_key(const std::string& base, const std::optional<std::string>& field) {
  return field.has_value() ? base + "." + *field : base;
}

std::string bank_selector_variable_name(const std::string& base,
                                        const std::optional<std::string>& field) {
  return "__bank_selector_" + (field.has_value() ? base + "_" + *field : base);
}

std::string state_bank_key(const V2StateField& field) {
  if (!field.bank.has_value())
    return field.name;
  return bank_member_key(field.bank->name, field.bank->member);
}

std::string state_bank_storage_prefix(const V2StateField& field) {
  return field.bank && !field.bank->storage_prefix.empty() ? field.bank->storage_prefix : field.name;
}

std::string state_bank_element_name(const V2StateField& field, int index) {
  return state_bank_storage_prefix(field) + "_" + std::to_string(index);
}

std::optional<std::string> indexed_setup_storage_name(const Expression& expression) {
  if (expression.kind == "indexed" && expression.index)
    if (const auto i = numeric_index_value(*expression.index))
      return expression.base + "_" + std::to_string(*i);
  return std::nullopt;
}

std::optional<int> numeric_index_value(const Expression& expression) {
  if (expression.kind == "number") {
    const std::string raw = expression.raw.empty() ? expression.text : expression.raw;
    if (raw.empty())
      return std::nullopt;
    char* end = nullptr;
    const double value = std::strtod(raw.c_str(), &end);
    if (end == raw.c_str() || *end != '\0' || !std::isfinite(value))
      return std::nullopt;
    if (std::trunc(value) != value || value < std::numeric_limits<int>::min() ||
        value > std::numeric_limits<int>::max())
      return std::nullopt;
    return static_cast<int>(value);
  }
  if (expression.kind == "unary" && expression.op == "-" && expression.expr != nullptr) {
    const std::optional<int> value = numeric_index_value(*expression.expr);
    if (value && *value != std::numeric_limits<int>::min())
      return -*value;
  }
  return std::nullopt;
}

std::optional<AffineIndexIdentifierOffset> affine_index_identifier_offset(
    const Expression& expression) {
  if (expression.kind == "identifier")
    return AffineIndexIdentifierOffset{.name = expression.name};
  if (expression.kind == "call" && lower_ascii(expression.callee) == "int" &&
      expression.args.size() == 1 && expression.args.front().kind == "identifier") {
    return AffineIndexIdentifierOffset{
        .name = expression.args.front().name,
        .integer_part = true,
    };
  }
  if (expression.kind != "binary" || expression.left == nullptr || expression.right == nullptr)
    return std::nullopt;

  const std::optional<AffineIndexIdentifierOffset> left =
      affine_index_identifier_offset(*expression.left);
  const std::optional<int> right_constant = numeric_index_value(*expression.right);
  if (left.has_value() && right_constant.has_value()) {
    if (expression.op == "+")
      return AffineIndexIdentifierOffset{
          .name = left->name,
          .offset = left->offset + *right_constant,
          .integer_part = left->integer_part,
      };
    if (expression.op == "-")
      return AffineIndexIdentifierOffset{
          .name = left->name,
          .offset = left->offset - *right_constant,
          .integer_part = left->integer_part,
      };
  }

  const std::optional<int> left_constant = numeric_index_value(*expression.left);
  const std::optional<AffineIndexIdentifierOffset> right =
      affine_index_identifier_offset(*expression.right);
  if (expression.op == "+" && left_constant.has_value() && right.has_value()) {
    return AffineIndexIdentifierOffset{
        .name = right->name,
        .offset = right->offset + *left_constant,
        .integer_part = right->integer_part,
    };
  }

  return std::nullopt;
}

}  // namespace mkpro::core
