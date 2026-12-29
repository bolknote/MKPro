#include "mkpro/core/integer_bounds.hpp"

#include "emit/lowering/random.hpp"
#include "mkpro/core/constant_folder.hpp"
#include "mkpro/core/emit/integer_power.hpp"
#include "mkpro/core/emit/lowering/expr.hpp"
#include "mkpro/core/emit/lowering_context.hpp"
#include "mkpro/core/expression_operators.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/rule_cfg.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/statement_expressions.hpp"
#include "mkpro/core/v2_const.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <span>

namespace mkpro::core {

std::optional<Expression> preceding_roll(const V2Program* program,
                                         const std::vector<V2Statement>& block, std::size_t index) {
  if (!index)
    return std::nullopt;
  const auto* origin = &block[--index];
  if (origin->kind != "v2_assign" || !origin->target || !origin->expr)
    return std::nullopt;
  while (index) {
    const auto& source = block[--index];
    if (source.kind != "v2_assign" || !source.target || !source.expr ||
        *source.target != *origin->expr)
      break;
    const auto location = parse_expression(*source.target, source.line);
    if (location.kind != "identifier" &&
        !(location.kind == "indexed" && location.index && numeric_index_value(*location.index)))
      break;
    origin = &source;
  }
  auto rhs = parse_expression(*origin->expr, origin->line);
  std::set<std::string> seen;
  while (program && rhs.kind == "call" && rhs.args.empty()) {
    const auto fn = std::ranges::find(program->rules, rhs.callee, &V2Rule::name);
    if (fn == program->rules.end())
      break;
    if (!seen.insert(rhs.callee).second || !fn->params.empty() || fn->body.size() != 1 ||
        fn->body.front().kind != "v2_return" || !fn->body.front().expr)
      return std::nullopt;
    rhs = parse_expression(*fn->body.front().expr, fn->body.front().line);
  }
  static const std::set<std::string> random_call{"random"};
  if (!expression_calls_any(rhs, random_call))
    return std::nullopt;
  // Never reuse bounds that depend on the post-assignment value of a
  // mutable variable, or on bindings private to a called function.
  bool closed = true;
  visit_variable_names(rhs, [&](const auto&) { closed = false; });
  return closed ? std::optional<Expression>(std::move(rhs)) : std::nullopt;
}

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

// Repeated reads can cancel only when evaluating a subscript cannot
// change either the bank or the address (including via read or a call).
static bool same_stable_read(const Expression& a, const Expression& b) {
  if (a.kind != b.kind)
    return false;
  if (a.kind == "identifier")
    return a.name == b.name;
  return a.kind == "indexed" && expression_is_call_free(a) &&
         expression_source(a) == expression_source(b);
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
    if (name == "grid_norm" || name == "grid_wrap") {
      // The exact remainder proof covers only eight input digits. Do not
      // reinstate a range rejected by the decimal folder for a larger input.
      if (const auto input = numeric_value_of_expression(arg, constants);
          input && std::abs(*input) >= 1e8)
        return std::nullopt;
      if (const auto width = emit::grid_norm_call_width(e.args))
        return IntegerBounds{1, *width};
    }
    if ((name == "digit_set" || name == "digit_add") && e.args.size() == 3) {
      const auto value = bounds(arg), index = bounds(e.args[1]), digit = bounds(e.args[2]);
      // Adding a place value is a signed translation. Only extracting and
      // replacing an existing digit needs a nonnegative input.
      if (value && value->first >= (name == "digit_add" ? -99999999 : 0) &&
          value->second <= 99999999 &&
          index && index->first == index->second && index->first >= 1 && index->first <= 8 &&
          digit && (name == "digit_add" || (digit->first >= 0 && digit->second <= 9))) {
        long long place = 1;
        for (long long i = 1; i < index->first; ++i)
          place *= 10;
        if (name == "digit_add") {
          const auto low = value->first + digit->first * place;
          const auto high = value->second + digit->second * place;
          if (low >= -99999999 && high <= 99999999)
            return IntegerBounds{low, high};
          return std::nullopt;
        }
        // Replacing a digit preserves the upper block and the low
        // remainder. The latter can wrap inside the input interval.
        const auto block = place * 10;
        const bool same = value->first / place == value->second / place;
        return IntegerBounds{value->first / block * block + digit->first * place +
                                 (same ? value->first % place : 0),
                             value->second / block * block + digit->second * place +
                                 (same ? value->second % place : place - 1)};
      }
    }
    if (name == "sum") {
      // Preserve exact prefix bounds without building a recursive tree.
      // An immediately repeated read cancels only with its opposite.
      IntegerBounds result{0, 0}, previous{0, 0};
      const Expression* last = nullptr;
      for (const auto& term : e.args) {
        const auto part = bounds(term);
        if (!part)
          return std::nullopt;
        const auto prefix = result;
        if (last && term.op == "-" && term.expr && same_stable_read(*last, *term.expr)) {
          result = previous;
        } else {
          result.first += part->first;
          result.second += part->second;
        }
        if (result.first < -99999999 || result.second > 99999999)
          return std::nullopt;
        previous = prefix;
        last = &term;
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
  // Two equal halves recover their common input over the full
  // exact decimal domain, independently of any enumeration budget.
  if (!a && !b && e.op == "+" && e.left->op == "/" && e.right->op == "/" &&
      e.left->left && e.right->left && e.left->right && e.right->right &&
      same_stable_read(*e.left->left, *e.right->left) &&
      numeric_value_of_expression(*e.left->right, constants) == 2 &&
      numeric_value_of_expression(*e.right->right, constants) == 2) {
    if (const auto whole = bounds(*e.left->left);
        whole && exact_decimal_division(std::max(std::abs(whole->first),
                                                std::abs(whole->second)), 2))
      return whole;
  }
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
    // Multiplication by an exact decimal reciprocal has the same
    // precision requirement as the corresponding division. Restrict the
    // cancellation to terminating fractions representable for every input.
    if (scale && scale->first == scale->second && quotient.op == "*" &&
        quotient.left && quotient.right) {
      for (bool swapped : {false, true}) {
        const auto factor = numeric_value_of_expression(swapped ? *quotient.left : *quotient.right,
                                                       constants);
        const auto original = bounds(swapped ? *quotient.right : *quotient.left);
        if (factor && original && *factor * static_cast<double>(scale->first) == 1.0 &&
            exact_decimal_division(std::max(std::abs(original->first), std::abs(original->second)),
                                   static_cast<double>(scale->first)))
          return original;
      }
    }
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
    // Both evaluations of a stable array element refer to the same
    // value. An effectful subscript (including read()) cannot be paired.
    const auto same_read = [&](const Expression& term) {
      return same_stable_read(term, *e.right);
    };
    // Equal pure products also cancel (two reads or draws never do).
    if (e.left->kind == e.right->kind &&
        (same_read(*e.left) ||
         (e.left->op == "*" && e.right->op == "*" && expression_is_call_free(e) &&
          expression_source(*e.left) == expression_source(*e.right))))
      return IntegerBounds{0, 0};
    if (e.left->op == "*" && e.left->left && e.left->right &&
        a->first >= -99999999 && a->second <= 99999999 &&
        expression_is_call_free(*e.left)) {
      for (bool swapped : {false, true}) {
        const auto& term = swapped ? *e.left->left : *e.left->right;
        if (!same_read(term))
          continue;
        const auto factor = bounds(swapped ? *e.left->right : *e.left->left);
        if (factor && factor->first == factor->second) {
          const auto k = factor->first - 1;
          return std::minmax({k * b->first, k * b->second});
        }
      }
    }
    // Keep correlations in exact integer sums. The same scalar denotes
    // the same value only if evaluating the other term cannot write it.
    if (e.left->op == "+" && e.left->left && e.left->right &&
        a->first >= -99999999 && a->second <= 99999999 &&
        expression_is_call_free(*e.left)) {
      for (bool swapped : {false, true}) {
        const auto& term = swapped ? *e.left->left : *e.left->right;
        if (same_read(term))
          return bounds(swapped ? *e.left->right : *e.left->left);
      }
    }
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

std::optional<IntegerBounds> runtime_integer_bounds(const Expression& expression,
                                                    const LoweringContext& context) {
  if (expression_calls_any(expression, context.rules))
    return std::nullopt;
  if (!context.unstable_scalar_ranges.empty()) {
    bool unstable = false;
    visit_expression_nodes(expression, [&](const Expression& node) {
      if ((node.kind == "identifier" && context.unstable_scalar_ranges.contains(node.name)) ||
          (node.kind == "indexed" &&
           context.unstable_scalar_ranges.contains(bank_member_key(node.base, node.field))))
        unstable = true;
    });
    if (unstable)
      return std::nullopt;
  }
  return integer_bounds(expression, context.constants, context.state_fields, &context);
}

// Subtraction orders small integers exactly. In a finite block, lifted
// expressions and packed locals can have that property without a declared
// counter range. Join every store, including stores on alternative paths.
// Back edges, unknown writes and non-leaf calls require the decimal selector.
bool exact_integer_order(const LoweringContext& context, const Expression& left,
                         const Expression& right) {
  const auto small = [](const std::optional<IntegerBounds>& r) {
    return r && r->first >= -99999999 && r->second <= 99999999;
  };
  if (small(runtime_integer_bounds(left, context)) && small(runtime_integer_bounds(right, context)))
    return true;
  if (!context.program || expression_calls_any(left, context.rules) ||
      expression_calls_any(right, context.rules))
    return false;

  std::map<std::string, V2StateField> storage;
  BoundedFields bounds;
  const auto interval = [](IntegerBounds r) {
    return V2StateField{.type = "counter", .min = static_cast<int>(r.first),
                        .max = static_cast<int>(r.second)};
  };
  const auto infer = [&](const Expression& e) {
    return integer_bounds(e, context.constants, bounds);
  };
  for (const auto& field : context.program->state) {
    if (field.bank || field.initial_stack)
      return false;
    if (field.initial) {
      auto r = infer(parse_expression(*field.initial, field.line));
      if (!small(r))
        return false;
      bounds[field.name] = &(storage[field.name] = interval(*r));
    }
  }

  const auto write = [&](const V2Statement& s, std::optional<IntegerBounds> r) {
    if (!s.target || !small(r))
      return false;
    const auto& name = *s.target;
    if (s.kind == "v2_update") {
      if (!bounds.contains(name) || (s.op != "+=" && s.op != "-="))
        return false;
      if (s.op == "-=")
        r = IntegerBounds{-r->second, -r->first};
      r->first += *bounds.at(name)->min;
      r->second += *bounds.at(name)->max;
      if (!small(r))
        return false;
    }
    if (const auto found = bounds.find(name); found != bounds.end()) {
      r->first = std::min<long long>(r->first, *found->second->min);
      r->second = std::max<long long>(r->second, *found->second->max);
    } else if (!name.starts_with("__mkpro_")) {
      // Only a compiler temporary is guaranteed initialized before its
      // first use. Never infer the incoming value of a user field.
      return true;
    }
    bounds[name] = &(storage[name] = interval(*r));
    return true;
  };

  const auto assignment = [&](const V2Statement& s, const Expression& e) {
    if (!expression_calls_any(e, context.rules))
      return write(s, infer(e));
    const auto fn = context.rules.find(e.callee);
    if (e.kind != "call" || fn == context.rules.end())
      return false;
    const auto& rule = *fn->second;
    if (rule.params.size() != e.args.size() || rule.body.empty() ||
        rule.body.back().kind != "v2_return" || !rule.body.back().expr)
      return false;
    for (std::size_t i = 0; i + 1 < rule.body.size(); ++i) {
      const auto& step = rule.body[i];
      if (!rule.params.empty() || step.kind != "v2_update" || !step.expr)
        return false;
      const auto value = parse_expression(*step.expr, step.line);
      if (expression_calls_any(value, context.rules) || !write(step, infer(value)))
        return false;
    }
    auto local = bounds;
    std::vector<V2StateField> parameters(e.args.size());
    for (std::size_t i = 0; i < e.args.size(); ++i) {
      const auto r = infer(e.args[i]);
      if (!small(r) || expression_calls_any(e.args[i], context.rules))
        return false;
      parameters[i] = interval(*r);
      local[rule.params[i]] = &parameters[i];
    }
    const auto value = parse_expression(*rule.body.back().expr, rule.body.back().line);
    return !expression_calls_any(value, context.rules) &&
           write(s, integer_bounds(value, context.constants, local));
  };

  bool safe = true;
  visit_statements(context.program->body, [&](const V2Statement& s) {
    if (!safe)
      return;
    if ((s.kind == "v2_assign" || s.kind == "v2_update") && s.expr && s.target &&
        s.target->find('[') == std::string::npos) {
      safe = assignment(s, parse_expression(*s.expr, s.line));
      return;
    }
    if (!s.is_if() && s.kind != "v2_condition" && s.kind != "v2_block" &&
        s.kind != "v2_stop" && s.kind != "v2_preview" && s.kind != "v2_show") {
      safe = false;
      return;
    }
    visit_statement_expressions(s, [&](const std::string& text, int line) {
      if (text.find('(') != std::string::npos && expression_calls_any(parse_expression(text, line), context.rules))
        safe = false;
    });
  });
  return safe && small(infer(left)) && small(infer(right));
}

// К max compares two-digit exponents. A nonzero integer has order 0..99,
// so two integers cannot alias. A one-digit integer also cannot alias
// any ordinary input word (-99..99). Keep the signed-zero checks separate.
bool compact_minmax_order(const LoweringContext& context, const Expression& left,
                          const Expression& right) {
  const auto a = runtime_integer_bounds(left, context);
  const auto b = runtime_integer_bounds(right, context);
  const auto digit = [](const auto& bounds) {
    return bounds && bounds->first >= -9 && bounds->second <= 9;
  };
  if (a && b)
    return true;
  // A division can leave order -100 in X. It aliases order 0 even
  // with a one-digit bound, so the ordinary input argument no longer holds.
  if (emit::needs_extremum_guard(left, context) || emit::needs_extremum_guard(right, context))
    return false;
  if (digit(a) || digit(b))
    return true;
  if (!context.program)
    return false;

  // A range can be lost at a read, a clamp or a loop back edge without
  // losing integrality. Compute the inductive set over *all* stores, including
  // lifted results. Never infer it just from the initializer or the last arm.
  std::set<std::string> integral;
  std::vector<std::pair<std::string, Expression>> stores;
  for (const auto& field : context.program->state) {
    if (field.bank || field.initial_stack)
      continue;
    if (field.initial) {
      integral.insert(field.name);
      stores.emplace_back(field.name, parse_expression(*field.initial, field.line));
    } else if (field.type == "counter" || field.type == "flag") {
      integral.insert(field.name);
    }
  }
  std::set<std::string> invalid;
  const auto collect = [&](const V2Statement& s) {
    for (const auto& output : s.outputs)
      invalid.insert(output.target);
    invalid.insert(s.clobbers.begin(), s.clobbers.end());
    if (!s.target)
      return;
    const auto& name = *s.target;
    if (s.kind == "v2_read") {
      const auto it = context.state_fields.find(name);
      if (it == context.state_fields.end() || it->second->type != "counter")
        invalid.insert(name);
    } else if (s.kind == "v2_assign" || s.kind == "v2_update") {
      if (!s.expr || (s.op && s.op != "+=" && s.op != "-=" && s.op != "*=")) {
        invalid.insert(name);
        return;
      }
      if (name.starts_with("__mkpro_call_"))
        integral.insert(name);
      stores.emplace_back(name, parse_expression(*s.expr, s.line));
    }
  };
  visit_statements(context.program->body, collect);
  for (const auto& rule : context.program->rules)
    visit_statements(rule.body, collect);
  for (const auto& name : invalid)
    integral.erase(name);

  // A leaf formula inherits facts from the actual arguments at this
  // call. Keep those facts local: another call may pass a fractional word.
  using Parameters = std::map<std::string, bool>;
  const auto integer = [&](const Expression& e, const auto& self,
                           const Parameters& params = {}) -> bool {
    if (e.kind == "identifier" && params.contains(e.name))
      return params.at(e.name);
    if (e.kind == "identifier" && integral.contains(e.name))
      return true;
    if (e.kind == "unary" && e.expr)
      return e.op == "!" || (e.op == "-" && self(*e.expr, self, params));
    if (e.kind == "binary" && e.left && e.right)
      return is_comparison_operator(e.op) || e.op == "&&" || e.op == "||" ||
             ((e.op == "+" || e.op == "-" || e.op == "*" || e.op == "%") &&
              self(*e.left, self, params) && self(*e.right, self, params));
    if (e.kind == "call") {
      if (const auto it = context.rules.find(e.callee); it != context.rules.end()) {
        // Only leaf returns. A comparison is integral even when its
        // parameters are unknown. Do not follow recursive calls.
        const auto& rule = *it->second;
        if (rule.params.size() != e.args.size())
          return false;
        Parameters actual;
        for (std::size_t i = 0; i < e.args.size(); ++i)
          actual[rule.params[i]] = rule.body.size() == 1 && self(e.args[i], self, params);
        bool valid = true, found = false;
        visit_statements(rule.body, [&](const V2Statement& s) {
          if (s.kind == "v2_return" && s.expr) {
            found = true;
            const auto v = parse_expression(*s.expr, s.line);
            valid &= !expression_calls_any(v, context.rules) && self(v, self, actual);
          }
        });
        return found && valid;
      }
      if (e.callee == "int" || e.callee == "sign" || e.callee == "bit_has" ||
          e.callee == "digit_at" || e.callee == "grid_norm" || e.callee == "grid_wrap")
        return true;
      if (e.callee == "min" || e.callee == "max" || e.callee == "min0" ||
          e.callee == "max0" || e.callee == "abs" || e.callee == "sqr" || e.callee == "sum")
        return std::ranges::all_of(e.args, [&](const auto& arg) { return self(arg, self, params); });
    }
    return runtime_integer_bounds(e, context).has_value();
  };
  std::size_t before;
  do {
    before = integral.size();
    for (const auto& [name, value] : stores)
      if (integral.contains(name) && !integer(value, integer))
        integral.erase(name);
  } while (integral.size() != before);
  return (a || integer(left, integer)) && (b || integer(right, integer));
}

// An out-of-range counter can still be integral. In particular incrementing
// past 9 invalidates the upper bound but doesn't introduce fractional digits.
bool integral_steps_only(const LoweringContext& context, const Expression& e) {
  if (e.kind == "call" && e.callee == "abs" && e.args.size() == 1 &&
      !context.rules.contains(e.callee))
    return integral_steps_only(context, e.args.front());
  if (!context.program || e.kind != "identifier" || !context.state_fields.contains(e.name))
    return false;
  const auto& field = *context.state_fields.at(e.name);
  if (field.type != "counter" || field.initial_stack || field.bank)
    return false;
  const auto literal = [&](const std::string& text, int line) {
    const auto expr = parse_expression(text, line);
    if (expression_calls_any(expr, context.rules))
      return false;
    const auto value = numeric_value_of_expression(expr, context.constants);
    return value && std::isfinite(*value) && std::trunc(*value) == *value;
  };
  // A counter input promises an integer, even after a later unit step
  // has invalidated the declared bounds. A raw write has no such contract.
  bool integral = !field.initial || literal(*field.initial, field.line);
  const auto check = [&](const V2Statement& s) {
    if (s.kind == "v2_raw")
      integral = false;
    if (s.target != e.name)
      return;
    if ((s.kind == "v2_assign" || s.kind == "v2_update") &&
        (!s.expr || (s.op && s.op != "+=" && s.op != "-=") || !literal(*s.expr, s.line)))
      integral = false;
  };
  visit_statements(context.program->body, check);
  for (const auto& rule : context.program->rules)
    visit_statements(rule.body, check);
  return integral;
}

namespace {

// Acyclic copies, offsets and unit steps also occur in match selectors and
// lifted call results, which have no declared range. Bound the total absolute
// change in tenths along any path, charging all arms and every call site.
// Each expression may carry at most one previous value, so it cannot double
// the accumulated bound. Reject loops and nested calls instead of guessing.
bool short_decimal_comparison(const LoweringContext& context, const Expression& a,
                              const Expression& b) {
  const auto absolute = [&](const Expression& e) {
    return e.kind == "call" && e.callee == "abs" && e.args.size() == 1 &&
           !context.rules.contains(e.callee);
  };
  if (absolute(a))
    return short_decimal_comparison(context, a.args.front(), b);
  if (absolute(b))
    return short_decimal_comparison(context, a, b.args.front());
  if (!context.program || a.kind != "identifier" || b.kind != "identifier")
    return false;
  const auto& program = *context.program;
  std::set<std::string> available;
  double magnitude = 10; // Boolean results can contribute one.
  bool integral = true;
  int products = 0;
  const auto literal = [&](const Expression& e) {
    if (e.kind != "number" &&
        !(e.kind == "unary" && e.op == "-" && e.expr && e.expr->kind == "number"))
      return false;
    const auto n = numeric_value_of_expression(e, context.constants);
    if (!n || !std::isfinite(*n) || std::trunc(*n * 10) != *n * 10)
      return false;
    integral = integral && std::trunc(*n) == *n;
    magnitude += std::abs(*n * 10);
    return true;
  };
  for (const auto& field : program.state) {
    if (field.initial_stack || field.bank)
      return false;
    if (field.initial) {
      if (!literal(parse_expression(*field.initial, field.line)))
        return false;
      available.insert(field.name);
    }
  }
  // Lifted values are assigned in a condition's prelude before its use.
  // Their assignments are checked below, including both arms of a flag.
  visit_statements(program.body, [&](const V2Statement& s) {
    if (s.kind == "v2_assign" && s.target &&
        (s.target->starts_with("__mkpro_value_") || s.target->starts_with("__mkpro_call_")))
      available.insert(*s.target);
  });
  const auto known = [&](const std::string& name) { return available.contains(name); };
  const auto offset = [&](const auto& self, const Expression& e) -> bool {
    if (e.kind == "identifier")
      return known(e.name);
    if (e.kind == "call" && (e.callee == "max" || e.callee == "min") &&
        !context.rules.contains(e.callee) && e.args.size() == 2)
      return self(self, e.args[0]) && self(self, e.args[1]);
    if (e.kind == "call") {
      // Parameterized rules accepted below only forward an argument.
      return context.rules.contains(e.callee) &&
             std::ranges::all_of(e.args, [&](const auto& arg) { return self(self, arg); });
    }
    if (e.kind == "unary" && e.op == "-" && e.expr)
      return self(self, *e.expr);
    if ((e.kind == "binary" && is_comparison_operator(e.op)) ||
        (e.kind == "unary" && e.op == "!"))
      return true;
    if (e.kind == "binary" && e.op == "*" && e.left && e.right) {
      ++products;
      return self(self, *e.left) && self(self, *e.right);
    }
    if (e.kind == "binary" && e.left && e.right && (e.op == "+" || e.op == "-"))
      return (literal(*e.right) && self(self, *e.left)) ||
             (literal(*e.left) && self(self, *e.right));
    return literal(e);
  };
  bool valid = true;
  int calls = 0;
  const auto inspect = [&](const V2Statement& s) {
    if (s.kind == "v2_raw" || s.kind == "v2_read" || s.kind == "v2_invoke" ||
        s.kind == "v2_loop" || s.kind == "v2_while" || s.kind == "v2_logical_while")
      valid = false;
    if (!valid)
      return;
    if (s.kind == "v2_update")
      valid = s.target && known(*s.target) && (s.op == "+=" || s.op == "-=") &&
              s.expr && literal(parse_expression(*s.expr, s.line));
    if (s.kind == "v2_assign" || s.kind == "v2_return")
      valid = s.expr && offset(offset, parse_expression(*s.expr, s.line));
    visit_statement_expressions(s, [&](const std::string& text, int line) {
      if (text.find('(') != std::string::npos)
        visit_expression_nodes(parse_expression(text, line), [&](const Expression& node) {
          if (node.kind == "call")
            ++calls;
        });
    });
  };
  // An entry assignment may feed a later rule (e.g. a common n + 1
  // already computed by the caller). Only accept a call-free prefix.
  for (const auto& s : program.body) {
    if (s.kind != "v2_assign" || !s.target || !s.expr)
      break;
    const auto value = parse_expression(*s.expr, s.line);
    if (!expression_is_call_free(value) || !offset(offset, value))
      break;
    available.insert(*s.target);
  }
  for (const auto& rule : program.rules) {
    if (!rule.params.empty()) {
      if (rule.body.size() != 1 || rule.body.front().kind != "v2_return" ||
          !rule.body.front().expr ||
          std::ranges::find(rule.params, *rule.body.front().expr) == rule.params.end())
        return false;
      continue;
    }
    visit_statements(rule.body, inspect);
    if (!valid || calls || products)
      return false;
  }
  for (const auto& s : program.body) {
    const std::span region(&s, 1);
    visit_statements(region, inspect);
    if (!valid)
      return false;
    if (s.kind == "v2_assign" && s.target)
      available.insert(*s.target);
  }
  magnitude *= calls + 1.0;
  // One integral product can at most square the sum of absolute inputs.
  if (products)
    return known(a.name) && known(b.name) && products == 1 && integral && magnitude < 100000;
  return known(a.name) && known(b.name) && magnitude < 1e8;
}

} // namespace

// The MK-61 rounds the smaller signed operand while aligning decimal orders.
// Only neighbours straddling a power of ten can disagree about zero. An
// interior integer literal is safe even when the other value is unknown.
bool reversible_condition_difference(const LoweringContext& context, const Expression& a,
                                     const Expression& b) {
  for (const auto* operand : {&a, &b}) {
    if (operand->kind != "number")
      continue;
    const auto number = numeric_value_of_expression(*operand, context.constants);
    if (!number)
      continue;
    double n = std::abs(*number);
    if (n == 0)
      return true;
    if (n <= 99999999 && std::trunc(n) == n) {
      while (std::fmod(n, 10) == 0)
        n /= 10;
      if (n != 1)
        return true;
    }
  }
  if (!expression_is_call_free(a) && !expression_is_call_free(b))
    return false;
  const auto small = [&](const Expression& value) {
    const auto range = runtime_integer_bounds(value, context);
    return range && range->first >= -9999999 && range->second <= 9999999;
  };
  if ((small(a) && (small(b) || integral_steps_only(context, b))) ||
      (small(b) && integral_steps_only(context, a)))
    return true;
  return short_decimal_comparison(context, a, b);
}

std::set<std::string> unstable_scalar_ranges(
    const V2Program& program, const std::map<std::string, Expression>& constants) {
  BoundedFields stable;
  std::map<std::string, const V2StateField*> banks;
  for (const auto& field : program.state) {
    if (field.type != "counter" && field.type != "flag")
      continue;
    if (!field.bank) {
      stable.emplace(field.name, &field);
      continue;
    }
    banks.emplace(state_bank_key(field), &field);
    for (int i = field.bank->min; i <= field.bank->max; ++i)
      stable.emplace(state_bank_element_name(field, i), &field);
  }
  if (stable.empty())
    return {};

  // After call lifting, direct calls store their arguments in the formal
  // parameters. A parameter supplied only by sign(x) is a unit step even
  // when x has no integer range. Check all stores to it below as usual.
  const V2StateField unit{.type = "counter", .min = -1, .max = 1};
  std::map<std::string, const V2Rule*> procedures;
  std::set<std::string> supplied;
  for (const auto& rule : program.rules) {
    procedures.emplace(rule.name, &rule);
    for (const auto& param : rule.params)
      stable.try_emplace(param, &unit);
  }
  std::set<std::string> invalid;
  const auto invalidate = [&](const std::string& name) {
    if (const auto it = stable.find(name); it != stable.end()) {
      if (it->second != &unit) {
        invalid.insert(name);
        if (it->second->bank)
          invalid.insert(state_bank_key(*it->second));
      }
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
    // Indexed writes may still have source syntax, or a previous pass may
    // have turned a constant subscript into the element's storage name.
    if (!banks.empty() && s.target && s.target->find('[') != std::string::npos &&
        (s.kind == "v2_assign" || s.kind == "v2_update" || s.kind == "v2_read")) {
      const auto target = parse_expression(*s.target, s.line);
      const auto bank = banks.find(bank_member_key(target.base, target.field));
      if (bank != banks.end()) {
        const auto& field = *bank->second;
        const auto slot = indexed_setup_storage_name(target);
        for (int i = field.bank->min; i <= field.bank->max; ++i) {
          const auto name = state_bank_element_name(field, i);
          if (slot && name != *slot)
            continue;
          // A dynamic index can write any slot, but a value within
          // the declared bounds preserves the invariant for all of them.
          if (s.kind == "v2_assign" && s.expr) {
            const auto value = parse_expression(*s.expr, s.line);
            if (!expression_calls_any(value, procedures)) {
              stores.emplace_back(name, value);
              continue;
            }
          }
          invalidate(name);
        }
      }
    }
    if (!s.target || !stable.contains(*s.target))
      return;
    if (s.kind == "v2_assign" && s.expr) {
      auto value = parse_expression(*s.expr, s.line);
      if (expression_calls_any(value, procedures))
        invalidate(*s.target);
      else
        stores.emplace_back(*s.target, std::move(value));
    } else if ((s.kind == "v2_update" && !guarded.contains(&s)) || s.kind == "v2_read")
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
