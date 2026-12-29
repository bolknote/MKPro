#include "mkpro/core/source_effects.hpp"
#include "mkpro/core/emit/lowering/expr.hpp"

#include "mkpro/core/builtin_stack_effects.hpp"
#include "mkpro/core/emit/integer_power.hpp"
#include "mkpro/core/integer_bounds.hpp"
#include "mkpro/core/emit/lowering_helpers.hpp"
#include "mkpro/core/expression_operators.hpp"
#include "mkpro/core/rules.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/v2_const.hpp"
#include "minmax.hpp"
#include "random.hpp"
#include "remainder.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>

namespace mkpro::core::emit {

namespace {

bool lower_isolated_binary(ExpressionEmitApi& api, LoweringContext& context,
                           const Expression& left, const Expression& right,
                           int opcode, const std::string& display) {
  // A distinct temporary at every nesting level prevents a nested expression
  // or a callee from overwriting its caller's saved operand.
  const std::string temporary = api.emitter.fresh_label("operand_stack");
  if (!api.ensure_hidden_register(temporary) || !api.lower_expression_to_x(left))
    return false;
  api.emit_store(temporary, "preserve pending operand");
  if (!api.lower_expression_to_x(right))
    return false;
  api.emit_recall(temporary);
  api.emitter.emit_op(0x14, "<->", "restore binary operand order");
  api.emitter.emit_op(opcode, display, "expr " + display);
  api.emitter.current_x_variable.reset();
  api.emitter.current_x_aliases.clear();
  api.emitter.current_x_expression.reset();
  api.emitter.current_x_known_zero = false;
  context.current_x_memory_aliases.clear();
  context.current_y_variable.reset();
  return true;
}

} // namespace

// Peak of the ordinary left-to-right arithmetic evaluation on X/Y/Z/T.
// Recognize pure numeric subtrees only. In particular a callback, a random
// draw or an indexed/destructive operand is not a license to delay a read.
// An optional absent bound means "do not use this scheduling alternative".
std::optional<unsigned> pure_numeric_stack_peak(const Expression& e) {
  if (e.kind == "binary" && is_comparison_operator(e.op) && e.left && e.right)
    return pure_numeric_stack_peak(comparison_value_expression(e));
  if (e.kind == "number" || e.kind == "identifier")
    return 1U;
  if (e.kind == "unary" && e.expr)
    return pure_numeric_stack_peak(*e.expr);
  const Expression* first = nullptr;
  const Expression* second = nullptr;
  if (e.kind == "binary" && e.left && e.right &&
      (e.op == "+" || e.op == "-" || e.op == "*" || e.op == "/" || e.op == "%")) {
    first = e.left.get();
    second = e.right.get();
  } else if (e.kind == "call") {
    // sum() is lowered as a left fold. Each argument after the first
    // shares X/Y/Z/T with one running total, even inside another sum.
    if (e.callee == "sum") {
      unsigned peak = 1;
      for (std::size_t i = 0; i < e.args.size(); ++i) {
        const auto arg = pure_numeric_stack_peak(e.args[i]);
        if (!arg)
          return std::nullopt;
        peak = std::max(peak, *arg + (i == 0 ? 0U : 1U));
      }
      return std::min(4U, peak);
    }
    if (e.args.size() == 1 &&
        (e.callee == "int" || e.callee == "frac" || e.callee == "pow10" || e.callee == "sqr" ||
         e.callee == "abs" || e.callee == "sign" || e.callee == "inv"))
      return pure_numeric_stack_peak(e.args[0]);
    if (e.callee == "bit_mask" && e.args.size() == 1 && e.args[0].kind == "identifier")
      return pure_numeric_stack_peak(bit_mask_expression(e.args[0]));
    if (e.callee != "pow" || e.args.size() != 2)
      return std::nullopt;
    // F x^y takes the base in X and the exponent in Y.
    first = &e.args[1];
    second = &e.args[0];
  } else
    return std::nullopt;
  const auto a = pure_numeric_stack_peak(*first), b = pure_numeric_stack_peak(*second);
  if (!a || !b)
    return std::nullopt;
  const unsigned pending = e.op == "%" ? 2U : 1U;
  return std::max(*a, std::min(4U, pending + *b));
}

namespace {

// A register cannot preserve an extended order. If a repeatable, ordinary
// right operand would otherwise force the left operand out of the stack,
// materialize the right first. Do not commute calls, draws or input effects.
bool materialize_bound_first(const Expression& left, const Expression& right,
                             const LoweringContext& context, bool extremum = false) {
  // A constant bound (including a unary minus) promises the stack-carried
  // input planner that the first operand consumes the current X first.
  return right.kind != "identifier" && !numeric_value_of_expression(right, context.constants) &&
         (extremum ? needs_extremum_guard(left, context) : needs_part_guard(left, context)) &&
         !needs_extremum_guard(right, context) &&
         expression_effects(left).reorderable() && expression_effects(right).reorderable();
}

bool lower_remainder(ExpressionEmitApi& api, LoweringContext& context,
                     const Expression& left, const Expression& right) {
  const auto divisor = numeric_value_of_expression(right, context.constants);
  if (divisor == 0.0) {
    context.diagnostics.push_back(Diagnostic{.severity = DiagnosticSeverity::Error,
                                             .code = "remainder-by-zero",
                                             .message = "The divisor of % must be nonzero"});
    return false;
  }
  std::string saved_divisor;
  if (!divisor && materialize_bound_first(left, right, context)) {
    saved_divisor = api.emitter.fresh_label("remainder_divisor");
    if (!api.ensure_hidden_register(saved_divisor) || !api.lower_expression_to_x(right))
      return false;
    api.emit_store(saved_divisor, "preserve divisor before extended-order dividend");
  }
  if (!api.lower_expression_to_x(left))
    return false;
  if (divisor && std::abs(*divisor) > 1) {
    const auto range = dividend_bounds(left, context);
    if (range && static_cast<double>(std::max(std::abs(range->first), std::abs(range->second))) <
                     std::abs(*divisor))
      return true;
    if (small_roll_remainder(left, divisor, context)) {
      emit_small_roll_remainder(api.emitter, static_cast<int>(*divisor));
      context.current_x_memory_aliases.clear();
      context.current_y_variable.reset();
      return true;
    }
  }
  const bool scale = fractional_remainder_safe(left, divisor, &context);
  if (scale)
    context.optimizations.push_back(OptimizationReport{
        .name = "remainder-fraction-lowering",
        .detail = "Used the exact fractional quotient for a remainder."});
  const bool protect_random = random_operand(context, left) || random_operand(context, right);
  const bool guard = needs_quotient_guard(left, divisor, context);
  // A guarded quotient needs X/Y/Z plus one slot for the divisor.
  // Keep the dividend in Z only if both stages leave room for it.
  const auto lower_right = [&] {
    if (saved_divisor.empty())
      return api.lower_expression_to_x(right);
    api.emit_recall(saved_divisor);
    return true;
  };
  // A literal or a stable register can be loaded again after the guard.
  // Leave the dividend on the stack: a register spill can erase its order.
  const bool reloadable = !saved_divisor.empty() || right.kind == "number" ||
      (right.kind == "identifier" && context.register_index_by_name.contains(right.name) &&
       !context.stack_only_state_fields.contains(right.name) &&
       !context.deferred_values.contains(right.name));
  if ((!scale && guard && !reloadable) ||
      (!divisor && saved_divisor.empty() && (pure_numeric_stack_peak(right).value_or(4U) > 2U ||
                    BuiltinStackEffects(&context).clobbers_pending_operands(right, 1)))) {
    const std::string temporary = api.emitter.fresh_label("operand_stack");
    if (!api.ensure_hidden_register(temporary))
      return false;
    api.emit_store(temporary, "preserve dividend");
    if (!emit_remainder(api.emitter, divisor, scale, protect_random, lower_right,
                        [&] { api.emit_recall(temporary); }, guard))
      return false;
  } else if (!emit_remainder(api.emitter, divisor, scale, protect_random, lower_right, {}, guard)) {
    return false;
  }
  context.current_x_memory_aliases.clear();
  context.current_y_variable.reset();
  return true;
}

std::optional<int> roll_modulus(const Expression& e, const LoweringContext& context) {
  if (e.kind == "binary" && e.op == "%") {
    const auto n = numeric_value_of_expression(*e.right, context.constants);
    if (small_roll_remainder(*e.left, n, context))
      return static_cast<int>(*n);
  }
  return std::nullopt;
}

// Normalizing through abs/sign here would spoil the next draw just as a
// second frac would. Parity is already a digit, so invert it with 1 - X.
bool lower_roll_test(ExpressionEmitApi& api, LoweringContext& context,
                     const Expression& test, int modulus, bool equal) {
  if (!api.lower_expression_to_x(test))
    return false;
  auto& emitter = api.emitter;
  if (modulus == 2) {
    if (equal) {
      emitter.emit_number("1");
      emitter.emit_op(0x14, "X↔Y", "invert parity");
      emitter.emit_op(0x11, "-", "even roll");
    }
  } else {
    const auto done = emitter.fresh_label("roll_test_done");
    if (equal) {
      const auto miss = emitter.fresh_label("roll_test_miss");
      emitter.emit_jump(0x5e, "F x=0", miss, "nonzero remainder");
      emitter.emit_number("1");
      emitter.emit_op(0x10, "+", "zero remainder");
      emitter.emit_jump(0x51, "БП", done, "done");
      emitter.emit_label(miss, {.hidden = true});
      emitter.emit_op(0x0d, "Cx", "nonzero remainder");
    } else {
      emitter.emit_jump(0x57, "F x!=0", done, "zero remainder");
      emitter.emit_op(0x0d, "Cx", "nonzero remainder");
      emitter.emit_number("1");
    }
    emitter.emit_label(done, {.hidden = true});
  }
  emitter.current_x_variable.reset();
  emitter.current_x_aliases.clear();
  emitter.current_x_expression.reset();
  emitter.current_x_known_zero = false;
  context.current_x_memory_aliases.clear();
  context.current_y_variable.reset();
  return true;
}

std::string trim_ascii(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0)
    value.erase(value.begin());
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0)
    value.pop_back();
  return value;
}

std::string lower_ascii(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return value;
}

bool is_pure_expression(const Expression& expression) {
  if (expression.kind == "number" || expression.kind == "string" || expression.kind == "identifier")
    return true;
  if (expression.kind == "indexed")
    return expression.index == nullptr || is_pure_expression(*expression.index);
  if (expression.kind == "call" && expression.callee == "pow" && expression.args.size() == 2)
    return is_pure_expression(expression.args[0]) && is_pure_expression(expression.args[1]);
  if (expression.kind == "unary")
    return expression.expr != nullptr && is_pure_expression(*expression.expr);
  if (expression.kind == "binary")
    return expression.left != nullptr && expression.right != nullptr &&
           is_pure_expression(*expression.left) && is_pure_expression(*expression.right);
  return false;
}

bool expression_is_deterministic(const Expression& expression) {
  return expression_effects(expression).repeatable();
}

bool expression_is_reorder_safe(const Expression& expression) {
  return expression_effects(expression).reorderable();
}

bool expression_equals(const Expression& left, const Expression& right) {
  return expression_to_json(left) == expression_to_json(right);
}

bool is_numeric_value(const LoweringContext& context, const Expression& expression,
                      double expected) {
  const std::optional<double> value = numeric_value_of_expression(expression, context.constants);
  return value.has_value() && *value == expected;
}

bool is_decimal_width_term(const Expression& expression, const Expression& value) {
  if (expression.kind != "call" || lower_ascii(expression.callee) != "int" ||
      expression.args.size() != 1U) {
    return false;
  }
  const Expression& logarithm = expression.args.front();
  return logarithm.kind == "call" && lower_ascii(logarithm.callee) == "lg" &&
         logarithm.args.size() == 1U && expression_equals(logarithm.args.front(), value);
}

bool is_decimal_width_index(const LoweringContext& context, const Expression& value,
                            const Expression& index) {
  if (index.kind != "binary" || index.op != "+" || index.left == nullptr ||
      index.right == nullptr) {
    return false;
  }
  return (is_decimal_width_term(*index.left, value) &&
          is_numeric_value(context, *index.right, 1.0)) ||
         (is_numeric_value(context, *index.left, 1.0) &&
          is_decimal_width_term(*index.right, value));
}

bool digit_indexes_are_equivalent(const LoweringContext& context, const Expression& value,
                                  const Expression& left, const Expression& right) {
  return expression_equals(left, right) ||
         (is_decimal_width_index(context, value, left) &&
          is_decimal_width_index(context, value, right));
}

bool is_matching_digit_read(const LoweringContext& context, const Expression& expression,
                            const Expression& value, const Expression& index) {
  return expression.kind == "call" && lower_ascii(expression.callee) == "digit_at" &&
         expression.args.size() == 2U && expression_equals(expression.args.at(0), value) &&
         digit_indexes_are_equivalent(context, value, expression.args.at(1), index);
}

void inspect_digit_reads(const LoweringContext& context, const Expression& expression,
                         const Expression& value, const Expression& index,
                         std::size_t& total_reads, std::size_t& matching_reads,
                         const Expression*& matching_read) {
  if (expression.kind == "call" && lower_ascii(expression.callee) == "digit_at") {
    ++total_reads;
    if (is_matching_digit_read(context, expression, value, index)) {
      ++matching_reads;
      matching_read = &expression;
    }
  }
  if (expression.index != nullptr) {
    inspect_digit_reads(context, *expression.index, value, index, total_reads, matching_reads,
                        matching_read);
  }
  if (expression.expr != nullptr) {
    inspect_digit_reads(context, *expression.expr, value, index, total_reads, matching_reads,
                        matching_read);
  }
  if (expression.left != nullptr) {
    inspect_digit_reads(context, *expression.left, value, index, total_reads, matching_reads,
                        matching_read);
  }
  if (expression.right != nullptr) {
    inspect_digit_reads(context, *expression.right, value, index, total_reads, matching_reads,
                        matching_read);
  }
  for (const Expression& arg : expression.args) {
    inspect_digit_reads(context, arg, value, index, total_reads, matching_reads, matching_read);
  }
}

Expression replace_matching_digit_read(const LoweringContext& context,
                                       const Expression& expression,
                                       const Expression& value, const Expression& index,
                                       const std::string& replacement) {
  if (is_matching_digit_read(context, expression, value, index)) {
    Expression result;
    result.kind = "identifier";
    result.name = replacement;
    return result;
  }

  Expression result = expression;
  if (expression.index != nullptr) {
    result.index = std::make_shared<Expression>(replace_matching_digit_read(
        context, *expression.index, value, index, replacement));
  }
  if (expression.expr != nullptr) {
    result.expr = std::make_shared<Expression>(replace_matching_digit_read(
        context, *expression.expr, value, index, replacement));
  }
  if (expression.left != nullptr) {
    result.left = std::make_shared<Expression>(replace_matching_digit_read(
        context, *expression.left, value, index, replacement));
  }
  if (expression.right != nullptr) {
    result.right = std::make_shared<Expression>(replace_matching_digit_read(
        context, *expression.right, value, index, replacement));
  }
  for (std::size_t arg = 0; arg < expression.args.size(); ++arg) {
    result.args.at(arg) = replace_matching_digit_read(
        context, expression.args.at(arg), value, index, replacement);
  }
  return result;
}

struct PackedDigitRmwMatch {
  Expression value;
  Expression index;
  Expression replacement;
  Expression digit_read;
};

std::optional<PackedDigitRmwMatch> match_leading_packed_digit_rmw(
    const LoweringContext& context, const Expression& expression) {
  if (expression.kind != "call" || lower_ascii(expression.callee) != "digit_set" ||
      expression.args.size() != 3U) {
    return std::nullopt;
  }

  const Expression& value = expression.args.at(0);
  const Expression& index = expression.args.at(1);
  const Expression& replacement = expression.args.at(2);
  if (value.kind != "identifier" || context.constants.contains(value.name) ||
      (context.program != nullptr && !context.registers.contains(value.name)) ||
      context.stack_only_state_fields.contains(value.name) ||
      !is_decimal_width_index(context, value, index) ||
      !expression_is_reorder_safe(value) || !expression_is_reorder_safe(index) ||
      !expression_is_reorder_safe(replacement)) {
    return std::nullopt;
  }

  std::size_t total_reads = 0;
  std::size_t matching_reads = 0;
  const Expression* digit_read = nullptr;
  inspect_digit_reads(context, replacement, value, index, total_reads, matching_reads,
                      digit_read);
  if (total_reads != 1U || matching_reads != 1U || digit_read == nullptr)
    return std::nullopt;

  return PackedDigitRmwMatch{
      .value = value,
      .index = index,
      .replacement = replacement,
      .digit_read = *digit_read,
  };
}

void emit_leading_digit_x2_splice(ExpressionEmitApi& api, const std::string& purpose) {
  api.emitter.emit_op(0x14, "<->", purpose + " swap");
  api.emitter.emit_op(0x25, "F reverse", purpose + " expose");
  api.emitter.emit_op(0x0c, "ВП", purpose + " splice");
}

std::optional<bool> lower_leading_packed_digit_rmw_to_x(ExpressionEmitApi& api,
                                                        LoweringContext& context,
                                                        const Expression& expression) {
  const std::optional<PackedDigitRmwMatch> match =
      match_leading_packed_digit_rmw(context, expression);
  if (!match.has_value())
    return std::nullopt;

  // A physical register recall establishes value in X2.  Splicing its leading
  // digit into 1 extracts that digit as an ordinary one-digit number.  The
  // source lg(value) establishes the same strictly-positive domain required by
  // this X2 operation.
  api.emit_recall(match->value.name);
  api.emit_number_or_preload("1", "packed leading digit extraction anchor", std::nullopt,
                             std::nullopt);
  emit_leading_digit_x2_splice(api, "packed leading digit extraction");
  context.current_y_variable.reset();

  const std::string current_digit = api.emitter.fresh_label("packed_digit_rmw_x");
  api.emitter.current_x_variable = current_digit;
  api.emitter.current_x_aliases = {current_digit};
  api.emitter.current_x_expression = std::make_shared<Expression>(match->digit_read);
  api.emitter.current_x_known_zero = false;

  const Expression replacement = replace_matching_digit_read(
      context, match->replacement, match->value, match->index, current_digit);
  if (!api.lower_expression_to_x(replacement))
    return false;
  api.emit_recall(match->value.name);
  emit_leading_digit_x2_splice(api, "packed leading digit update");
  context.current_y_variable.reset();

  api.emitter.current_x_variable.reset();
  api.emitter.current_x_aliases.clear();
  api.emitter.current_x_expression = std::make_shared<Expression>(expression);
  api.emitter.current_x_known_zero = false;
  context.optimizations.push_back(OptimizationReport{
      .name = "packed-digit-rmw-fusion",
      .detail = "Fused one pure digit_at()/digit_set() read-modify-write operation.",
  });
  context.optimizations.push_back(OptimizationReport{
      .name = "leading-digit-x2-lowering",
      .detail = "Lowered a proved leading-digit update through two X2 splices.",
  });
  return true;
}

bool current_x_holds_name(ExpressionEmitApi& api, const std::string& name) {
  return api.emitter.current_x_variable == name || api.emitter.current_x_aliases.contains(name);
}

bool is_simple_stack_load(const Expression& expression) {
  return expression.kind == "identifier" || expression.kind == "number";
}

const std::map<std::string, std::pair<int, std::string>>& current_x_unary_opcodes() {
  static const std::map<std::string, std::pair<int, std::string>> opcodes = {
      {"abs", {0x31, "К |x|"}},         {"sign", {0x32, "К ЗН"}},
      {"int", {0x34, "К [x]"}},         {"frac", {0x35, "К {x}"}},
      {"sqr", {0x22, "F x^2"}},         {"inv", {0x23, "F 1/x"}},
      {"sqrt", {0x21, "F sqrt"}},       {"lg", {0x17, "F lg"}},
      {"ln", {0x18, "F ln"}},           {"sin", {0x1c, "F sin"}},
      {"cos", {0x1d, "F cos"}},         {"tg", {0x1e, "F tg"}},
      {"asin", {0x19, "F sin^-1"}},     {"acos", {0x1a, "F cos^-1"}},
      {"atg", {0x1b, "F tg^-1"}},       {"exp", {0x16, "F e^x"}},
      {"pow10", {0x15, "F 10^x"}},      {"bit_not", {0x3a, "К ИНВ"}},
      {"to_min", {0x26, "К °->′"}},     {"to_sec", {0x2a, "К °->′\""}},
      {"from_sec", {0x30, "К °<-′\""}}, {"from_min", {0x33, "К °<-′"}},
  };
  return opcodes;
}

const std::map<std::string, std::pair<int, std::string>>& calculator_binary_opcodes() {
  static const std::map<std::string, std::pair<int, std::string>> binary_opcodes = {
      {"pow", {0x24, "F x^y"}},  {"max0", {0x36, "К max"}},  {"bit_and", {0x37, "К ∧"}},
      {"bit_or", {0x38, "К ∨"}}, {"bit_xor", {0x39, "К ⊕"}},
  };
  return binary_opcodes;
}

struct CurrentXUnaryStep {
  int opcode = 0;
  std::string display;
  const Expression* operand = nullptr;
};

struct CurrentXYBinaryReplacement {
  std::string op;
  int opcode = 0;
  bool left_is_current_x = false;
  std::vector<CurrentXUnaryStep> current_x_steps;
  std::vector<CurrentXUnaryStep> current_y_steps;
  std::vector<CurrentXUnaryStep> result_steps;
};

struct PeeledCurrentXUnaryChain {
  const Expression* terminal = nullptr;
  std::vector<CurrentXUnaryStep> steps;
};

std::optional<PeeledCurrentXUnaryChain> peel_current_x_unary_chain(
    const Expression& expression) {
  const Expression* cursor = &expression;
  std::vector<CurrentXUnaryStep> steps;
  while (true) {
    if (cursor->kind == "unary" && cursor->op == "-" && cursor->expr != nullptr) {
      steps.push_back(CurrentXUnaryStep{.opcode = 0x0b, .display = "/-/"});
      cursor = cursor->expr.get();
      continue;
    }
    if (cursor->kind != "call" || cursor->args.size() != 1U)
      break;
    const auto opcode = current_x_unary_opcodes().find(lower_ascii(cursor->callee));
    if (opcode == current_x_unary_opcodes().end())
      break;
    steps.push_back(CurrentXUnaryStep{.opcode = opcode->second.first,
                                      .display = opcode->second.second,
                                      .operand = &cursor->args.front()});
    cursor = &cursor->args.front();
  }
  std::reverse(steps.begin(), steps.end());
  return PeeledCurrentXUnaryChain{.terminal = cursor, .steps = std::move(steps)};
}

std::optional<CurrentXYBinaryReplacement> match_current_xy_binary_replacement(
    const Expression& expression, const std::string& current_x_name,
    const std::string& current_y_name) {
  const std::optional<PeeledCurrentXUnaryChain> result =
      peel_current_x_unary_chain(expression);
  if (!result.has_value() || result->terminal == nullptr ||
      result->terminal->kind != "binary" || result->terminal->left == nullptr ||
      result->terminal->right == nullptr) {
    return std::nullopt;
  }

  static const std::map<std::string, int> binary_opcodes = {
      {"+", 0x10}, {"-", 0x11}, {"*", 0x12}, {"/", 0x13},
  };
  const auto opcode = binary_opcodes.find(result->terminal->op);
  if (opcode == binary_opcodes.end())
    return std::nullopt;

  const std::optional<PeeledCurrentXUnaryChain> left =
      peel_current_x_unary_chain(*result->terminal->left);
  const std::optional<PeeledCurrentXUnaryChain> right =
      peel_current_x_unary_chain(*result->terminal->right);
  if (!left.has_value() || !right.has_value() || left->terminal == nullptr ||
      right->terminal == nullptr || left->terminal->kind != "identifier" ||
      right->terminal->kind != "identifier") {
    return std::nullopt;
  }

  const bool left_is_x = left->terminal->name == current_x_name;
  const bool left_is_y = left->terminal->name == current_y_name;
  const bool right_is_x = right->terminal->name == current_x_name;
  const bool right_is_y = right->terminal->name == current_y_name;
  if (!((left_is_x && right_is_y) || (left_is_y && right_is_x)))
    return std::nullopt;

  return CurrentXYBinaryReplacement{
      .op = result->terminal->op,
      .opcode = opcode->second,
      .left_is_current_x = left_is_x,
      .current_x_steps = left_is_x ? left->steps : right->steps,
      .current_y_steps = left_is_y ? left->steps : right->steps,
      .result_steps = result->steps,
  };
}

void emit_current_x_unary_steps(LoweringContext& context,
                                const std::vector<CurrentXUnaryStep>& steps,
                                const std::string& purpose) {
  for (const CurrentXUnaryStep& step : steps) {
    if (step.operand)
      emit_unary_transform(context, *step.operand, step.opcode, step.display, purpose);
    else
      context.emitter.emit_op(step.opcode, step.display, purpose);
  }
}

// A digit after В↑ overwrites X instead of lifting it. If memory is
// current, a recall costs the same cell and leaves numeric entry closed.
// Stack-only parameters need a second lift only before a numeric literal.
void preserve_dependent_operand(ExpressionEmitApi& api, LoweringContext& context,
                                const std::string& name) {
  auto& emitter = api.emitter;
  if (context.current_x_memory_aliases.contains(name) &&
      !context.stack_only_state_fields.contains(name) && !context.deferred_values.contains(name)) {
    emitter.current_x_variable.reset();
    emitter.current_x_aliases.clear();
    // The value is already in its own stack slot. The dependent
    // expression will recall it when needed, even inside a later child.
    emitter.current_x_expression.reset();
    return;
  } else {
    emitter.emit_op(0x0e, "В↑", "preserve current-X operand");
    emitter.machine_entry_open = true;
    emitter.current_x_variable = name;
    emitter.current_x_aliases = {name};
  }
  emitter.items.back().roles.push_back("preserve-dependent-current-x");
}

// A binary call needs the old X as its first operand. A compound right
// operand can reuse X just like a unary chain, e.g. max(a, a - 1).
bool lower_binary_operand_above_x(ExpressionEmitApi& api, LoweringContext& context,
                                  const Expression& expression) {
  // A repeated anonymous expression (including a bank recall) must
  // produce a new stack value, even if it matches all of X.
  api.emitter.current_x_expression.reset();
  api.emitter.current_x_known_zero = false;
  const auto chain = peel_current_x_unary_chain(expression);
  if (chain && chain->terminal && chain->terminal->kind == "identifier" &&
      current_x_holds_name(api, chain->terminal->name)) {
    api.emitter.emit_op(0x0e, "В↑", "preserve shared binary operand");
    context.current_y_variable.reset();
    emit_current_x_unary_steps(context, chain->steps, "shared binary operand transform");
    return true;
  }

  // Saving the first operand in a temporary changes its primary name.
  // Find the actual dependency before a recall resets the alias set.
  auto dependency = api.emitter.current_x_variable;
  if (!dependency || !api.expression_contains_identifier(expression, *dependency)) {
    const auto& aliases = api.emitter.current_x_aliases;
    const auto alias = std::find_if(aliases.begin(), aliases.end(), [&](const auto& name) {
      return api.expression_contains_identifier(expression, name);
    });
    if (alias == aliases.end())
      return api.lower_expression_to_x(expression);
    dependency = *alias;
  }
  preserve_dependent_operand(api, context, *dependency);
  return api.lower_expression_to_x(expression);
}

// К ЗН and К |x| can feed a repeating value back to К СЧ. Branch on
// the difference and replace X in place, keeping the draw's Y intact.
bool lower_draw_comparison(ExpressionEmitApi& api, LoweringContext& context,
                           const Expression& roll, const Expression& bound,
                           const std::string& op, bool swapped) {
  if (!api.lower_expression_to_x(roll) || !lower_binary_operand_above_x(api, context, bound))
    return false;
  auto& emitter = api.emitter;
  emitter.emit_op(0x11, "-", "compare roll");
  const auto miss = emitter.fresh_label("draw_false");
  const auto done = emitter.fresh_label("draw_done");
  if (op == "==" || op == "!=") {
    emitter.emit_jump(op == "==" ? 0x5e : 0x57, op == "==" ? "F x=0" : "F x!=0",
                      miss, "roll equality");
  } else {
    const bool positive = (op.front() == '>') != swapped;
    const bool strict = op.size() == 1;
    if (positive && strict)
      emitter.emit_jump(0x57, "F x!=0", done, "roll equals threshold");
    if (!positive && !strict)
      emitter.emit_op(0x0b, "/-/", "reverse threshold");
    emitter.emit_jump(positive || !strict ? 0x59 : 0x5c,
                      positive || !strict ? "F x>=0" : "F x<0", miss, "roll threshold");
  }
  emitter.emit_op(0x0d, "Cx", "replace difference");
  emitter.emit_number("1");
  emitter.emit_jump(0x51, "БП", done, "true");
  emitter.emit_label(miss, {.hidden = true});
  emitter.emit_op(0x0d, "Cx", "false");
  emitter.emit_label(done, {.hidden = true});
  emitter.current_x_variable.reset();
  emitter.current_x_aliases.clear();
  emitter.current_x_expression.reset();
  emitter.current_x_known_zero = false;
  context.current_x_memory_aliases.clear();
  context.current_y_variable.reset();
  return true;
}

std::optional<bool> lower_full_stack_binary(ExpressionEmitApi& api, LoweringContext& context,
                                            const Expression& first, const Expression& second,
                                            int opcode, const std::string& display) {
  // A direct bitwise operand leaves its first argument in Y. Evaluate it
  // before a reloadable left operand, or preserve the latter in a register.
  const bool clobbers = BuiltinStackEffects(&context).clobbers_pending_operands(second);
  if (!clobbers && (pure_numeric_stack_peak(second).value_or(0) < 4U ||
                    numeric_value_of_expression(second, context.constants).has_value()))
    return std::nullopt;
  // К max leaves its first operand in Y. A pure min/max can run first,
  // just like an expression that uses all four stack levels. A numeric
  // literal can also be loaded after a draw or call without spilling it.
  if (clobbers && first.kind != "number" && !expression_is_reorder_safe(second))
    return lower_isolated_binary(api, context, first, second, opcode, display);
  // Do not defer a stack-only parameter or a computation. The existing
  // isolated ABI saves it before the right operand can destroy it.
  const bool reloadable = first.kind == "number" ||
                          (first.kind == "identifier" &&
                           ((context.constants.contains(first.name) &&
                             numeric_value_of_expression(first, context.constants).has_value()) ||
                            (context.registers.contains(first.name) &&
                             !context.stack_only_state_fields.contains(first.name) &&
                             (!current_x_holds_name(api, first.name) ||
                              context.current_x_memory_aliases.contains(first.name)))));
  if (!reloadable)
    return lower_isolated_binary(api, context, first, second, opcode, display);
  if (!api.lower_expression_to_x(second) || !lower_binary_operand_above_x(api, context, first))
    return false;
  if (opcode != 0x10 && opcode != 0x12 && opcode != 0x37 && opcode != 0x38 && opcode != 0x39)
    api.emitter.emit_op(0x14, "<->", "restore operands after full-stack expression");
  api.emitter.emit_op(opcode, display, "expression " + display);
  api.emitter.current_x_variable.reset();
  api.emitter.current_x_aliases.clear();
  api.emitter.current_x_expression.reset();
  api.emitter.current_x_known_zero = false;
  context.current_x_memory_aliases.clear();
  context.current_y_variable.reset();
  context.optimizations.push_back(OptimizationReport{
      .name = "full-stack-late-operand",
      .detail = "Loaded a scalar after a pure expression that overwrites pending operands."});
  return true;
}

std::optional<bool> lower_current_xy_leading_packed_digit_rmw_to_x_impl(
    ExpressionEmitApi& api, LoweringContext& context, const Expression& expression,
    const std::string& current_y_name) {
  const std::optional<PackedDigitRmwMatch> packed =
      match_leading_packed_digit_rmw(context, expression);
  if (!packed.has_value() || packed->value.kind != "identifier" ||
      !current_x_holds_name(api, packed->value.name) ||
      !context.current_x_memory_aliases.contains(packed->value.name) ||
      context.current_y_variable != current_y_name) {
    return std::nullopt;
  }

  const std::string current_digit = api.emitter.fresh_label("packed_digit_rmw_xy_x");
  const Expression replacement = replace_matching_digit_read(
      context, packed->replacement, packed->value, packed->index, current_digit);
  const std::optional<CurrentXYBinaryReplacement> replacement_match =
      match_current_xy_binary_replacement(replacement, current_digit, current_y_name);
  if (!replacement_match.has_value())
    return std::nullopt;

  // X2 is synchronized by the proved store/recall represented by
  // current_x_memory_aliases.  The leading-digit splice consumes current X but
  // leaves the caller's deferred operand in Y.
  api.emit_number_or_preload("1", "packed leading digit extraction anchor", std::nullopt,
                             std::nullopt);
  emit_leading_digit_x2_splice(api, "packed leading digit extraction");
  api.emitter.current_x_variable = current_digit;
  api.emitter.current_x_aliases = {current_digit};
  api.emitter.current_x_expression = std::make_shared<Expression>(packed->digit_read);
  api.emitter.current_x_known_zero = false;
  context.current_x_memory_aliases.clear();
  context.current_y_variable = current_y_name;

  emit_current_x_unary_steps(context, replacement_match->current_x_steps,
                             "stack-SSA packed digit operand");
  api.emitter.emit_op(0x14, "<->", "stack-SSA expose deferred packed digit operand");
  emit_current_x_unary_steps(context, replacement_match->current_y_steps,
                             "stack-SSA deferred packed digit operand");
  if (!replacement_match->left_is_current_x &&
      (replacement_match->op == "-" || replacement_match->op == "/")) {
    api.emitter.emit_op(0x14, "<->", "stack-SSA packed digit operand order");
  }
  api.emitter.emit_op(replacement_match->opcode, replacement_match->op,
                      "stack-SSA packed digit expression");
  emit_current_x_unary_steps(context, replacement_match->result_steps,
                             "stack-SSA packed digit result");
  context.current_y_variable.reset();

  api.emitter.current_x_variable.reset();
  api.emitter.current_x_aliases.clear();
  api.emitter.current_x_expression.reset();
  api.emit_recall(packed->value.name);
  emit_leading_digit_x2_splice(api, "packed leading digit update");

  api.emitter.current_x_variable.reset();
  api.emitter.current_x_aliases.clear();
  api.emitter.current_x_expression = std::make_shared<Expression>(expression);
  api.emitter.current_x_known_zero = false;
  context.current_x_memory_aliases.clear();
  context.optimizations.push_back(OptimizationReport{
      .name = "packed-digit-rmw-fusion",
      .detail = "Fused one pure digit_at()/digit_set() read-modify-write operation.",
  });
  context.optimizations.push_back(OptimizationReport{
      .name = "leading-digit-x2-lowering",
      .detail = "Lowered a proved leading-digit update through two X2 splices.",
  });
  context.optimizations.push_back(OptimizationReport{
      .name = "current-xy-packed-digit-rmw",
      .detail = "Consumed one single-use packed-digit operand directly from Y.",
  });
  return true;
}

// Match the single-instruction powers accepted by stack_unary_transform_call
// during allocation. The other operand may live only in X, with no register.
const Expression* current_x_unary_argument(const Expression& expression, std::string& name) {
  if (expression.kind != "call")
    return nullptr;
  name = lower_ascii(expression.callee);
  if (expression.args.size() == 1U)
    return &expression.args.front();
  if (name == "pow" && expression.args.size() == 2U) {
    const auto& base = expression.args[0];
    const auto& exponent = expression.args[1];
    if (exponent.kind == "number" && numeric_value_of_expression(exponent, {}) == 2) {
      name = "sqr";
      return &base;
    }
    if (base.kind == "number" && numeric_value_of_expression(base, {}) == 10) {
      name = "pow10";
      return &exponent;
    }
  }
  return nullptr;
}

// Select before squaring. A register spill or an X1 recall of x²
// can lose its exponent for tiny x. Only a stable, ordinary scalar
// qualifies. In particular К [x] must never truncate a draw here.
const Expression* square_and_base(const Expression& square, const Expression& base,
                                  const LoweringContext& context) {
  if (base.kind != "identifier" || context.deferred_values.contains(base.name) ||
      random_operand(context, base) || runtime_integer_bounds(base, context))
    return nullptr;
  const auto same = [&](const Expression& arg) {
    return arg.kind == "identifier" && arg.name == base.name;
  };
  if (square.op == "*" && square.left && square.right && same(*square.left) && same(*square.right))
    return &base;
  if (square.kind != "call" || context.rules.contains(square.callee))
    return nullptr;
  std::string name;
  const auto* arg = current_x_unary_argument(square, name);
  return arg && name == "sqr" && same(*arg) ? &base : nullptr;
}

void emit_square_selection(MachineEmitter& emitter, bool minimum) {
  // For 0 <= x < 1 the square is the minimum. Otherwise it is the
  // maximum. Testing the integer part also distinguishes .99999999
  // from 1 without rounding the difference. Only X and Y are used.
  const auto large = emitter.fresh_label("square_large");
  const auto outside = emitter.fresh_label("square_outside");
  const auto done = emitter.fresh_label("square_done");
  const auto restore = [&] {
    emitter.emit_op(0x0d, "Cx", "discard integer part");
    emitter.emit_op(0x10, "+", "restore square base");
  };
  emitter.emit_jump(0x59, "F x>=0", outside, "negative base");
  emitter.emit_op(0x0e, "В↑", "preserve square base");
  emitter.items.back().roles.push_back("preserve-dependent-current-x");
  emitter.emit_op(0x34, "К [x]", "test positive base below one");
  emitter.emit_jump(0x5e, "F x=0", large, "base at least one");
  restore();
  if (minimum)
    emitter.emit_op(0x22, "F x^2", "smaller square");
  emitter.emit_jump(0x51, "БП", done, "selected unit-interval value");
  emitter.emit_label(large, {.hidden = true});
  restore();
  emitter.emit_label(outside, {.hidden = true});
  if (!minimum)
    emitter.emit_op(0x22, "F x^2", "larger square");
  emitter.emit_label(done, {.hidden = true});
}

bool scalar_stack_push(const Expression& expression) {
  if (is_simple_stack_load(expression))
    return true;
  if (expression.kind == "unary")
    return expression.op == "-" && expression.expr != nullptr &&
           scalar_stack_push(*expression.expr);
  if (expression.kind == "binary") {
    return (expression.op == "+" || expression.op == "-" || expression.op == "*" ||
            expression.op == "/") &&
           expression.left != nullptr && expression.right != nullptr &&
           scalar_stack_push(*expression.left) &&
           scalar_stack_push(*expression.right);
  }
  if (expression.kind == "call") {
    const auto callee = lower_ascii(expression.callee);
    if (callee == "pi" && expression.args.empty())
      return true;
    if (const auto expanded = packed_grid_expression_macro(callee, expression.args))
      return scalar_stack_push(*expanded);
  }
  std::string name;
  const Expression* arg = current_x_unary_argument(expression, name);
  return arg && current_x_unary_opcodes().contains(name) &&
         scalar_stack_push(*arg);
}

bool expression_contains_current_x_name(ExpressionEmitApi& api, const Expression& expression) {
  if (expression.kind == "identifier")
    return current_x_holds_name(api, expression.name);
  if (expression.kind == "indexed")
    return expression.index != nullptr &&
           expression_contains_current_x_name(api, *expression.index);
  if (expression.kind == "unary")
    return expression.expr != nullptr &&
           expression_contains_current_x_name(api, *expression.expr);
  if (expression.kind == "binary")
    return expression.left != nullptr && expression.right != nullptr &&
           (expression_contains_current_x_name(api, *expression.left) ||
            expression_contains_current_x_name(api, *expression.right));
  if (expression.kind == "call") {
    return std::any_of(expression.args.begin(), expression.args.end(), [&](const Expression& arg) {
      return expression_contains_current_x_name(api, arg);
    });
  }
  return false;
}

bool lower_current_x_preserving_operand_to_x(ExpressionEmitApi& api, LoweringContext& context,
                                             const Expression& expression) {
  if (!preserves_pending_x(expression) ||
      expression_contains_current_x_name(api, expression)) {
    return false;
  }
  if (is_simple_stack_load(expression)) {
    const auto start = api.emitter.items.size();
    if (!api.lower_expression_to_x(expression))
      return false;
    if (api.emitter.items.size() == start)
      api.emitter.emit_op(0x0e, "В↑", "duplicate forwarded operand");
    return true;
  }

  const bool previous_expression_helper = context.emitting_expression_helper;
  context.emitting_expression_helper = true;
  const bool lowered = api.lower_expression_to_x(expression);
  context.emitting_expression_helper = previous_expression_helper;
  return lowered;
}

bool compile_current_x_derivation(
    ExpressionEmitApi& api, LoweringContext& context, const Expression& expression,
    const std::map<std::string, std::pair<int, std::string>>& unary_opcodes);

bool lower_current_x_derivation_or_shared_helper(
    ExpressionEmitApi& api, LoweringContext& context, const Expression& expression,
    const std::map<std::string, std::pair<int, std::string>>& unary_opcodes) {
  if (compile_current_x_derivation(api, context, expression, unary_opcodes))
    return true;
  if (context.emitting_expression_helper ||
      !api.emitter.current_x_variable.has_value()) {
    return false;
  }
  const std::string key = expression_to_json(expression);
  const auto entry = context.expression_helper_stack_entries.find(key);
  if (entry == context.expression_helper_stack_entries.end() ||
      entry->second.temps.size() != 1U ||
      !current_x_holds_name(api, entry->second.temps.front())) {
    return false;
  }
  return api.lower_expression_to_x(expression);
}

bool lower_cached_expression_operand(ExpressionEmitApi& api, LoweringContext& context,
                                      const Expression& left, const Expression& right,
                                      int opcode, const std::string& mnemonic,
                                      bool commutative) {
  if (!context.cached_expression_operand_forwarding || !api.x_holds_expression)
    return false;
  const bool left_cached = api.x_holds_expression(left);
  const bool right_cached = api.x_holds_expression(right);
  if (left_cached == right_cached)
    return false;
  const Expression& cached = left_cached ? left : right;
  const Expression& other = left_cached ? right : left;
  // Existing named-value scheduling handles identifiers and dependent uses.
  // A fresh scalar load occupies exactly one slot above an anonymous value.
  if (cached.kind == "identifier" || !is_simple_stack_load(other) ||
      (other.kind == "identifier" &&
       (current_x_holds_name(api, other.name) || context.deferred_values.contains(other.name) ||
        context.stack_only_state_fields.contains(other.name))))
    return false;
  if (!api.lower_expression_to_x(other))
    return false;
  if (!left_cached && !commutative)
    api.emitter.emit_op(0x14, "<->", "cached expression operand order");
  api.emitter.emit_op(opcode, mnemonic, "cached expression operand " + mnemonic);
  api.emitter.current_x_variable.reset();
  api.emitter.current_x_expression.reset();
  api.emitter.current_x_aliases.clear();
  api.emitter.current_x_known_zero = false;
  context.current_x_memory_aliases.clear();
  context.optimizations.push_back(OptimizationReport{
      .name = "cached-expression-operand-forwarding",
      .detail = "Consumed a proved current-X expression with one fresh scalar operand, "
                "preserving arithmetic operand order without reloading the expression.",
  });
  return true;
}

bool lower_commutative_with_current_x(ExpressionEmitApi& api, LoweringContext& context,
                                      const Expression& expression, int opcode) {
  if (!api.emitter.current_x_variable.has_value() || expression.left == nullptr ||
      expression.right == nullptr) {
    return false;
  }

  const auto& unary_opcodes = current_x_unary_opcodes();
  if (preserves_pending_x(*expression.right) &&
      !expression_contains_current_x_name(api, *expression.right) &&
      lower_current_x_derivation_or_shared_helper(
          api, context, *expression.left, unary_opcodes)) {
    if (!lower_current_x_preserving_operand_to_x(api, context, *expression.right))
      return false;
    api.emitter.emit_op(opcode, expression.op, "expr " + expression.op);
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    context.optimizations.push_back(OptimizationReport{
        .name = "stack-current-x-scheduling",
        .detail = "Reused current X for commutative " + expression.op + ".",
    });
    return true;
  }

  if (preserves_pending_x(*expression.left) &&
      !expression_contains_current_x_name(api, *expression.left) &&
      lower_current_x_derivation_or_shared_helper(
          api, context, *expression.right, unary_opcodes)) {
    if (!lower_current_x_preserving_operand_to_x(api, context, *expression.left))
      return false;
    api.emitter.emit_op(opcode, expression.op, "expr " + expression.op);
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    context.optimizations.push_back(OptimizationReport{
        .name = "stack-current-x-scheduling",
        .detail = "Reused current X for commutative " + expression.op + ".",
    });
    return true;
  }

  return false;
}

bool lower_noncommutative_with_current_x(ExpressionEmitApi& api, LoweringContext& context,
                                         const Expression& expression, int opcode) {
  if (!api.emitter.current_x_variable.has_value() || expression.left == nullptr ||
      expression.right == nullptr || (expression.op != "-" && expression.op != "/")) {
    return false;
  }

  const auto& unary_opcodes = current_x_unary_opcodes();
  if (preserves_pending_x(*expression.right) &&
      !expression_contains_current_x_name(api, *expression.right) &&
      compile_current_x_derivation(api, context, *expression.left, unary_opcodes)) {
    if (!lower_current_x_preserving_operand_to_x(api, context, *expression.right))
      return false;
    api.emitter.emit_op(opcode, expression.op, "expr " + expression.op);
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    context.optimizations.push_back(OptimizationReport{
        .name = "stack-current-x-scheduling",
        .detail = "Reused current X as the left operand for " + expression.op + ".",
    });
    return true;
  }

  if (preserves_pending_x(*expression.left) &&
      !expression_contains_current_x_name(api, *expression.left) &&
      compile_current_x_derivation(api, context, *expression.right, unary_opcodes)) {
    if (!lower_current_x_preserving_operand_to_x(api, context, *expression.left))
      return false;
    api.emitter.emit_op(0x14, "<->", "current-X operand order");
    api.emitter.emit_op(opcode, expression.op, "expr " + expression.op);
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    context.optimizations.push_back(OptimizationReport{
        .name = "stack-current-x-scheduling",
        .detail = "Reused current X as the right operand for " + expression.op + ".",
    });
    return true;
  }

  return false;
}

bool compile_current_x_derivation(
    ExpressionEmitApi& api, LoweringContext& context, const Expression& expression,
    const std::map<std::string, std::pair<int, std::string>>& unary_opcodes) {
  if (expression.kind == "identifier")
    return current_x_holds_name(api, expression.name);

  if (expression.kind == "unary" && expression.op == "-" && expression.expr != nullptr) {
    if (!compile_current_x_derivation(api, context, *expression.expr, unary_opcodes))
      return false;
    api.emitter.emit_op(0x0b, "/-/", "current-X unary minus");
    return true;
  }

  std::string fn;
  const Expression* arg = current_x_unary_argument(expression, fn);
  if (!arg)
    return false;
  const auto opcode_it = unary_opcodes.find(fn);
  if (opcode_it == unary_opcodes.end())
    return false;
  if (!compile_current_x_derivation(api, context, *arg, unary_opcodes))
    return false;
  emit_unary_transform(context, *arg, opcode_it->second.first, opcode_it->second.second,
                       "current-X " + fn);
  if (expression.args.size() == 2U) {
    context.optimizations.push_back(OptimizationReport{
        .name = fn == "sqr" ? "pow-square-lowering" : "pow10-opcode-lowering",
        .detail = "Lowered " + expression.callee + "() through " + opcode_it->second.second + ".",
    });
  }
  return true;
}

int expression_precedence(const Expression& expression);

std::string expression_to_intent_text(const Expression& expression);

std::string wrap_expression_text(const Expression& expression, int parent_precedence) {
  const std::string text = expression_to_intent_text(expression);
  return expression_precedence(expression) < parent_precedence ? "(" + text + ")" : text;
}

int expression_precedence(const Expression& expression) {
  if (expression.kind == "unary")
    return 3;
  if (expression.kind == "binary")
    return binary_operator_precedence(expression.op);
  return 4;
}

std::string expression_to_intent_text(const Expression& expression) {
  if (expression.kind == "number")
    return expression.raw;
  if (expression.kind == "string") {
    std::string text = "\"";
    for (const char ch : expression.text) {
      if (ch == '\\' || ch == '"')
        text.push_back('\\');
      text.push_back(ch);
    }
    text.push_back('"');
    return text;
  }
  if (expression.kind == "identifier")
    return expression.name;
  if (expression.kind == "indexed") {
    const std::string member = expression.field.has_value() ? "." + *expression.field : "";
    return expression.base + "[" +
           (expression.index == nullptr ? "" : expression_to_intent_text(*expression.index)) +
           "]" + member;
  }
  if (expression.kind == "unary")
    return "-" + (expression.expr == nullptr ? "" : wrap_expression_text(*expression.expr, 3));
  if (expression.kind == "binary") {
    const auto precedence = operand_precedence(expression.op);
    return (expression.left ? wrap_expression_text(*expression.left, precedence.left) : "") +
           " " + expression.op + " " +
           (expression.right ? wrap_expression_text(*expression.right, precedence.right) : "");
  }
  if (expression.kind == "call") {
    std::string text = expression.callee + "(";
    for (std::size_t index = 0; index < expression.args.size(); ++index) {
      if (index > 0)
        text += ", ";
      text += expression_to_intent_text(expression.args.at(index));
    }
    text += ")";
    return text;
  }
  return "";
}

bool lower_binary_call_with_current_x(
    ExpressionEmitApi& api, LoweringContext& context, const Expression& expression,
    const std::pair<int, std::string>& opcode,
    const std::map<std::string, std::pair<int, std::string>>& unary_opcodes) {
  const Expression& left = expression.args.at(0);
  const Expression& right = expression.args.at(1);
  if (preserves_pending_x(right) &&
      !expression_contains_current_x_name(api, right) &&
      lower_current_x_derivation_or_shared_helper(
          api, context, left, unary_opcodes)) {
    normalize_max_operand(api.emitter, opcode.first == 0x36);
    if (!lower_current_x_preserving_operand_to_x(api, context, right))
      return false;
    // F x^y takes its base in X and its exponent in Y. When the base
    // came from the keyboard we evaluated it first to preserve the input.
    if (opcode.first == 0x24)
      api.emitter.emit_op(0x14, "<->", "place power base in X");
    normalize_max_operand(api.emitter, opcode.first == 0x36);
    api.emitter.emit_op(opcode.first, opcode.second, lower_ascii(expression.callee) + "()");
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    context.optimizations.push_back(OptimizationReport{
        .name = "stack-current-x-scheduling",
        .detail = "Reused " + expression_to_intent_text(left) +
                  " already derivable from X for " + expression.callee + "().",
    });
    return true;
  }
  if (preserves_pending_x(left) &&
      !expression_contains_current_x_name(api, left) &&
      lower_current_x_derivation_or_shared_helper(
          api, context, right, unary_opcodes)) {
    normalize_max_operand(api.emitter, opcode.first == 0x36);
    if (!lower_current_x_preserving_operand_to_x(api, context, left))
      return false;
    normalize_max_operand(api.emitter, opcode.first == 0x36);
    api.emitter.emit_op(opcode.first, opcode.second, lower_ascii(expression.callee) + "()");
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    context.optimizations.push_back(OptimizationReport{
        .name = "stack-current-x-scheduling",
        .detail = "Reused " + expression_to_intent_text(right) +
                  " already derivable from X for " + expression.callee + "().",
    });
    return true;
  }
  return false;
}

std::optional<std::string> direct_integer_indexed_source(const Expression& expression) {
  if (expression.kind != "indexed" || expression.index == nullptr)
    return std::nullopt;
  const std::optional<mkpro::core::AffineIndexIdentifierOffset> affine =
      mkpro::core::affine_index_identifier_offset(*expression.index);
  if (!affine.has_value() || !affine->integer_part)
    return std::nullopt;
  return affine->name;
}

bool lower_commutative_call_with_destructive_selector_last(
    ExpressionEmitApi& api, LoweringContext& context, const Expression& expression,
    const std::pair<int, std::string>& opcode) {
  const Expression& left = expression.args.at(0);
  const Expression& right = expression.args.at(1);
  if (!expression_is_deterministic(left) || !expression_is_deterministic(right))
    return false;

  const std::optional<std::string> left_source = direct_integer_indexed_source(left);
  if (!left_source.has_value() || !api.expression_contains_identifier(right, *left_source))
    return false;

  if (!api.lower_expression_to_x(right))
    return false;
  if (!api.lower_expression_to_x(left))
    return false;
  api.emitter.emit_op(opcode.first, opcode.second, lower_ascii(expression.callee) + "()");
  api.emitter.current_x_variable.reset();
  api.emitter.current_x_aliases.clear();
  context.optimizations.push_back(OptimizationReport{
      .name = "destructive-selector-operand-order",
      .detail = "Scheduled integer-indexed operand after the dependent operand so "
                "integer-part indirect addressing cannot destroy " +
                *left_source + " before the other operand uses it.",
  });
  return true;
}

std::optional<int> grid_norm_call_width_impl(const std::vector<Expression>& args) {
  if (args.empty() || args.size() > 2U)
    return std::nullopt;
  if (args.size() == 1U)
    return k_default_board_width;
  const Expression& width = args.at(1);
  if (width.kind != "number")
    return std::nullopt;
  const std::string raw = width.raw.empty() ? width.text : width.raw;
  char* end = nullptr;
  const double value = std::strtod(raw.c_str(), &end);
  if (end == raw.c_str() || *end != '\0' || !std::isfinite(value) || std::floor(value) != value ||
      value < 1.0 || value > 99999999.0) {
    return std::nullopt;
  }
  return static_cast<int>(value);
}

std::optional<std::size_t> packed_grid_macro_arity_impl(const std::string& name) {
  static const std::map<std::string, std::size_t> arities = {
      {"bit_mask", 1},        {"bit_has", 2},      {"bit_set", 2},       {"bit_clear", 2},
      {"bit_toggle", 2},      {"diag_left_index", 2},
      {"diag_right_index", 2}, {"cell_mask", 2},   {"cell_has", 3},      {"cell_set", 3},
      {"cell_clear", 3},      {"cell_toggle", 3},  {"cell_used", 3},     {"cell_mark", 3},
      {"digit_at", 2},        {"digit_add", 3},    {"digit_set", 3},     {"packed_add", 3},
      {"packed_digit", 2},    {"packed_score", 2},
  };
  const auto it = arities.find(name);
  return it == arities.end() ? std::nullopt : std::optional<std::size_t>{it->second};
}

Expression digit_place_expression(Expression index) {
  return pow10_expression(subtract_expression(std::move(index), number_expression("1")));
}

Expression decimal_digit_expression(Expression value, Expression index) {
  return int_expression(multiply_expression(
      frac_expression(divide_expression(std::move(value), pow10_expression(std::move(index)))),
      number_expression("10")));
}

Expression digit_set_expression(Expression value, Expression index, Expression digit) {
  Expression place = digit_place_expression(index);
  return add_expression(
      subtract_expression(value, multiply_expression(decimal_digit_expression(value, index), place)),
      multiply_expression(std::move(digit), std::move(place)));
}

std::optional<Expression> packed_grid_expression_macro_impl(const std::string& name,
    const std::vector<Expression>& args,
    std::string_view packed_score_center = {}) {
  // Size and stack estimators can ask for expansion before arity validation.
  if (const auto arity = packed_grid_macro_arity_impl(name); arity && *arity != args.size())
    return std::nullopt;
  if (is_grid_norm_name(name)) {
    const std::optional<int> width = grid_norm_call_width_impl(args);
    if (!width.has_value())
      return std::nullopt;
    return grid_norm_expression(args.at(0), *width);
  }
  if (name == "bit_mask")
    return bit_mask_expression(args.at(0));
  if (name == "bit_has")
    return bit_membership_expression(args.at(0), args.at(1));
  if (name == "bit_set")
    return call_expression("bit_or", {args.at(0), bit_mask_expression(args.at(1))});
  if (name == "bit_clear") {
    return call_expression(
        "bit_and", {args.at(0), call_expression("bit_not", {bit_mask_expression(args.at(1))})});
  }
  if (name == "bit_toggle")
    return call_expression("bit_xor", {args.at(0), bit_mask_expression(args.at(1))});
  if (name == "diag_left_index")
    return positive_grid_norm_expression(add_expression(args.at(0), args.at(1)));
  if (name == "diag_right_index") {
    return positive_grid_norm_expression(
        add_expression(subtract_expression(args.at(0), args.at(1)), number_expression("4")));
  }
  if (name == "cell_mask")
    return cell_mask_expression(args.at(0), args.at(1));
  if (name == "cell_has" || name == "cell_used") {
    return sign_expression(frac_expression(
        call_expression("bit_and", {args.at(0), cell_mask_expression(args.at(1), args.at(2))})));
  }
  if (name == "cell_set" || name == "cell_mark")
    return call_expression("bit_or", {args.at(0), cell_mask_expression(args.at(1), args.at(2))});
  if (name == "cell_clear") {
    return call_expression(
        "bit_and",
        {args.at(0), call_expression("bit_not", {cell_mask_expression(args.at(1), args.at(2))})});
  }
  if (name == "cell_toggle")
    return call_expression("bit_xor", {args.at(0), cell_mask_expression(args.at(1), args.at(2))});
  if (name == "digit_at")
    return decimal_digit_expression(args.at(0), args.at(1));
  if (name == "digit_add") {
    return add_expression(args.at(0),
                          multiply_expression(args.at(2), digit_place_expression(args.at(1))));
  }
  if (name == "packed_add")
    return add_expression(multiply_expression(args.at(2), pow10_expression(args.at(1))),
                          args.at(0));
  if (name == "digit_set")
    return digit_set_expression(args.at(0), args.at(1), args.at(2));
  if (name == "packed_digit")
    return frac_expression(divide_expression(args.at(0), pow10_expression(args.at(1))));
  if (name == "packed_score") {
    // The pair is an internal operation produced by centered_packed_score.
    // In particular a context-free estimator cannot invent its literal.
    if (args.size() != 2 || packed_score_center.empty())
      return std::nullopt;
    return call_expression(
        "sqr", {subtract_expression(
                   frac_expression(divide_expression(args.at(0), pow10_expression(args.at(1)))),
                   number_expression(std::string(packed_score_center)))});
  }
  return std::nullopt;
}

} // namespace

bool can_share_binary_operand(const LoweringContext& context, const Expression& operand,
                              std::string_view op) {
  if (!is_pure_expression(operand))
    return false;
  // F x² consumes the word directly. В↑ pushes the complete word into Y
  // but rounds X to zero for a square of 1E-50. Recompute both operands
  // unless the lifted value is known to fit the ordinary input range.
  if (op == "*" || operand.kind == "number" || operand.kind == "identifier" ||
      operand.kind == "indexed")
    return true;
  return runtime_integer_bounds(operand, context).has_value();
}

bool preserves_pending_x(const Expression& expression) {
  // Planner and emitter must agree on both the shape of the result
  // (old X in Y) and the peak stack use during its evaluation.
  return scalar_stack_push(expression) &&
         !BuiltinStackEffects().clobbers_pending_operands(expression);
}

std::optional<bool> lower_current_xy_leading_packed_digit_rmw_to_x(
    ExpressionEmitApi& api, LoweringContext& context, const Expression& expression,
    const std::string& current_y_name) {
  return lower_current_xy_leading_packed_digit_rmw_to_x_impl(
      api, context, expression, current_y_name);
}

std::optional<std::pair<int, std::string>> x_transform_unary_opcode(const std::string& name) {
  const auto& opcodes = current_x_unary_opcodes();
  const auto it = opcodes.find(lower_ascii(name));
  if (it == opcodes.end())
    return std::nullopt;
  return it->second;
}

bool setup_expression_contains_any_random(const Expression& expression) {
  if (expression.kind == "number" || expression.kind == "string" || expression.kind == "identifier")
    return false;
  if (expression.kind == "indexed")
    return expression.index != nullptr && setup_expression_contains_any_random(*expression.index);
  if (expression.kind == "unary")
    return expression.expr != nullptr && setup_expression_contains_any_random(*expression.expr);
  if (expression.kind == "binary") {
    return (expression.left != nullptr &&
            setup_expression_contains_any_random(*expression.left)) ||
           (expression.right != nullptr &&
            setup_expression_contains_any_random(*expression.right));
  }
  if (expression.kind == "call") {
    const std::string callee = lower_ascii(expression.callee);
    return callee == "random" ||
           std::any_of(expression.args.begin(), expression.args.end(),
                       setup_expression_contains_any_random);
  }
  return true;
}

bool can_stack_above_current_x(const Expression& expression) {
  return preserves_pending_x(expression);
}

bool expression_leads_with_read(const Expression& expression) {
  if (expression.kind != "call")
    return false;
  const std::string callee = lower_ascii(expression.callee);
  if (callee == "read")
    return expression.args.empty();
  return expression.args.size() == 1U && x_transform_unary_opcode(callee).has_value() &&
         expression_leads_with_read(expression.args.front());
}

std::optional<Expression> small_set_expression_macro(const std::string& name,
                                                     const std::vector<Expression>& args) {
  if (!small_set_macro_arity_ok(name, args.size()))
    return std::nullopt;
  const auto difference = [&](std::size_t i) { return subtract_expression(args[0], args[i]); };
  if (name == "near_any") {
    auto distance = abs_expression(difference(2));
    if (args.size() == 3)
      return subtract_expression(args[1], std::move(distance));
    auto nearest = unary_expression("-", std::move(distance));
    for (std::size_t i = 3; i < args.size(); ++i)
      nearest = max0_expression(std::move(nearest),
                                unary_expression("-", abs_expression(difference(i))));
    return add_expression(args[1], std::move(nearest));
  }
  auto product = difference(1);
  for (std::size_t i = 2; i < args.size(); ++i)
    product = multiply_expression(std::move(product), difference(i));
  return product;
}

std::optional<std::size_t> calculator_builtin_arity(const std::string& name) {
  if (name == "read" || name == "pi" || name == "e")
    return 0;
  if (current_x_unary_opcodes().contains(name))
    return 1;
  if (calculator_binary_opcodes().contains(name) || name == "min" || name == "max" ||
      name == "min0" || name == "line_count" || name == "neighbor_count")
    return 2;
  return packed_grid_macro_arity_impl(name);
}

std::optional<std::size_t> packed_grid_macro_arity(const std::string& name) {
  return packed_grid_macro_arity_impl(name);
}

std::optional<Expression> packed_grid_expression_macro(const std::string& name,
    const std::vector<Expression>& args, std::string_view packed_score_center) {
  return packed_grid_expression_macro_impl(name, args, packed_score_center);
}

std::optional<int> grid_norm_call_width(const std::vector<Expression>& args) {
  return grid_norm_call_width_impl(args);
}

std::string grid_norm_use_count_key(GridNormKey key) {
  return (key.fractional ? "__grid_norm_frac_width:" : "__grid_norm_width:") +
         std::to_string(key.width);
}

// For divisors of 10 or 100 the last one or two digits suffice. Both
// constants fit in the cell budget of the general multiply-back sequence.
static int grid_norm_decimal_scale(GridNormKey key) {
  if (key.fractional || 100 % key.width != 0)
    return 0;
  return 10 % key.width == 0 ? 10 : 100;
}

void emit_grid_norm_body(ExpressionEmitApi& api, GridNormKey key, bool finite_domain_branchless) {
  const int width = key.width;
  const std::string width_literal = std::to_string(width);
  const auto finish = [&] {
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    api.emitter.current_x_expression.reset();
    api.emitter.current_x_known_zero = false;
  };
  if (finite_domain_branchless) {
    // For integral n >= -(width - 1), one-based modulo is the fractional
    // part of (n + width - 1) / width, scaled back and shifted by one. The
    // planner admits this body only when every decimal intermediate is exact.
    api.emit_number_or_preload(std::to_string(width - 1), "grid_norm finite-domain shift",
                               std::nullopt, std::nullopt);
    api.emitter.emit_op(0x10, "+", "grid_norm nonnegative dividend");
    api.emit_number_or_preload(width_literal, "grid_norm width divisor", std::nullopt,
                               std::nullopt);
    api.emitter.emit_op(0x13, "/", "grid_norm quotient");
    api.emitter.emit_op(0x35, "К {x}", "grid_norm positive fraction");
    api.emit_number_or_preload(width_literal, "grid_norm width scale", std::nullopt,
                               std::nullopt);
    api.emitter.emit_op(0x12, "*", "grid_norm remainder");
    api.emit_number_or_preload("1", "grid_norm one-based result", std::nullopt, std::nullopt);
    api.emitter.emit_op(0x10, "+", "grid_norm one-based result");
    finish();
    return;
  }

  api.emitter.emit_op(0x34, "К [x]", "grid_norm integer part");
  if (const int scale = grid_norm_decimal_scale(key)) {
    // frac(n / scale) - 1 is strictly negative. Multiplication by
    // scale / width now gives the same residue as n / width, with at
    // most two fractional digits and no loss even for n = 99999999.
    // Its signed fraction plus one maps exact multiples to width.
    api.emit_number_or_preload(std::to_string(scale), "grid_norm decimal scale", {}, {});
    api.emitter.emit_op(0x13, "/", "grid_norm decimal shift");
    api.emitter.emit_op(0x35, "К {x}", "grid_norm low digits");
    api.emit_number_or_preload("1", "grid_norm negative shift", {}, {});
    api.emitter.emit_op(0x11, "-", "grid_norm negative dividend");
    if (scale != width) {
      api.emit_number_or_preload(std::to_string(scale / width), "grid_norm quotient scale", {}, {});
      api.emitter.emit_op(0x12, "*", "grid_norm reduced quotient");
    }
    api.emitter.emit_op(0x35, "К {x}", "grid_norm signed fraction");
    api.emit_number_or_preload("1", "grid_norm one-based correction", {}, {});
    api.emitter.emit_op(0x10, "+", "grid_norm positive fraction");
    api.emit_number_or_preload(width_literal, "grid_norm width scale", {}, {});
    api.emitter.emit_op(0x12, "*", "grid_norm one-based result");
    finish();
    return;
  }
  const std::string adjust = api.emitter.fresh_label("grid_norm_adjust");
  const std::string done = api.emitter.fresh_label("grid_norm_done");
  if (key.fractional) {
    // Explicit calculator formula for ports that observe quotient rounding.
    api.emit_number_or_preload(width_literal, "grid_norm width divisor", std::nullopt,
                               std::nullopt);
    api.emitter.emit_op(0x13, "/", "grid_norm quotient");
    api.emitter.emit_op(0x35, "К {x}", "grid_norm signed fraction");
    api.emit_number_or_preload(width_literal, "grid_norm width scale", std::nullopt,
                               std::nullopt);
    api.emitter.emit_op(0x12, "*", "grid_norm signed remainder");
  } else {
    // Even a terminating quotient (9999997 / 8) can lose a fractional
    // digit on the MK-61. Preserve the integer dividend and compute the
    // remainder as n - int(n / width) * width. The scratch preserves Y/Z and
    // the same ordinary sticky-T boundary as the compact width-four form.
    api.emit_store("__grid_norm_dividend", "grid_norm preserve dividend");
    api.emit_number_or_preload(width_literal, "grid_norm width divisor", std::nullopt,
                               std::nullopt);
    api.emitter.emit_op(0x13, "/", "grid_norm quotient");
    api.emitter.emit_op(0x34, "К [x]", "grid_norm quotient integer part");
    api.emit_number_or_preload(width_literal, "grid_norm width scale", std::nullopt,
                               std::nullopt);
    api.emitter.emit_op(0x12, "*", "grid_norm quotient multiple");
    api.emit_recall("__grid_norm_dividend");
    api.emitter.emit_op(0x14, "X↔Y", "grid_norm restore dividend above multiple");
    api.emitter.emit_op(0x11, "-", "grid_norm signed remainder");
  }

  // MK-61 direct conditionals branch when the named condition is false.
  // Negative remainders jump directly to the correction.  Non-negative
  // remainders then use F x=0 to skip the correction only when non-zero.
  api.emitter.emit_jump(0x59, "F x>=0", adjust, "grid_norm negative correction");
  api.emitter.emit_jump(0x5e, "F x=0", done, "grid_norm positive result");
  api.emitter.emit_label(adjust, {.hidden = true});
  api.emit_number_or_preload(width_literal, "grid_norm one-based correction", std::nullopt,
                             std::nullopt);
  api.emitter.emit_op(0x10, "+", "grid_norm corrected result");
  api.emitter.emit_label(done, {.hidden = true});
  finish();
}

std::optional<bool> lower_basic_expression_to_x(ExpressionEmitApi& api, LoweringContext& context,
                                                const Expression& expression) {
  if (expression.kind == "identifier") {
    const auto constant_it = context.constants.find(expression.name);
    if (constant_it != context.constants.end()) {
      if (!api.lower_expression_to_x(constant_it->second))
        return false;
      if (!api.emitter.items.empty() && !api.emitter.items.back().comment.has_value())
        api.emitter.items.back().comment = "const " + expression.name;
      return true;
    }
    if (api.emitter.current_x_variable == expression.name)
      return true;
    api.emit_recall(expression.name);
    return true;
  }

  if (expression.kind == "number") {
    const std::string value = expression.raw.empty() ? expression.text : expression.raw;
    const std::optional<CellRole> proof_role =
        expression.retunable_natural_fractional_prefix.has_value()
            ? std::optional<CellRole>{
                  std::string(kRetunableNaturalFractionalSelectorRolePrefix) +
                  *expression.retunable_natural_fractional_prefix}
            : std::nullopt;
    api.emit_number_or_preload(value, std::nullopt, std::nullopt, proof_role);
    return true;
  }

  if (expression.kind == "unary" && expression.op == "!" && expression.expr)
    return api.lower_expression_to_x(binary_expression(*expression.expr, "==", number_expression("0")));

  if (expression.kind == "unary" && expression.op != "-" && expression.expr != nullptr)
    return lower_calculator_builtin_call_to_x(api, context,
                                              call_expression(expression.op, {*expression.expr}));

  if (expression.kind == "unary" && expression.op == "-" && expression.expr != nullptr) {
    if (expression.expr->kind == "number") {
      std::string value =
          trim_ascii(expression.expr->raw.empty() ? expression.expr->text : expression.expr->raw);
      value = value.starts_with("-") ? value.substr(1) : "-" + value;
      api.emit_number_or_preload(value, std::nullopt, std::nullopt, std::nullopt);
      return true;
    }
    if (const auto folded = folded_number_for_emission(expression, context.constants)) {
      api.emitter.emit_number(*folded);
      return true;
    }
    if (!api.lower_expression_to_x(*expression.expr))
      return false;
    api.emitter.emit_op(0x0b, "/-/", "unary minus");
    return true;
  }

  if (expression.kind == "indexed") {
    if (api.x_holds_expression(expression)) {
      context.optimizations.push_back(OptimizationReport{
          .name = "current-x-indexed-reuse",
          .detail = "Reused indexed expression already in X.",
      });
      return true;
    }
    return std::nullopt;
  }

  return std::nullopt;
}

bool lower_binary_expression_to_x(ExpressionEmitApi& api, LoweringContext& context,
                                  const Expression& expression, bool allow_constant_fold) {
  if (allow_constant_fold) {
    if (const auto folded = folded_number_for_emission(expression, context.constants)) {
      api.emitter.emit_number(*folded);
      return true;
    }
  }

  if (expression.left == nullptr || expression.right == nullptr)
    return false;

  // A const with inexact division can survive folding and be substituted
  // after normal short-circuit lowering has already run.
  if (expression.op == "&&" || expression.op == "||") {
    const auto truth = [&](const Expression& operand) {
      return api.lower_expression_to_x(binary_expression(operand, "!=", number_expression("0")));
    };
    if (!truth(*expression.left))
      return false;
    const auto done = api.emitter.fresh_label("logical_done");
    const bool conjunction = expression.op == "&&";
    api.emitter.emit_jump(conjunction ? 0x57 : 0x5e, conjunction ? "F x!=0" : "F x=0",
                          done, "short-circuit logical expression");
    if (!truth(*expression.right))
      return false;
    api.emitter.emit_label(done, {.hidden = true});
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    api.emitter.current_x_expression.reset();
    api.emitter.current_x_known_zero = false;
    context.current_x_memory_aliases.clear();
    context.current_y_variable.reset();
    return true;
  }

  // Use the same stack order for 1 - parity and parity == 0. Even a
  // redundant store/recall can perturb the following К СЧ on the MK-61.
  if (expression.op == "-" && expression.left->kind == "number" &&
      is_numeric_value(context, *expression.left, 1.0) &&
      roll_modulus(*expression.right, context) == 2)
    return lower_roll_test(api, context, *expression.right, 2, true);

  // Keep the draw in X. Loading a literal and recalling a stored roll
  // instead can change the input to the next К СЧ. Only a literal moves.
  if ((expression.op == "+" || expression.op == "*") && expression.left->kind == "number" &&
      roll_modulus(*expression.right, context))
    return api.lower_expression_to_x(binary_expression(*expression.right, expression.op,
                                                       *expression.left));
  if (is_comparison_operator(expression.op)) {
    for (bool swapped : {false, true}) {
      const auto& test = swapped ? *expression.right : *expression.left;
      const auto& value = swapped ? *expression.left : *expression.right;
      if (const auto modulus = roll_modulus(test, context)) {
        const auto& op = expression.op;
        // The small-roll proof guarantees a nonnegative remainder. In
        // particular parity > 0 and parity >= 1 are already parity itself.
        if (is_numeric_value(context, value, 0.0)) {
          if (op == "==" || op == (swapped ? ">=" : "<="))
            return lower_roll_test(api, context, test, *modulus, true);
          if (op == "!=" || op == (swapped ? "<" : ">"))
            return lower_roll_test(api, context, test, *modulus, false);
        }
        if (*modulus == 2 && is_numeric_value(context, value, 1.0)) {
          if (op == "!=" || op == (swapped ? ">" : "<"))
            return lower_roll_test(api, context, test, *modulus, true);
          if (op == "==" || op == (swapped ? "<=" : ">="))
            return lower_roll_test(api, context, test, *modulus, false);
        }
      }
      if (value.kind == "number" && active_draw(test, context)) {
        // A singleton draw has a fixed result but its surrounding arithmetic
        // still sets Y for the next draw. Keep the existing singleton path.
        if (const auto range = dividend_bounds(test, context); range && range->first < range->second)
          return lower_draw_comparison(api, context, test, value, expression.op, swapped);
      }
    }
  }

  if (is_comparison_operator(expression.op))
    return api.lower_expression_to_x(comparison_value_expression(expression, &context));

  // Recognize a written-out remainder before current-X scheduling can
  // separate its repeated dividend from the quotient.
  if (expression.op == "%")
    return lower_remainder(api, context, *expression.left, *expression.right);

  if (const auto remainder = match_remainder_by_constant(expression))
    return lower_remainder(api, context, remainder->value, remainder->divisor);

  const std::map<std::string, int> arithmetic_opcodes = {
      {"+", 0x10},
      {"-", 0x11},
      {"*", 0x12},
      {"/", 0x13},
  };

  if (const auto opcode = arithmetic_opcodes.find(expression.op);
      opcode != arithmetic_opcodes.end()) {
    if (auto handled = lower_full_stack_binary(api, context, *expression.left, *expression.right,
                                               opcode->second, expression.op))
      return *handled;
  }

  if (const auto opcode = arithmetic_opcodes.find(expression.op);
      opcode != arithmetic_opcodes.end() &&
      lower_cached_expression_operand(api, context, *expression.left, *expression.right,
                                      opcode->second, expression.op,
                                      expression.op == "+" || expression.op == "*"))
    return true;

  if (expression.op == "+" && expression.left->kind == "call" && expression.right->kind == "call" &&
      (api.call_needs_binary_temp(*expression.left) ||
       api.call_needs_binary_temp(*expression.right))) {
    if (!api.lower_call_to_x(*expression.left))
      return false;
    api.emit_store("__mkpro_call_1", "set __mkpro_call_1");
    if (!api.lower_call_to_x(*expression.right))
      return false;
    api.emit_recall("__mkpro_call_1");
    api.emitter.emit_op(0x10, "+", "expr +");
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    return true;
  }

  if (expression.op == "*" && expression_equals(*expression.left, *expression.right) &&
      can_share_binary_operand(context, *expression.left, expression.op)) {
    if (!api.lower_expression_to_x(*expression.left))
      return false;
    api.emitter.emit_op(0x22, "F x^2", "square repeated operand");
    context.optimizations.push_back(OptimizationReport{
        .name = "square-expression-lowering",
        .detail = "Lowered repeated multiplication through F x^2.",
    });
    return true;
  }

  const auto duplicated_opcode_it = arithmetic_opcodes.find(expression.op);
  if (duplicated_opcode_it != arithmetic_opcodes.end() &&
      expression_equals(*expression.left, *expression.right) &&
      can_share_binary_operand(context, *expression.left, expression.op)) {
    if (!api.lower_expression_to_x(*expression.left))
      return false;
    api.emitter.emit_op(0x0e, "В↑", "duplicate repeated operand through stack");
    api.emitter.emit_op(duplicated_opcode_it->second, expression.op, "expr " + expression.op);
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    context.optimizations.push_back(OptimizationReport{
        .name = "stack-current-x-scheduling",
        .detail = "Duplicated " + expression_to_intent_text(*expression.left) +
                  " through the stack (В↑) for " + expression.op +
                  " instead of recomputing it.",
    });
    return true;
  }

  if (duplicated_opcode_it != arithmetic_opcodes.end() &&
      (api.emitter.current_x_variable.has_value() ||
       api.x_holds_expression(*expression.left) ||
       api.x_holds_expression(*expression.right))) {
    const bool left_is_current_x =
        expression.left->kind == "identifier" &&
        (current_x_holds_name(api, expression.left->name) ||
         api.x_holds_expression(*expression.left));
    const bool right_is_current_x =
        expression.right->kind == "identifier" &&
        (current_x_holds_name(api, expression.right->name) ||
         api.x_holds_expression(*expression.right));
    if (left_is_current_x &&
        (expression_contains_current_x_name(api, *expression.right) ||
         api.expression_contains_identifier(*expression.right, expression.left->name))) {
      if ((expression.op == "+" || expression.op == "*") &&
          expression_is_reorder_safe(*expression.right)) {
        if (!api.lower_expression_to_x(*expression.right))
          return false;
        api.emitter.current_x_variable.reset();
        api.emitter.current_x_aliases.clear();
        if (!api.lower_expression_to_x(*expression.left))
          return false;
        api.emitter.emit_op(duplicated_opcode_it->second, expression.op,
                            "expr " + expression.op);
        api.emitter.current_x_variable.reset();
        api.emitter.current_x_aliases.clear();
        context.optimizations.push_back(OptimizationReport{
            .name = "stack-current-x-scheduling",
            .detail = "Scheduled a pure dependent operand before the current-X operand for " +
                      expression.op + ".",
        });
        return true;
      }
      preserve_dependent_operand(api, context, expression.left->name);
      if (!api.lower_expression_to_x(*expression.right))
        return false;
      api.emitter.emit_op(duplicated_opcode_it->second, expression.op,
                          "expr " + expression.op);
      api.emitter.current_x_variable.reset();
      api.emitter.current_x_aliases.clear();
      context.optimizations.push_back(OptimizationReport{
          .name = "stack-current-x-scheduling",
          .detail = "Preserved current X while evaluating a dependent right operand for " +
                    expression.op + ".",
      });
      return true;
    }
    if (right_is_current_x &&
        (expression_contains_current_x_name(api, *expression.left) ||
         api.expression_contains_identifier(*expression.left, expression.right->name))) {
      // К max leaves its own first operand in Y, which may be
      // negated or unrelated to the original X. Reload the saved operand
      // after evaluating the left side instead of exchanging with Y.
      if (((expression.op == "+" || expression.op == "*") &&
           expression_is_reorder_safe(*expression.left)) ||
          (context.current_x_memory_aliases.contains(expression.right->name) &&
           BuiltinStackEffects(&context).clobbers_pending_operands(*expression.left))) {
        if (!api.lower_expression_to_x(*expression.left))
          return false;
        api.emitter.current_x_variable.reset();
        api.emitter.current_x_aliases.clear();
        if (!api.lower_expression_to_x(*expression.right))
          return false;
        api.emitter.emit_op(duplicated_opcode_it->second, expression.op,
                            "expr " + expression.op);
        api.emitter.current_x_variable.reset();
        api.emitter.current_x_aliases.clear();
        context.optimizations.push_back(OptimizationReport{
            .name = "stack-current-x-scheduling",
            .detail = "Scheduled a pure dependent operand before the current-X operand for " +
                      expression.op + ".",
        });
        return true;
      }
      preserve_dependent_operand(api, context, expression.right->name);
      if (!api.lower_expression_to_x(*expression.left))
        return false;
      if (expression.op == "-" || expression.op == "/")
        api.emitter.emit_op(0x14, "<->", "dependent current-X operand order");
      api.emitter.emit_op(duplicated_opcode_it->second, expression.op,
                          "expr " + expression.op);
      api.emitter.current_x_variable.reset();
      api.emitter.current_x_aliases.clear();
      context.optimizations.push_back(OptimizationReport{
          .name = "stack-current-x-scheduling",
          .detail = "Preserved current X while evaluating a dependent left operand for " +
                    expression.op + ".",
      });
      return true;
    }
  }

  if ((expression.op == "+" || expression.op == "*") &&
      lower_commutative_with_current_x(api, context, expression,
                                       expression.op == "+" ? 0x10 : 0x12)) {
    return true;
  }

  if ((expression.op == "-" || expression.op == "/") &&
      lower_noncommutative_with_current_x(api, context, expression,
                                          expression.op == "-" ? 0x11 : 0x13)) {
    return true;
  }

  if (expression.op == "/" && is_numeric_value(context, *expression.left, 1.0)) {
    if (!api.lower_expression_to_x(*expression.right))
      return false;
    api.emitter.emit_op(0x23, "F 1/x", "reciprocal division");
    context.optimizations.push_back(OptimizationReport{
        .name = "reciprocal-division-lowering",
        .detail = "Lowered reciprocal division through F 1/x.",
    });
    return true;
  }

  const auto opcode_it = arithmetic_opcodes.find(expression.op);
  if (opcode_it != arithmetic_opcodes.end()) {
    // In 5 * (1 + x), typing 1 immediately after 5 would require В↑.
    // Recall x before 1 to separate the literals without distributing the
    // product across a potentially rounded sum.
    if (api.emitter.machine_entry_open && (expression.op == "+" || expression.op == "*") &&
        expression.left->kind == "number" && expression.right->kind == "identifier" &&
        context.register_index_by_name.contains(expression.right->name) &&
        !current_x_holds_name(api, expression.right->name)) {
      if (!api.lower_expression_to_x(*expression.right) ||
          !api.lower_expression_to_x(*expression.left))
        return false;
      api.emitter.emit_op(opcode_it->second, expression.op, "expr " + expression.op);
      return true;
    }
    if ((expression.op == "+" || expression.op == "*") &&
        expression.left->kind == "identifier" &&
        api.expression_contains_identifier(*expression.right, expression.left->name) &&
        expression_is_reorder_safe(*expression.right)) {
      if (!api.lower_expression_to_x(*expression.right))
        return false;
      api.emitter.current_x_variable.reset();
      api.emitter.current_x_aliases.clear();
      if (!api.lower_expression_to_x(*expression.left))
        return false;
      api.emitter.emit_op(opcode_it->second, expression.op, "expr " + expression.op);
      api.emitter.current_x_variable.reset();
      api.emitter.current_x_aliases.clear();
      context.optimizations.push_back(OptimizationReport{
          .name = "stack-current-x-scheduling",
          .detail = "Scheduled a pure dependent operand before its commutative identifier "
                    "operand for " +
                    expression.op + ".",
      });
      return true;
    }
    if ((expression.op == "+" || expression.op == "*") &&
        expression.right->kind == "identifier" &&
        api.expression_contains_identifier(*expression.left, expression.right->name) &&
        expression_is_reorder_safe(*expression.left)) {
      if (!api.lower_expression_to_x(*expression.left))
        return false;
      api.emitter.current_x_variable.reset();
      api.emitter.current_x_aliases.clear();
      if (!api.lower_expression_to_x(*expression.right))
        return false;
      api.emitter.emit_op(opcode_it->second, expression.op, "expr " + expression.op);
      api.emitter.current_x_variable.reset();
      api.emitter.current_x_aliases.clear();
      context.optimizations.push_back(OptimizationReport{
          .name = "stack-current-x-scheduling",
          .detail = "Scheduled a pure dependent operand before its commutative identifier "
                    "operand for " +
                    expression.op + ".",
      });
      return true;
    }
    if (!api.lower_expression_to_x(*expression.left))
      return false;
    // The left operand owns this stack slot. Reusing an anonymous bank
    // recall inside the right operand would consume it twice (a[i] += a[i]+i).
    if (expression.left->kind == "indexed")
      api.emitter.current_x_expression.reset();
    const auto lower_right = [&] { return api.lower_expression_to_x(*expression.right); };
    bool preserved_dependent_current_x = false;
    if (expression.left->kind == "identifier" &&
        (current_x_holds_name(api, expression.left->name) ||
         api.x_holds_expression(*expression.left)) &&
        api.expression_contains_identifier(*expression.right, expression.left->name)) {
      preserve_dependent_operand(api, context, expression.left->name);
      if (!lower_right())
        return false;
      preserved_dependent_current_x = true;
    } else if (expression_contains_current_x_name(api, *expression.right)) {
      // After a pause a literal on the left can be loaded from an immutable
      // field. The right operand may read that field under its original name.
      if (!lower_binary_operand_above_x(api, context, *expression.right))
        return false;
      preserved_dependent_current_x = true;
    } else if (!lower_preserving_x_before_random(api.emitter, lower_right)) {
      return false;
    }
    api.emitter.emit_op(opcode_it->second, expression.op, "expr " + expression.op);
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    if (preserved_dependent_current_x) {
      context.optimizations.push_back(OptimizationReport{
          .name = "stack-current-x-scheduling",
          .detail = "Preserved current X while evaluating a dependent right operand for " +
                    expression.op + ".",
      });
    }
    return true;
  }
  // Do not publish a prefix of the program if an operator makes it past
  // value lowering without a machine implementation.
  context.diagnostics.push_back(Diagnostic{
      .severity = DiagnosticSeverity::Error,
      .code = "native-unsupported",
      .message = "Cannot emit binary operator '" + expression.op + "'",
  });
  return false;
}

std::optional<bool> lower_calculator_builtin_call_to_x(ExpressionEmitApi& api,
                                                       LoweringContext& context,
                                                       const Expression& expression) {
  if (expression.kind != "call")
    return std::nullopt;

  const std::string callee = lower_ascii(expression.callee);
  // The MK-61's К [x], К {x}, К |x| and К ЗН can all lock the
  // next К СЧ even if the visible stack and draw counts agree.
  if (callee == "frac" && expression.args.size() == 1) {
    const auto& quotient = expression.args.front();
    if (quotient.op == "/" && quotient.left && quotient.right) {
      const auto d = numeric_value_of_expression(*quotient.right, context.constants);
      if (const auto range = dividend_bounds(*quotient.left, context);
          range && small_roll_remainder(*quotient.left, d, context) &&
          exact_decimal_division(range->second, *d))
        return api.lower_expression_to_x(binary_expression(
            binary_expression(*quotient.left, "%", *quotient.right), "/", *quotient.right));
    }
  }
  if (callee == "sign" && expression.args.size() == 1 &&
      active_draw(expression.args.front(), context) &&
      dividend_bounds(expression.args.front(), context)) {
    if (!api.lower_expression_to_x(expression.args.front()))
      return false;
    auto& out = api.emitter;
    const auto positive = out.fresh_label("roll_positive");
    const auto done = out.fresh_label("roll_sign_done");
    out.emit_jump(0x57, "F x!=0", done, "zero sign");
    out.emit_jump(0x5c, "F x<0", positive, "positive sign");
    out.emit_op(0x0d, "Cx", "replace roll");
    out.emit_number("1");
    out.emit_op(0x0b, "/-/", "negative sign");
    out.emit_jump(0x51, "БП", done, "done");
    out.emit_label(positive, {.hidden = true});
    out.emit_op(0x0d, "Cx", "replace roll");
    out.emit_number("1");
    out.emit_label(done, {.hidden = true});
    context.current_x_memory_aliases.clear();
    context.current_y_variable.reset();
    return true;
  }
  // К max and К |x| can feed a fixed value into the next К СЧ.
  // Branch on a small integral difference instead. The common shift
  // and its inverse are exact within this range and leave Y untouched.
  if ((callee == "abs" && expression.args.size() == 1) ||
      ((callee == "min" || callee == "max") && expression.args.size() == 2)) {
    const bool distance = callee == "abs";
    const auto& input = expression.args.front();
    if (!distance || (input.op == "-" && input.left && input.right)) {
      const auto& a = distance ? *input.left : input;
      const auto& b = distance ? *input.right : expression.args.back();
      const bool reversed = a.kind == "number";
      const auto& roll = reversed ? b : a;
      const auto& bound = reversed ? a : b;
      if (const auto d = roll_offset(roll, bound, context)) {
        if (!api.lower_expression_to_x(roll) || !lower_binary_operand_above_x(api, context, bound))
          return false;
        auto& out = api.emitter;
        out.emit_op(0x11, "-", "center roll");
        if (distance) {
          const auto done = out.fresh_label("distance");
          out.emit_jump(0x5c, "F x<0", done, "nonnegative distance");
          out.emit_op(0x0b, "/-/", "positive distance");
          out.emit_label(done, {.hidden = true});
        } else {
          emit_minmax_zero(out, callee == "min");
          out.emit_number(std::to_string(*d));
          out.emit_op(0x10, "+", "restore roll offset");
        }
        out.current_x_variable.reset();
        out.current_x_aliases.clear();
        out.current_x_expression.reset();
        out.current_x_known_zero = false;
        context.current_x_memory_aliases.clear();
        context.current_y_variable.reset();
        return true;
      }
    }
  }
  if (callee == "abs" && expression.args.size() == 1 &&
      roll_modulus(expression.args.front(), context))
    return api.lower_expression_to_x(expression.args.front());
  if (callee == "read") {
    if (!expression.args.empty()) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "read() expects no arguments",
      });
      return false;
    }
    api.emitter.emit_stop(StopDisposition::Resumable, "С/П", "read()");
    api.emitter.machine_entry_open = true;
    return true;
  }

  if (callee == "entered") {
    if (!expression.args.empty() && expression.args.size() != 2U) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "Function " + expression.callee +
                     " expects either no arguments or two integer range bounds",
      });
      return false;
    }
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    api.emitter.current_x_known_zero = false;
    // The user may still be entering digits or an exponent, exactly as
    // after read(). A following literal must start a new number.
    api.emitter.machine_entry_open = true;
    context.optimizations.push_back(OptimizationReport{
        .name = "entered-current-x",
        .detail = "Consumed the current keyboard-entered X value without emitting another stop.",
    });
    return true;
  }

  if (callee == "pi") {
    if (!expression.args.empty()) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = expression.callee + "() takes no arguments, got " +
                     std::to_string(expression.args.size()) + ".",
      });
      return false;
    }
    api.emitter.emit_op(0x20, "F pi", expression.callee + "()");
    return true;
  }

  if (callee == "e") {
    if (!expression.args.empty()) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = expression.callee + "() takes no arguments, got " +
                     std::to_string(expression.args.size()) + ".",
      });
      return false;
    }
    api.emitter.emit_number("1");
    api.emitter.emit_op(0x16, "F e^x", expression.callee + "()");
    return true;
  }

  if (is_grid_norm_name(callee)) {
    if (expression.args.empty() || expression.args.size() > 2U) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = expression.callee + "() expects one value and an optional width literal",
      });
      return false;
    }
    const std::optional<int> width = grid_norm_call_width_impl(expression.args);
    if (!width.has_value()) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = expression.callee +
                     "() width must be a positive integer literal no greater than 99999999",
      });
      return false;
    }
    const GridNormKey key{*width, callee == kFractionalResidue};
    if (!key.fractional && small_roll_remainder(expression.args.front(), *width, context)) {
      if (!lower_remainder(api, context, expression.args.front(),
                           number_expression(std::to_string(*width))))
        return false;
      const auto done = api.emitter.fresh_label("roll_grid_done");
      api.emitter.emit_jump(0x5e, "F x=0", done, "positive remainder");
      api.emitter.emit_number(std::to_string(*width));
      api.emitter.emit_op(0x10, "+", "one-based multiple");
      api.emitter.emit_label(done, {.hidden = true});
      context.current_x_memory_aliases.clear();
      context.current_y_variable.reset();
      return true;
    }
    const bool finite_domain_branchless =
        !key.fractional && context.finite_grid_norm_domains.contains(*width);
    if (!finite_domain_branchless && !key.fractional && !grid_norm_decimal_scale(key) &&
        !api.ensure_hidden_register("__grid_norm_dividend")) {
      return false;
    }
    if (!api.lower_expression_to_x(expression.args.front()))
      return false;

    const std::string count_key = grid_norm_use_count_key(key);
    const auto count_it = context.expression_call_counts.find(count_key);
    const bool shared = count_it != context.expression_call_counts.end() && count_it->second >= 2;
    const std::string action = key.fractional
        ? "Preserved quotient rounding for divisor " + std::to_string(*width)
        : "Normalized a signed calculator value into 1.." + std::to_string(*width);
    if (shared) {
      auto label_it = context.grid_norm_helper_labels.find(key);
      if (label_it == context.grid_norm_helper_labels.end()) {
        label_it = context.grid_norm_helper_labels
                       .emplace(key,
                                api.emitter.fresh_label("grid_norm_w" +
                                                        std::to_string(*width)))
                       .first;
        context.grid_norm_helper_order.push_back(key);
      }
      api.emitter.emit_jump(0x53, "ПП", label_it->second, "grid_norm shared helper");
      context.optimizations.push_back(OptimizationReport{
          .name = "signed-grid-normalization-helper-call",
          .detail = action + " through a shared X-argument helper.",
      });
    } else {
      emit_grid_norm_body(api, key, finite_domain_branchless);
      context.optimizations.push_back(OptimizationReport{
          .name = "signed-grid-normalization-inline",
          .detail = action + " with one local modulo/correction sequence.",
      });
    }
    context.optimizations.push_back(OptimizationReport{
        .name = "packed-grid-primitive-lowering",
        .detail = key.fractional
            ? "Lowered the inlined fractional remainder expression."
            : "Lowered " + expression.callee + "() as signed one-based coordinate normalization.",
    });
    return true;
  }

  if (const std::optional<std::size_t> arity = packed_grid_macro_arity_impl(callee);
      arity.has_value() && expression.args.size() != *arity) {
    context.diagnostics.push_back(Diagnostic{
        .severity = DiagnosticSeverity::Error,
        .code = "native-unsupported",
        .message = expression.callee + "() expects " + std::to_string(*arity) + " arguments, got " +
                   std::to_string(expression.args.size()) + ".",
    });
    return false;
  }

  if (const std::optional<bool> packed_rmw =
          lower_leading_packed_digit_rmw_to_x(api, context, expression);
      packed_rmw.has_value()) {
    return *packed_rmw;
  }

  if (const std::optional<Expression> macro =
          packed_grid_expression_macro_impl(callee, expression.args, context.packed_score_center)) {
    if (!api.lower_expression_to_x_no_constant_fold(*macro))
      return false;
    context.optimizations.push_back(OptimizationReport{
        .name = "packed-grid-primitive-lowering",
        .detail =
            "Lowered " + expression.callee + "() to reusable packed-grid arithmetic.",
    });
    if (callee == "digit_at") {
      context.optimizations.push_back(OptimizationReport{
          .name = "exact-decimal-digit-extraction",
          .detail = "Lowered " + expression.callee +
                    "() through fractional scaling followed by К [x] truncation.",
      });
    }
    return true;
  }

  if (callee == "digit_at") {
    if (expression.args.size() != 2) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "Function " + expression.callee + " expects two arguments",
      });
      return false;
    }
    if (!api.lower_expression_to_x(expression.args.at(0)))
      return false;
    if (!api.lower_expression_to_x(expression.args.at(1)))
      return false;
    api.emitter.emit_op(0x15, "F 10^x", "pow10()");
    api.emitter.emit_op(0x13, "/", "expr /");
    api.emitter.emit_op(0x35, "К {x}", "frac()");
    api.emit_number_or_preload("10", std::nullopt, std::nullopt, std::nullopt);
    api.emitter.emit_op(0x12, "*", "expr *");
    api.emitter.emit_op(0x34, "К [x]", "int()");
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    context.optimizations.push_back(OptimizationReport{
        .name = "packed-grid-primitive-lowering",
        .detail =
            "Lowered " + expression.callee + "() to reusable packed-grid arithmetic.",
    });
    context.optimizations.push_back(OptimizationReport{
        .name = "exact-decimal-digit-extraction",
        .detail = "Lowered digit_at() through fractional scaling followed by К [x] truncation.",
    });
    return true;
  }

  if (callee == "near_any") {
    if (expression.args.size() < 3) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "near_any() expects at least three arguments, got " +
                     std::to_string(expression.args.size()),
      });
      return false;
    }
    const Expression value = expression.args.at(0);
    const Expression radius = expression.args.at(1);
    std::optional<Expression> best_margin;
    for (std::size_t index = 2; index < expression.args.size(); ++index) {
      Expression distance =
          call_expression("abs", {binary_expression(value, "-", expression.args.at(index))});
      Expression margin = binary_expression(radius, "-", std::move(distance));
      if (best_margin.has_value()) {
        best_margin = call_expression("max0", {*best_margin, std::move(margin)});
      } else {
        best_margin = std::move(margin);
      }
    }
    if (!best_margin.has_value() || !api.lower_expression_to_x(*best_margin))
      return false;
    context.optimizations.push_back(OptimizationReport{
        .name = "small-set-primitive-lowering",
        .detail = "Lowered " + expression.callee + "() to coordinate-set arithmetic.",
    });
    return true;
  }

  if (callee == "eq_any") {
    if (expression.args.size() < 2) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "eq_any() expects at least two arguments, got " +
                     std::to_string(expression.args.size()),
      });
      return false;
    }
    const Expression value = expression.args.at(0);
    Expression product = binary_expression(value, "-", expression.args.at(1));
    for (std::size_t index = 2; index < expression.args.size(); ++index) {
      product = binary_expression(std::move(product), "*",
                                  binary_expression(value, "-", expression.args.at(index)));
    }
    if (!api.lower_expression_to_x(product))
      return false;
    context.optimizations.push_back(OptimizationReport{
        .name = "small-set-primitive-lowering",
        .detail = "Lowered " + expression.callee + "() to coordinate-set arithmetic.",
    });
    return true;
  }

  if (callee == "min0") {
    if (expression.args.size() != 2) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "Function " + expression.callee + " expects two arguments",
      });
      return false;
    }
    if (!api.lower_expression_to_x(min0_expression(expression.args.at(0), expression.args.at(1))))
      return false;
    context.optimizations.push_back(OptimizationReport{
        .name = "min-via-max-lowering",
        .detail = "Lowered " + expression.callee + "() through min-via-max().",
    });
    return true;
  }

  if (callee == "max" || callee == "min") {
    if (expression.args.size() != 2) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "Function " + expression.callee + " expects two arguments",
      });
      return false;
    }
    const auto& left = expression.args[0];
    const auto& right = expression.args[1];
    const bool left_zero = numeric_value_of_expression(left, context.constants) == 0.0;
    const bool right_zero = numeric_value_of_expression(right, context.constants) == 0.0;
    // A distinct decimal cannot round to a tie against a digit 2..9:
    // both adjacent decimals have the same order as the digit. For
    // min(z, -d) and max(z, d) a tiny z can never win. Even a spilled
    // copy is safe because it is only reloaded when z wins.
    const auto dominant_digit = [&](const Expression& bound, const Expression& operand) {
      const auto n = numeric_index_value(bound).value_or(0);
      return (callee == "min" ? -9 <= n && n <= -2 : 2 <= n && n <= 9) &&
             needs_extremum_guard(operand, context);
    };
    const bool direct_order = dominant_digit(right, left) || dominant_digit(left, right);
    // A square can have an internal order below -99. Comparison through
    // storage or К max loses it. Keep a second copy in Y while testing
    // the bound so the selected result never leaves the stack.
    for (const bool swapped : {false, true}) {
      if (direct_order)
        break;
      const auto& square = swapped ? right : left;
      const auto& limit = swapped ? left : right;
      const bool materialize = materialize_bound_first(square, limit, context, true);
      const bool stored = materialize || (limit.kind == "identifier" &&
          context.register_index_by_name.contains(limit.name) &&
          !context.stack_only_state_fields.contains(limit.name) &&
          !context.deferred_values.contains(limit.name) && expression_is_reorder_safe(square));
      if (!stored && (limit.kind != "number" ||
                      numeric_value_of_expression(limit, {}).value_or(0) <= 0))
        continue;
      const bool nonnegative = square.callee == "sqr" && !context.rules.contains("sqr");
      // Even an integral square benefits from the stack form when the
      // other operand is an arbitrary register. Its known sign avoids
      // the general two-sign dispatch and a spill. Prefer the compact
      // integer comparison when both operands permit it.
      if (!needs_extremum_guard(square, context) &&
          !(stored && !materialize && nonnegative && !square_and_base(square, limit, context) &&
            !compact_minmax_order(context, square, limit) &&
            !exact_integer_order(context, square, limit)))
        continue;
      auto& emitter = api.emitter;
      std::string saved;
      if (materialize) {
        saved = emitter.fresh_label("minmax_bound");
        if (!api.ensure_hidden_register(saved) || !api.lower_expression_to_x(limit))
          return false;
        api.emit_store(saved, "preserve bound before extended-order operand");
      }
      const auto load_limit = [&](bool above) {
        if (!materialize)
          return above ? lower_binary_operand_above_x(api, context, limit)
                       : api.lower_expression_to_x(limit);
        api.emit_recall(saved);
        return true;
      };
      if (!api.lower_expression_to_x(square))
        return false;
      const auto take_limit = emitter.fresh_label("bound_limit");
      const auto done = emitter.fresh_label("bound_done");
      emitter.emit_op(0x0e, "В↑", "preserve extended-order operand");
      emitter.items.back().roles.push_back("preserve-dependent-current-x");
      emitter.machine_entry_open = true;
      if (!load_limit(true))
        return false;
      const auto use_sign = emitter.fresh_label("bound_sign");
      const auto opposite = emitter.fresh_label("bound_opposite");
      if (stored) {
        // With a zero bound, even the smallest hidden order is significant.
        // Test its sign directly instead of exposing it to К max at a tie.
        emitter.emit_jump(0x57, "F x!=0", use_sign, "zero bound");
        if (nonnegative)
          emitter.emit_jump(0x59, "F x>=0", use_sign, "negative bound");
        else
          emit_minmax_sign_check(emitter, opposite, opposite);
      }
      emitter.emit_op(0x11, "-", "compare with repeatable bound");
      // A zero difference can be a rounded tie (0.99999999 - 1).
      // Y still holds the unrounded operand and X1 holds the bound.
      // Only here are their orders close enough for the hardware maximum.
      const auto distinct = emitter.fresh_label("bound_distinct");
      emitter.emit_jump(0x5e, "F x=0", distinct, "nonzero difference");
      emitter.emit_op(0x0f, "F Вx", "restore bound at tie");
      emitter.emit_op(0x10, "+", "drop zero");
      if (callee == "min") {
        emitter.emit_op(0x0b, "/-/", "negate bound");
        emitter.emit_op(0x14, "<->", "select operand");
        emitter.emit_op(0x0b, "/-/", "negate saved operand");
      }
      emitter.emit_op(0x36, "К max", "resolve rounded tie");
      if (callee == "min")
        emitter.emit_op(0x0b, "/-/", "restore minimum sign");
      emitter.emit_jump(0x51, "БП", done, "keep tie result");
      if (stored) {
        if (!nonnegative) {
          emitter.emit_label(opposite, {.hidden = true});
          emitter.emit_op(0x14, "<->", "restore operand order");
        }
        emitter.emit_label(use_sign, {.hidden = true});
        emitter.emit_op(0x0d, "Cx", "discard bound");
        emitter.emit_op(0x10, "+", "test operand sign");
      }
      emitter.emit_label(distinct, {.hidden = true});
      emitter.emit_jump(callee == "min" ? 0x5c : 0x59, callee == "min" ? "F x<0" : "F x>=0",
                        take_limit, "select bound");
      emitter.emit_op(0x0d, "Cx", "discard comparison");
      emitter.emit_op(0x10, "+", "restore unrounded operand");
      emitter.emit_jump(0x51, "БП", done, "bounded value");
      emitter.emit_label(take_limit, {.hidden = true});
      emitter.emit_op(0x0d, "Cx", "discard comparison");
      emitter.emit_op(0x10, "+", "drop saved operand");
      emitter.emit_op(0x0d, "Cx", "replace X");
      emitter.current_x_variable.reset();
      emitter.current_x_aliases.clear();
      if (!load_limit(false))
        return false;
      emitter.emit_label(done, {.hidden = true});
      emitter.current_x_variable.reset();
      emitter.current_x_aliases.clear();
      emitter.current_x_expression.reset();
      emitter.current_x_known_zero = false;
      context.current_x_memory_aliases.clear();
      context.current_y_variable.reset();
      return true;
    }
    const auto* base = square_and_base(left, right, context);
    if (!base)
      base = square_and_base(right, left, context);
    if (base) {
      if (!api.lower_expression_to_x(*base))
        return false;
      emit_square_selection(api.emitter, callee == "min");
    } else if (left_zero || right_zero) {
      if (!api.lower_expression_to_x(left_zero ? right : left))
        return false;
      emit_minmax_zero(api.emitter, callee == "min");
    } else {
      const auto start = api.emitter.items.size();
      if (!api.lower_expression_to_x(left))
        return false;
      const bool isolate =
          BuiltinStackEffects(&context).clobbers_pending_operands(right) ||
          pure_numeric_stack_peak(right).value_or(0) >= 4U;
      const bool stable = expression_is_reorder_safe(right);
      const auto save_left = [&]() -> std::function<void()> {
        // After a read or a store the left operand can already be in X
        // and in memory. Reuse its register instead of reserving a copy.
        std::string saved = left.name;
        if (!stable || left.kind != "identifier" ||
            !context.current_x_memory_aliases.contains(saved) ||
            context.stack_only_state_fields.contains(saved) ||
            context.deferred_values.contains(saved)) {
          saved = api.emitter.fresh_label("minmax_operand");
          if (!api.ensure_hidden_register(saved))
            return {};
          api.emit_store(saved, "preserve min/max operand");
        }
        return [&, saved] {
          api.emitter.current_x_variable.reset();
          api.emitter.current_x_aliases.clear();
          api.emit_recall(saved);
        };
      };
      if (!emit_minmax_selection(
              api.emitter, callee == "min", start, stable, isolate,
              direct_order || exact_integer_order(context, left, right),
              compact_minmax_order(context, left, right),
              [&] {
                return isolate ? api.lower_expression_to_x(right)
                               : lower_binary_operand_above_x(api, context, right);
              },
              save_left))
        return false;
    }
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    api.emitter.current_x_expression.reset();
    api.emitter.current_x_known_zero = false;
    context.current_x_memory_aliases.clear();
    context.current_y_variable.reset();
    context.optimizations.push_back(OptimizationReport{
        .name = "quirk-free-minmax-lowering",
        .detail = "Selected the mathematical " + callee + " by sign with one evaluation per operand.",
    });
    return true;
  }

  const auto& unary_opcodes = current_x_unary_opcodes();
  const auto unary_it = unary_opcodes.find(callee);
  if (unary_it != unary_opcodes.end()) {
    if (expression.args.size() != 1) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "Function " + expression.callee + " expects one argument",
      });
      return false;
    }
    if (compile_current_x_derivation(api, context, expression, unary_opcodes)) {
      context.optimizations.push_back(OptimizationReport{
          .name = "current-x-unary-derivation",
          .detail = "Reused value already in X for " + expression.callee + "().",
      });
      return true;
    }
    if (!api.lower_expression_to_x(expression.args.at(0)))
      return false;
    emit_unary_transform(context, expression.args.front(), unary_it->second.first,
                         unary_it->second.second, callee + "()");
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    if (callee == "pow10") {
      context.optimizations.push_back(OptimizationReport{
          .name = "pow10-opcode-lowering",
          .detail = "Lowered " + expression.callee + "() through F 10^x.",
      });
    }
    return true;
  }

  if (callee == "pow") {
    if (expression.args.size() != 2) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "Function " + expression.callee + " expects two arguments",
      });
      return false;
    }
    const auto exponent = integer_power_exponent(
        numeric_value_of_expression(expression.args[1], context.constants));
    if (exponent && (*exponent == 2 || !is_numeric_value(context, expression.args[0], 10.0))) {
      const auto& base = expression.args[0];
      if (*exponent == 0 && (base.kind == "number" || base.kind == "identifier")) {
        api.emitter.emit_number("1");
      } else {
        if (!api.lower_expression_to_x(base))
          return false;
        emit_integer_power(api.emitter, *exponent);
      }
      context.optimizations.push_back(OptimizationReport{
          .name = *exponent == 2 ? "pow-square-lowering" : "integer-power-lowering",
          .detail = "Lowered integer power " + std::to_string(*exponent) +
                    " without the logarithmic power instruction."});
      return true;
    }
    if (is_numeric_value(context, expression.args.at(0), 10.0)) {
      if (!api.lower_expression_to_x(expression.args.at(1)))
        return false;
      api.emitter.emit_op(0x15, "F 10^x", callee + "()");
      context.optimizations.push_back(OptimizationReport{
          .name = "pow10-opcode-lowering",
          .detail = "Lowered " + expression.callee + "() through F 10^x.",
      });
      return true;
    }
  }

  const auto& binary_opcodes = calculator_binary_opcodes();
  const auto binary_it = binary_opcodes.find(callee);
  if (binary_it != binary_opcodes.end()) {
    if (expression.args.size() != 2) {
      context.diagnostics.push_back(Diagnostic{
          .severity = DiagnosticSeverity::Error,
          .code = "native-unsupported",
          .message = "Function " + expression.callee + " expects two arguments",
      });
      return false;
    }
    const Expression& first = expression.args.at(callee == "pow" ? 1 : 0);
    const Expression& second = expression.args.at(callee == "pow" ? 0 : 1);
    if (auto handled = lower_full_stack_binary(api, context, first, second, binary_it->second.first,
                                               binary_it->second.second))
      return *handled;
    if ((callee == "bit_and" || callee == "bit_or" || callee == "bit_xor") &&
        lower_cached_expression_operand(api, context, expression.args.at(0), expression.args.at(1),
                                        binary_it->second.first, binary_it->second.second, true))
      return true;
    if (lower_commutative_call_with_destructive_selector_last(api, context, expression,
                                                              binary_it->second))
      return true;
    if (lower_binary_call_with_current_x(api, context, expression, binary_it->second,
                                             unary_opcodes))
      return true;
    if (!api.lower_expression_to_x(first))
      return false;
    normalize_max_operand(api.emitter, callee == "max0");
    const auto lower_right = [&] { return lower_binary_operand_above_x(api, context, second); };
    if (!lower_preserving_x_before_random(api.emitter, lower_right))
      return false;
    normalize_max_operand(api.emitter, callee == "max0");
    api.emitter.emit_op(binary_it->second.first, binary_it->second.second, callee + "()");
    api.emitter.current_x_variable.reset();
    api.emitter.current_x_aliases.clear();
    return true;
  }

  return std::nullopt;
}

} // namespace mkpro::core::emit
