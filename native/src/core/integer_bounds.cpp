#include "mkpro/core/integer_bounds.hpp"

#include "mkpro/core/constant_folder.hpp"
#include "mkpro/core/emit/integer_power.hpp"
#include "mkpro/core/emit/lowering_context.hpp"
#include "mkpro/core/expression_operators.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/v2_const.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace mkpro::core {

std::optional<std::pair<int, int>> coord_field_bounds(const LoweringContext& context,
                                                      const V2StateField& field) {
  if (field.type != "coord" || !field.domain.has_value())
    return std::nullopt;
  const auto board_it = context.boards.find(*field.domain);
  if (board_it == context.boards.end())
    return std::nullopt;
  const V2Board& board = *board_it->second;
  if (board.height == 1)
    return std::pair<int, int>{board.x_min, board.x_max};
  if (board.width == 1)
    return std::pair<int, int>{board.y_min, board.y_max};
  if (board.x_min >= 0 && board.x_max <= 9 && board.y_min >= 0 && board.y_max <= 9) {
    return std::pair<int, int>{board.x_min + 10 * board.y_min, board.x_max + 10 * board.y_max};
  }
  return std::nullopt;
}

// Constant bank indices can already have been lowered to scalar register
// names. Recover the declaration using the bank's actual storage mapping.
static const V2StateField* declared_field(const Expression& e, const BoundedFields& fields,
                                          const LoweringContext* context) {
  const auto key = e.kind == "identifier" ? e.name : bank_member_key(e.base, e.field);
  if (const auto it = fields.find(key); it != fields.end())
    return it->second;
  if (context) {
    for (const auto& [name, field] : context->state_banks) {
      if (e.kind == "indexed" && key == name)
        return field;
      if (e.kind == "identifier")
        for (int i = field->bank->min; i <= field->bank->max; ++i)
          if (e.name == state_bank_element_name(*field, i))
            return field;
    }
  }
  return nullptr;
}

std::optional<IntegerBounds> integer_bounds(const Expression& e,
                                            const std::map<std::string, Expression>& constants,
                                            const BoundedFields& fields,
                                            const LoweringContext* context) {
  if (e.kind == "identifier" || e.kind == "indexed") {
    if (const auto* field = declared_field(e, fields, context)) {
      if (field->type == "flag")
        return IntegerBounds{0, 1};
      if (field->type == "counter" && field->min && field->max)
        return IntegerBounds{*field->min, *field->max};
      if (context && field->type == "coord")
        return coord_field_bounds(*context, *field);
    }
    if (e.kind == "indexed" || !constants.contains(e.name))
      return std::nullopt;
  }
  if ((e.kind == "binary" &&
       (is_comparison_operator(e.op) || e.op == "&&" || e.op == "||" || e.op == "in")) ||
      (e.kind == "unary" && e.op == "!"))
    return IntegerBounds{0, 1};

  // Use the decimal folder, including for e.g. 100 / 5. Bound intermediate
  // magnitudes before any products, keeping interval arithmetic in int64.
  if (const auto literal = fold_numeric_constant(e, constants)) {
    const auto n = numeric_value_of_expression(*literal, constants);
    if (!n || !std::isfinite(*n) || std::trunc(*n) != *n || std::abs(*n) > 1e9)
      return std::nullopt;
    const auto v = static_cast<long long>(*n);
    return IntegerBounds{v, v};
  }
  const auto bounds = [&](const Expression& arg) -> std::optional<IntegerBounds> {
    auto range = integer_bounds(arg, constants, fields, context);
    if (range && range->first >= -1000000000 && range->second <= 1000000000)
      return range;
    return std::nullopt;
  };
  if (e.kind == "unary" && e.op == "-" && e.expr) {
    if (const auto a = bounds(*e.expr))
      return IntegerBounds{-a->second, -a->first};
  }
  if (e.kind == "call" && !e.args.empty()) {
    std::string name = e.callee;
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char ch) { return std::tolower(ch); });
    const auto& arg = e.args.front();
    if (name == "int" && arg.kind == "binary" && arg.op == "/" && arg.left && arg.right) {
      auto a = bounds(*arg.left), b = bounds(*arg.right);
      if (a && b && b->first == b->second && b->first != 0)
        return std::minmax({a->first / b->first, a->second / b->first});
    }
    const auto a = bounds(arg);
    if (!a)
      return std::nullopt;
    if (name == "int")
      return a;
    if (name == "abs") {
      const auto [low, high] = std::minmax({std::abs(a->first), std::abs(a->second)});
      return IntegerBounds{a->first <= 0 && a->second >= 0 ? 0 : low, high};
    }
    if (e.args.size() == 2) {
      const auto b = bounds(e.args[1]);
      if (!b)
        return std::nullopt;
      if (name == "min")
        return IntegerBounds{std::min(a->first, b->first), std::min(a->second, b->second)};
      if (name == "max")
        return IntegerBounds{std::max(a->first, b->first), std::max(a->second, b->second)};
      if (name == "pow") {
        // A runtime exponent can still use F x^y even when its declared
        // interval is a singleton. Only the integer chain guarantees digits.
        const auto n =
            emit::integer_power_exponent(numeric_value_of_expression(e.args[1], constants));
        if (!n || *n < 0)
          return std::nullopt;
        long long low = 1, high = 1;
        for (int i = 0; i < *n; ++i) {
          low *= a->first;
          high *= a->second;
          if (std::abs(low) > 1000000000 || std::abs(high) > 1000000000)
            return std::nullopt;
        }
        if (*n > 0 && *n % 2 == 0 && a->first <= 0 && a->second >= 0)
          return IntegerBounds{0, std::max(low, high)};
        return std::minmax({low, high});
      }
    }
  }
  if (e.kind != "binary" || !e.left || !e.right)
    return std::nullopt;
  auto a = bounds(*e.left), b = bounds(*e.right);
  if (!a || !b)
    return std::nullopt;
  if (e.op == "+")
    return IntegerBounds{a->first + b->first, a->second + b->second};
  if (e.op == "-") {
    if (e.left->kind == "identifier" && e.right->kind == "identifier" &&
        e.left->name == e.right->name)
      return IntegerBounds{0, 0};
    return IntegerBounds{a->first - b->second, a->second - b->first};
  }
  if (e.op == "*")
    return std::minmax(
        {a->first * b->first, a->first * b->second, a->second * b->first, a->second * b->second});
  if (e.op == "/" && b->first == b->second && std::abs(b->first) == 1)
    return std::minmax({a->first / b->first, a->second / b->first});
  if (e.op == "%" && (b->first > 0 || b->second < 0)) {
    const auto limit = std::max(std::abs(b->first), std::abs(b->second)) - 1;
    if (std::max(std::abs(a->first), std::abs(a->second)) <
        std::min(std::abs(b->first), std::abs(b->second)))
      return a;
    return IntegerBounds{std::max(-limit, std::min(0LL, a->first)),
                         std::min(limit, std::max(0LL, a->second))};
  }
  return std::nullopt;
}

} // namespace mkpro::core
