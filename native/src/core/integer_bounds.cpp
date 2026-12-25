#include "mkpro/core/integer_bounds.hpp"

#include "mkpro/core/constant_folder.hpp"
#include "mkpro/core/emit/integer_power.hpp"
#include "mkpro/core/emit/lowering_context.hpp"
#include "mkpro/core/expression_operators.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/statement_expressions.hpp"
#include "mkpro/core/v2_const.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>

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

static IntegerBounds square_bounds(IntegerBounds a) {
  const auto [low, high] = std::minmax({a.first * a.first, a.second * a.second});
  return {a.first <= 0 && a.second >= 0 ? 0 : low, high};
}

bool exact_decimal_division(long long magnitude, double divisor) {
  if (!std::isfinite(divisor) || divisor == 0 || std::trunc(divisor) != divisor)
    return false;
  double n = std::abs(divisor);
  while (std::fmod(n, 10) == 0)
    n /= 10;
  double scaled = static_cast<double>(magnitude);
  for (const int factor : {2, 5}) {
    while (std::fmod(n, factor) == 0) {
      n /= factor;
      scaled *= 10 / factor;
    }
  }
  return n == 1 && scaled < 1e8;
}

// Evaluate the endpoints in decimal arithmetic. Binary floating point
// would give the wrong truncation for e.g. int(100 * 0.29).
static std::optional<IntegerBounds>
truncated_binary(IntegerBounds range, const Expression& operand, const std::string& op,
                 bool reversed, const std::map<std::string, Expression>& constants) {
  const auto literal = fold_numeric_constant(operand, constants);
  if (!literal)
    return std::nullopt;
  const auto at = [&](long long value) -> std::optional<long long> {
    Expression calculation{
        .kind = "binary",
        .op = op,
        .left = std::make_shared<Expression>(number_expression(std::to_string(value))),
        .right = std::make_shared<Expression>(*literal)};
    if (reversed)
      std::swap(calculation.left, calculation.right);
    const auto exact = fold_numeric_constant(calculation, constants);
    if (!exact)
      return std::nullopt;
    const auto n = numeric_value_of_expression(*exact, constants);
    if (!n || !std::isfinite(*n) || std::abs(*n) > 1e9)
      return std::nullopt;
    return static_cast<long long>(*n);
  };
  const auto low = at(range.first), high = at(range.second);
  if (!low || !high)
    return std::nullopt;
  return std::minmax({*low, *high});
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
    if (name == "sum") {
      IntegerBounds result{0, 0};
      for (const auto& term : e.args) {
        const auto part = bounds(term);
        if (!part)
          return std::nullopt;
        result.first += part->first;
        result.second += part->second;
        if (result.first < -99999999 || result.second > 99999999)
          return std::nullopt;
      }
      return result;
    }
    // The parser represents random(lo..hi) as int(random(width)) + lo.
    // A one-element range still draws once, as int(random()) + lo.
    if (name == "int" && arg.kind == "call" && arg.callee == "random") {
      if (arg.args.empty())
        return IntegerBounds{0, 0};
      if (arg.args.size() == 1) {
        const auto width = bounds(arg.args.front());
        if (width && width->first > 0 && width->second <= 100000000)
          return IntegerBounds{0, width->second - 1};
      }
      if (arg.args.size() == 2 || arg.args.size() == 3) {
        const auto lo = bounds(arg.args[0]), hi = bounds(arg.args[1]);
        if (lo && hi && lo->second < hi->first && lo->first >= -99999999 &&
            hi->second <= 100000000) {
          // The upper endpoint is open. Negative fractions truncate toward zero.
          return IntegerBounds{lo->first, hi->second - (hi->second > 0 ? 1 : 0)};
        }
      }
    }
    if (name == "int" && arg.kind == "binary" && arg.left && arg.right &&
        (arg.op == "*" || arg.op == "+" || arg.op == "-")) {
      if (const auto a = bounds(*arg.left))
        if (const auto result = truncated_binary(*a, *arg.right, arg.op, false, constants))
          return result;
      if (const auto b = bounds(*arg.right))
        if (const auto result = truncated_binary(*b, *arg.left, arg.op, true, constants))
          return result;
    }
    if (name == "int" && arg.kind == "binary" && arg.op == "/" && arg.left && arg.right) {
      auto a = bounds(*arg.left), b = bounds(*arg.right);
      if (a && b && b->first == b->second && b->first != 0)
        return std::minmax({a->first / b->first, a->second / b->first});
    }
    const auto a = bounds(arg);
    if (!a && name == "sign" && e.args.size() == 1)
      return IntegerBounds{-1, 1};
    if (!a)
      return std::nullopt;
    if (name == "int")
      return a;
    if (name == "sqr")
      return square_bounds(*a);
    if (name == "sign") {
      const auto sign = [](long long v) { return (v > 0) - (v < 0); };
      return IntegerBounds{sign(a->first), sign(a->second)};
    }
    if (name == "abs") {
      const auto [low, high] = std::minmax({std::abs(a->first), std::abs(a->second)});
      return IntegerBounds{a->first <= 0 && a->second >= 0 ? 0 : low, high};
    }
    if (e.args.size() == 2) {
      const auto b = bounds(e.args[1]);
      if (!b)
        return std::nullopt;
      if (name == "min" || name == "max" || name == "min0" || name == "max0") {
        const bool minimum = name == "min" || name == "min0";
        const auto select = [minimum](long long x, long long y) {
          return minimum ? std::min(x, y) : std::max(x, y);
        };
        IntegerBounds result{select(a->first, b->first), select(a->second, b->second)};
        if (name == "min0" || name == "max0") {
          if (*a == IntegerBounds{0, 0} || *b == IntegerBounds{0, 0})
            return IntegerBounds{0, 0};
          if ((a->first <= 0 && a->second >= 0) || (b->first <= 0 && b->second >= 0)) {
            result.first = std::min(result.first, 0LL);
            result.second = std::max(result.second, 0LL);
          }
        }
        return result;
      }
      if (name == "pow") {
        // A runtime exponent can still use F x^y even when its declared
        // interval is a singleton. Only the integer chain guarantees digits.
        const auto n =
            emit::integer_power_exponent(numeric_value_of_expression(e.args[1], constants));
        if (!n || *n < 0)
          return std::nullopt;
        if (*n == 2)
          return square_bounds(*a);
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
  // Division by a fractional literal can be integer scaling, as in b / 0.5.
  if (e.op == "/" && a && !b) {
    const Expression reciprocal{.kind = "call", .callee = "inv", .args = {*e.right}};
    if (const auto inverse = fold_numeric_constant(reciprocal, constants)) {
      const auto factor = bounds(*inverse);
      if (factor) {
        const auto k = factor->first;
        const auto result = std::minmax({a->first * k, a->second * k});
        if (result.first >= -99999999 && result.second <= 99999999)
          return result;
      }
    }
  }
  if (e.op == "*" && (!a || !b)) {
    const auto& quotient = a ? *e.right : *e.left;
    const auto& scale = a ? a : b;
    if (scale && scale->first == scale->second && quotient.kind == "binary" && quotient.op == "/" &&
        quotient.left && quotient.right && bounds(*quotient.right) == scale) {
      const auto original = bounds(*quotient.left);
      if (original &&
          exact_decimal_division(std::max(std::abs(original->first), std::abs(original->second)),
                                 static_cast<double>(scale->first)))
        return original;
    }
  }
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
  if (e.op == "*" && e.left->kind == "identifier" && e.right->kind == "identifier" &&
      e.left->name == e.right->name)
    return square_bounds(*a);
  if (e.op == "*")
    return std::minmax(
        {a->first * b->first, a->first * b->second, a->second * b->first, a->second * b->second});
  if (e.op == "/" && b->first == b->second && b->first != 0) {
    const auto divisor = b->first;
    const auto& numerator = *e.left;
    const auto multiple = [&](const Expression& factor) {
      const auto f = bounds(factor);
      return f && f->first == f->second && f->first % divisor == 0;
    };
    // Both endpoints can divide evenly while an interior value does not.
    // Check the numerator's structure and the eight-digit mantissa.
    const auto exact = [&] {
      if (std::abs(divisor) == 1)
        return true;
      if (a->first < -99999999 || a->second > 99999999)
        return false;
      if (a->first == a->second)
        return a->first % divisor == 0;
      if (numerator.kind != "binary" || !numerator.left || !numerator.right)
        return false;
      if (numerator.op == "*")
        return multiple(*numerator.left) || multiple(*numerator.right);
      return numerator.op == "+" && std::abs(divisor) == 2 &&
             numerator.left->kind == "identifier" && numerator.right->kind == "identifier" &&
             numerator.left->name == numerator.right->name;
    };
    if (exact())
      return std::minmax({a->first / divisor, a->second / divisor});
  }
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

std::set<std::string> unstable_scalar_ranges(
    const V2Program& program, const std::map<std::string, Expression>& constants) {
  BoundedFields stable;
  for (const auto& field : program.state)
    if (!field.bank && (field.type == "counter" || field.type == "flag"))
      stable.emplace(field.name, &field);
  if (stable.empty())
    return {};

  // After call lifting, direct calls store their arguments in the formal
  // parameters. A parameter supplied only by sign(x) is a unit step even
  // when x has no integer range. Check all stores to it below as usual.
  const V2StateField unit{.type = "counter", .min = -1, .max = 1};
  std::map<std::string, const V2Rule*> procedures;
  std::set<std::string> supplied;
  for (const auto& rule : program.rules) {
    if (rule.params.empty())
      continue;
    procedures.emplace(rule.name, &rule);
    for (const auto& param : rule.params)
      stable.try_emplace(param, &unit);
  }
  std::set<std::string> invalid;
  const auto invalidate = [&](const std::string& name) {
    if (const auto it = stable.find(name); it != stable.end()) {
      if (it->second != &unit)
        invalid.insert(name);
      stable.erase(it);
    }
  };
  std::vector<std::pair<std::string, Expression>> stores;
  std::set<const V2Statement*> guarded;
  const auto collect = [&](const V2Statement& s) {
    if (s.kind == "v2_invoke" && s.name && procedures.contains(*s.name)) {
      const auto& params = procedures.at(*s.name)->params;
      for (std::size_t i = 0; i < params.size(); ++i) {
        if (i >= s.args.size()) {
          invalidate(params[i]);
          continue;
        }
        supplied.insert(params[i]);
        stores.emplace_back(params[i], parse_expression(s.args[i], s.line));
      }
    }
    if (s.kind == "v2_if" && !s.negated && s.body.empty() && s.predicate &&
        s.predicate->kind == "v2_compare" && !s.then_body.empty()) {
      const auto& p = *s.predicate;
      const auto& step = s.then_body.front();
      if (step.kind == "v2_update" && step.target == p.left && step.expr == "1" &&
          stable.contains(p.left)) {
        const auto& field = *stable.at(p.left);
        if ((step.op == "-=" && p.op == ">" && field.min && p.right == std::to_string(*field.min)) ||
            (step.op == "+=" && p.op == "<" && field.max && p.right == std::to_string(*field.max)))
          guarded.insert(&step);
      }
    }
    for (const auto& output : s.outputs)
      invalidate(output.target);
    for (const auto& name : s.clobbers)
      invalidate(name);
    if (!s.target || !stable.contains(*s.target))
      return;
    if (s.kind == "v2_assign" && s.expr)
      stores.emplace_back(*s.target, parse_expression(*s.expr, s.line));
    else if ((s.kind == "v2_update" && !guarded.contains(&s)) || s.kind == "v2_read")
      invalidate(*s.target);
  };
  visit_statements(program.body, collect);
  for (const auto& rule : program.rules)
    visit_statements(rule.body, collect);
  for (const auto& rule : program.rules)
    for (const auto& param : rule.params)
      if (!supplied.contains(param))
        invalidate(param);

  // An assignment can depend on a field invalidated later, including on
  // the next loop iteration. Keep only inductive interval invariants.
  std::size_t before;
  do {
    before = stable.size();
    for (const auto& [name, value] : stores) {
      if (!stable.contains(name))
        continue;
      const auto target = integer_bounds(Expression{.kind = "identifier", .name = name},
                                         constants, stable);
      const auto stored = integer_bounds(value, constants, stable);
      if (!target || !stored || stored->first < target->first || stored->second > target->second)
        invalidate(name);
    }
  } while (stable.size() != before);
  return invalid;
}

} // namespace mkpro::core
