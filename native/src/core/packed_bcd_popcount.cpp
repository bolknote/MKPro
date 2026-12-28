#include "mkpro/core/packed_bcd_popcount.hpp"

#include "mkpro/core/constant_folder.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/rule_cfg.hpp"
#include "mkpro/core/statement_expressions.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace mkpro::core {

namespace {

std::optional<Expression> parse_expression_safe(const std::string& text, int line) {
  try {
    return parse_expression(normalize_v2_expression_text(text), line);
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

bool expression_is_identifier(const Expression& expression, const std::string& name) {
  return expression.kind == "identifier" && expression.name == name;
}

std::optional<double> number_value(const Expression& expression) {
  if (expression.kind != "number")
    return std::nullopt;
  std::string text = expression.raw.empty() ? expression.text : expression.raw;
  std::replace(text.begin(), text.end(), ',', '.');
  try {
    std::size_t consumed = 0;
    const double value = std::stod(text, &consumed);
    if (consumed != text.size() || !std::isfinite(value))
      return std::nullopt;
    return value;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

bool expression_is_number(const Expression& expression, double expected) {
  const std::optional<double> value = number_value(expression);
  return value.has_value() && std::fabs(*value - expected) < 1e-12;
}

std::optional<std::string> identifier_target(const V2Statement& statement) {
  if (!statement.target.has_value())
    return std::nullopt;
  const std::optional<Expression> target = parse_expression_safe(*statement.target, statement.line);
  if (!target.has_value() || target->kind != "identifier")
    return std::nullopt;
  return target->name;
}

std::optional<int> integer_assignment(const V2Statement& statement) {
  if (statement.kind != "v2_assign" || !statement.expr.has_value())
    return std::nullopt;
  const std::optional<Expression> expression =
      parse_expression_safe(*statement.expr, statement.line);
  if (!expression.has_value())
    return std::nullopt;
  const std::optional<double> value = number_value(*expression);
  if (!value.has_value() || std::floor(*value) != *value || std::abs(*value) > 99999999)
    return std::nullopt;
  return static_cast<int>(*value);
}

bool call_has_identifier_arg(const Expression& expression, const std::string& callee,
                             const std::string& name) {
  return expression.kind == "call" && expression.callee == callee &&
         expression.args.size() == 1U && expression_is_identifier(expression.args.front(), name);
}

std::optional<Expression> resolved_const_expression(const V2Program& program,
                                                    const Expression& expression) {
  if (expression.kind != "identifier")
    return expression;
  const auto found = std::find_if(program.consts.begin(), program.consts.end(),
                                  [&](const V2Const& item) { return item.name == expression.name; });
  if (found == program.consts.end())
    return expression;
  return parse_expression_safe(found->expr, found->line);
}

double repeated_seven_mask_value(int digits, bool integer_seven) {
  double value = integer_seven ? 7.0 : 0.0;
  double place = 0.1;
  for (int index = 0; index < digits; ++index) {
    value += 7.0 * place;
    place /= 10.0;
  }
  return value;
}

bool expression_is_seven_mask(const V2Program& program, const Expression& expression, int digits) {
  const std::optional<Expression> resolved = resolved_const_expression(program, expression);
  if (!resolved.has_value())
    return false;
  return expression_is_number(*resolved, repeated_seven_mask_value(digits, true)) ||
         expression_is_number(*resolved, repeated_seven_mask_value(digits, false));
}

bool assignment_masks_fractional_bcd_digits(const V2Program& program,
                                            const V2Statement& statement, int digits) {
  if (statement.kind != "v2_assign" || !statement.expr.has_value())
    return false;
  const std::optional<Expression> expression =
      parse_expression_safe(*statement.expr, statement.line);
  if (!expression.has_value() || expression->kind != "call" || expression->callee != "frac" ||
      expression->args.size() != 1U) {
    return false;
  }
  const Expression& masked = expression->args.front();
  if (masked.kind != "call" || masked.callee != "bit_and" || masked.args.size() != 2U)
    return false;
  return expression_is_seven_mask(program, masked.args.at(0), digits) ||
         expression_is_seven_mask(program, masked.args.at(1), digits);
}

bool matches_source_scale(const V2Statement& statement, const std::string& source) {
  if (identifier_target(statement) != source || !statement.expr.has_value())
    return false;
  const std::optional<Expression> expression =
      parse_expression_safe(*statement.expr, statement.line);
  if (!expression.has_value())
    return false;
  if (statement.kind == "v2_update" && statement.op == "*=")
    return expression_is_number(*expression, 10.0);
  if (statement.kind != "v2_assign" || expression->kind != "binary" ||
      expression->op != "*" || expression->left == nullptr || expression->right == nullptr) {
    return false;
  }
  return (expression_is_identifier(*expression->left, source) &&
          expression_is_number(*expression->right, 10.0)) ||
         (expression_is_number(*expression->left, 10.0) &&
          expression_is_identifier(*expression->right, source));
}

// Interpret the scalar digit calculation on its entire domain. A binding
// maps each possible masked digit to the exact value at this program point.
// Unknown calls, loop-carried reads and inexact intermediates fail closed.
using DigitValues = std::array<int, 1U << kPackedBcdLaneBits>;
using DigitBindings = std::map<std::string, DigitValues>;

std::optional<DigitValues> digit_values(const Expression& expr, const DigitBindings& bindings,
                                        const std::string& source, bool scaled) {
  DigitValues result{};
  if (expr.kind == "identifier") {
    const auto it = bindings.find(expr.name);
    if (it == bindings.end()) return std::nullopt;
    return it->second;
  }
  if (const auto literal = number_value(expr)) {
    if (*literal != std::trunc(*literal) || std::abs(*literal) > 99999999) return std::nullopt;
    result.fill(static_cast<int>(*literal));
    return result;
  }
  if (scaled && call_has_identifier_arg(expr, "int", source)) {
    for (std::size_t d = 0; d < result.size(); ++d)
      result[d] = static_cast<int>(d);
    return result;
  }
  if (expr.kind == "call" && expr.callee == "int" && expr.args.size() == 1U) {
    const auto& ratio = expr.args.front();
    if (ratio.kind != "binary" || ratio.op != "/" || !ratio.left || !ratio.right)
      return std::nullopt;
    const auto divisor = number_value(*ratio.right);
    if (!divisor || (*divisor != 2 && *divisor != 4 && *divisor != 8))
      return std::nullopt;
    auto values = digit_values(*ratio.left, bindings, source, scaled);
    if (!values) return std::nullopt;
    for (int& v : *values) {
      // Division by 2^k adds at most k decimal places.
      if (v < 0 || v > 99999) return std::nullopt;
      v /= static_cast<int>(*divisor);
    }
    return values;
  }
  if (expr.kind != "binary" || !expr.left || !expr.right) return std::nullopt;
  const auto left = digit_values(*expr.left, bindings, source, scaled);
  const auto right = digit_values(*expr.right, bindings, source, scaled);
  if (!left || !right) return std::nullopt;
  for (std::size_t d = 0; d < result.size(); ++d) {
    const std::int64_t a = (*left)[d], b = (*right)[d];
    std::int64_t value;
    if (expr.op == "+") value = a + b;
    else if (expr.op == "-") value = a - b;
    else if (expr.op == "*") value = a * b;
    else return std::nullopt;
    if (value < -99999999 || value > 99999999) return std::nullopt;
    result[d] = static_cast<int>(value);
  }
  return result;
}

bool matches_source_fraction(const V2Statement& statement, const std::string& source) {
  if (statement.kind != "v2_assign" || identifier_target(statement) != source ||
      !statement.expr.has_value()) {
    return false;
  }
  const std::optional<Expression> expression =
      parse_expression_safe(*statement.expr, statement.line);
  return expression.has_value() && call_has_identifier_arg(*expression, "frac", source);
}

bool matches_unit_step(const V2Statement& statement, const std::string& counter,
                       bool ascending = false) {
  if (statement.kind != "v2_update" || identifier_target(statement) != counter ||
      statement.op != (ascending ? "+=" : "-=") || !statement.expr.has_value()) {
    return false;
  }
  const std::optional<Expression> expression =
      parse_expression_safe(*statement.expr, statement.line);
  return expression.has_value() && expression_is_number(*expression, 1.0);
}

bool expression_reads_name(const Expression& expression, const std::string& name) {
  if (expression.kind == "identifier")
    return expression.name == name;
  if (expression.kind == "indexed" && expression.base == name)
    return true;
  if (expression.index != nullptr && expression_reads_name(*expression.index, name))
    return true;
  if (expression.expr != nullptr && expression_reads_name(*expression.expr, name))
    return true;
  if (expression.left != nullptr && expression_reads_name(*expression.left, name))
    return true;
  if (expression.right != nullptr && expression_reads_name(*expression.right, name))
    return true;
  return std::any_of(expression.args.begin(), expression.args.end(),
                     [&](const Expression& arg) { return expression_reads_name(arg, name); });
}

bool expression_text_reads_name(const std::string& text, int line, const std::string& name) {
  const std::optional<Expression> expression = parse_expression_safe(text, line);
  return !expression.has_value() || expression_reads_name(*expression, name);
}

bool statement_reads_name(const V2Statement& statement, const std::string& name,
                          const std::set<const V2Statement*>& excluded) {
  if (excluded.contains(&statement))
    return false;
  if (statement.kind == "v2_raw")
    return true;
  if (statement.expr.has_value() &&
      expression_text_reads_name(*statement.expr, statement.line, name)) {
    return true;
  }
  if (statement.target.has_value()) {
    const bool target_is_write = statement.kind == "v2_assign" || statement.kind == "v2_read";
    if (!target_is_write && expression_text_reads_name(*statement.target, statement.line, name))
      return true;
    if (target_is_write) {
      const std::optional<Expression> target =
          parse_expression_safe(*statement.target, statement.line);
      if (!target.has_value() || (target->kind == "indexed" && expression_reads_name(*target, name)))
        return true;
    }
  }
  for (const std::string& arg : statement.args) {
    if (expression_text_reads_name(arg, statement.line, name))
      return true;
  }
  if (statement.predicate.has_value()) {
    const V2Predicate& predicate = *statement.predicate;
    if ((!predicate.left.empty() &&
         expression_text_reads_name(predicate.left, statement.line, name)) ||
        (!predicate.right.empty() &&
         expression_text_reads_name(predicate.right, statement.line, name)) ||
        (!predicate.item.empty() &&
         expression_text_reads_name(predicate.item, statement.line, name)) ||
        predicate.collection == name) {
      return true;
    }
  }
  if (statement.items.has_value()) {
    for (const DisplayItem& item : *statement.items) {
      if (item.name == name ||
          (item.expr.has_value() && expression_reads_name(*item.expr, name))) {
        return true;
      }
    }
  }
  for (const V2RawInput& input : statement.inputs) {
    if (expression_text_reads_name(input.expr, input.line, name))
      return true;
  }
  auto block_reads = [&](const std::vector<V2Statement>& body) {
    return std::any_of(body.begin(), body.end(), [&](const V2Statement& child) {
      return statement_reads_name(child, name, excluded);
    });
  };
  if (block_reads(statement.body) || block_reads(statement.then_body) ||
      block_reads(statement.else_body)) {
    return true;
  }
  for (const V2MatchCase& match_case : statement.cases) {
    if (match_case.action != nullptr && statement_reads_name(*match_case.action, name, excluded))
      return true;
  }
  return statement.otherwise != nullptr &&
         statement_reads_name(*statement.otherwise, name, excluded);
}

bool program_reads_name_outside(const V2Program& program, const std::string& name,
                                const std::set<const V2Statement*>& excluded) {
  const auto block_reads = [&](const std::vector<V2Statement>& body) {
    return std::any_of(body.begin(), body.end(), [&](const V2Statement& statement) {
      return statement_reads_name(statement, name, excluded);
    });
  };
  if (block_reads(program.body))
    return true;
  return std::any_of(program.rules.begin(), program.rules.end(),
                     [&](const V2Rule& rule) { return block_reads(rule.body); });
}

struct PackedBcdPopcountMatch {
  std::size_t source_index = 0;
  std::string source;
  std::string accumulator;
  std::string counter;
  std::string digit;
  std::string half;
  int digits = 0;
  int line = 0;
};

std::optional<PackedBcdPopcountMatch>
match_packed_bcd_popcount(const V2Program& program, const V2Statement& source_init,
                          const V2Statement& accumulator_init,
                          const V2Statement& counter_init, const V2Statement& loop);

std::string expression_key(const Expression& expression) {
  std::string result = expression.kind + "{" + expression.raw + "|" + expression.text + "|" +
                       expression.name + "|" + expression.base + "|" + expression.op + "|" +
                       expression.callee;
  if (expression.field.has_value())
    result += "|field=" + *expression.field;
  const auto append = [&](const char* label, const ExpressionPtr& child) {
    if (child != nullptr)
      result += std::string("|") + label + "=" + expression_key(*child);
  };
  append("index", expression.index);
  append("expr", expression.expr);
  append("left", expression.left);
  append("right", expression.right);
  for (const Expression& arg : expression.args)
    result += "|arg=" + expression_key(arg);
  return result + "}";
}

bool expression_same(const Expression& left, const Expression& right) {
  return expression_key(left) == expression_key(right);
}

std::optional<std::string> simple_expression_text(const Expression& expression) {
  if (expression.kind == "identifier")
    return expression.name;
  if (expression.kind == "number")
    return expression.raw.empty() ? expression.text : expression.raw;
  return std::nullopt;
}

bool call_named(const Expression& expression, const std::string& name, std::size_t arity) {
  return expression.kind == "call" && expression.callee == name &&
         expression.args.size() == arity;
}

bool binary_named(const Expression& expression, const std::string& op) {
  return expression.kind == "binary" && expression.op == op && expression.left != nullptr &&
         expression.right != nullptr;
}

const V2StateField* state_field(const V2Program& program, const std::string& name) {
  const auto found = std::find_if(program.state.begin(), program.state.end(),
                                  [&](const V2StateField& field) { return field.name == name; });
  return found == program.state.end() ? nullptr : &*found;
}

bool state_range_is(const V2Program& program, const std::string& name, int min, int max) {
  const V2StateField* field = state_field(program, name);
  return field != nullptr && field->min == min && field->max == max;
}

bool state_is_packed(const V2Program& program, const std::string& name) {
  const V2StateField* field = state_field(program, name);
  return field != nullptr && field->type == "packed";
}

bool state_bank_is(const V2Program& program, const std::string& name, int min, int max) {
  const V2StateField* field = state_field(program, name);
  return field != nullptr && field->type == "packed" && field->bank.has_value() &&
         field->bank->min == min && field->bank->max == max;
}

bool compare_loop_bound(const V2Statement& loop, const std::string& counter,
                        const std::string& op, int bound) {
  if (loop.kind != "v2_while" || loop.negated || !loop.predicate.has_value())
    return false;
  const V2Predicate& predicate = *loop.predicate;
  const std::optional<Expression> left = parse_expression_safe(predicate.left, loop.line);
  const std::optional<Expression> right = parse_expression_safe(predicate.right, loop.line);
  return predicate.kind == "v2_compare" && predicate.op == op && left.has_value() &&
         right.has_value() && expression_is_identifier(*left, counter) &&
         expression_is_number(*right, bound);
}

struct PackedHammingKernel {
  std::size_t source_index = 0;
  std::string rule;
  std::string parameter;
  std::string sample;
  std::string mask;
  std::string accumulator;
  std::string counter;
  std::string digit;
  std::string half;
  int digits = 0;
  int divisor = 0;
  int bias = 0;
  int line = 0;
};

std::optional<PackedHammingKernel> match_hamming_kernel(const V2Program& program,
                                                       const V2Rule& rule) {
  if (rule.params.size() != 1U || rule.body.size() != 5U)
    return std::nullopt;
  const std::optional<PackedBcdPopcountMatch> fold = match_packed_bcd_popcount(
      program, rule.body.at(0), rule.body.at(1), rule.body.at(2), rule.body.at(3));
  if (!fold || fold->digit.empty() || fold->half.empty() ||
      fold->source != rule.params.front() ||
      program_reads_name_outside(program, fold->accumulator,
                                 {&rule.body.at(3), &rule.body.back()}))
    return std::nullopt;

  const V2Statement& ret = rule.body.back();
  if (ret.kind != "v2_return" || !ret.expr.has_value())
    return std::nullopt;
  const std::optional<Expression> return_expression = parse_expression_safe(*ret.expr, ret.line);
  if (!return_expression.has_value() || !call_named(*return_expression, "int", 1U) ||
      !binary_named(return_expression->args.front(), "/")) {
    return std::nullopt;
  }
  const Expression& quotient = return_expression->args.front();
  const Expression* numerator = quotient.left.get();
  double bias_value = 0.0;
  if (!expression_is_identifier(*numerator, fold->accumulator)) {
    if (!binary_named(*numerator, "+"))
      return std::nullopt;
    const Expression* bias_expression = nullptr;
    if (expression_is_identifier(*numerator->left, fold->accumulator))
      bias_expression = numerator->right.get();
    else if (expression_is_identifier(*numerator->right, fold->accumulator))
      bias_expression = numerator->left.get();
    if (bias_expression == nullptr)
      return std::nullopt;
    const std::optional<double> matched_bias = number_value(*bias_expression);
    if (!matched_bias.has_value())
      return std::nullopt;
    bias_value = *matched_bias;
  }
  const std::optional<double> divisor_value = number_value(*quotient.right);
  const double bit_count = kPackedBcdLaneBits * fold->digits;
  const double effective_divisor = divisor_value.value_or(0.0) - bias_value;
  // The final K[x] lowering is a single bit only when the quotient cannot
  // reach two.  Requiring the effective threshold (divisor - bias) to be a
  // strict majority of all reachable bits proves that bound as well as the
  // original packed-Hamming threshold interpretation.
  if (!divisor_value.has_value() || std::floor(*divisor_value) != *divisor_value ||
      std::floor(bias_value) != bias_value || bias_value < 0.0 || bias_value > bit_count ||
      effective_divisor <= bit_count / 2.0 || effective_divisor > bit_count) {
    return std::nullopt;
  }

  const auto& source_init = rule.body.at(fold->source_index);
  const auto source_expression = parse_expression_safe(*source_init.expr, source_init.line);
  if (!source_expression.has_value() || !call_named(*source_expression, "frac", 1U))
    return std::nullopt;
  const Expression& masked = source_expression->args.front();
  if (!call_named(masked, "bit_and", 2U))
    return std::nullopt;
  const Expression* xor_expression = nullptr;
  const Expression* mask_expression = nullptr;
  if (call_named(masked.args.at(0), "bit_xor", 2U)) {
    xor_expression = &masked.args.at(0);
    mask_expression = &masked.args.at(1);
  } else if (call_named(masked.args.at(1), "bit_xor", 2U)) {
    xor_expression = &masked.args.at(1);
    mask_expression = &masked.args.at(0);
  }
  if (xor_expression == nullptr || !expression_is_seven_mask(program, *mask_expression,
                                                              fold->digits)) {
    return std::nullopt;
  }
  const Expression* sample = nullptr;
  if (expression_is_identifier(xor_expression->args.at(0), rule.params.front()))
    sample = &xor_expression->args.at(1);
  else if (expression_is_identifier(xor_expression->args.at(1), rule.params.front()))
    sample = &xor_expression->args.at(0);
  const std::optional<std::string> sample_text =
      sample == nullptr ? std::nullopt : simple_expression_text(*sample);
  const std::optional<std::string> mask_text = simple_expression_text(*mask_expression);
  if (!sample_text.has_value() || !mask_text.has_value() ||
      !state_is_packed(program, *sample_text)) {
    return std::nullopt;
  }

  return PackedHammingKernel{
      .source_index = fold->source_index,
      .rule = rule.name,
      .parameter = rule.params.front(),
      .sample = *sample_text,
      .mask = *mask_text,
      .accumulator = fold->accumulator,
      .counter = fold->counter,
      .digit = fold->digit,
      .half = fold->half,
      .digits = fold->digits,
      .divisor = static_cast<int>(*divisor_value),
      .bias = static_cast<int>(bias_value),
      .line = fold->line,
  };
}

bool indexed_bank_expression(const Expression& expression, std::string& base,
                             std::string& index) {
  if (expression.kind != "indexed" || expression.index == nullptr ||
      expression.index->kind != "identifier") {
    return false;
  }
  base = expression.base;
  index = expression.index->name;
  return true;
}

std::string indexed_text(const std::string& base, const std::string& index) {
  return base + "[" + index + "]";
}

bool match_horner_term(const Expression& expression, const std::string& target,
                       const PackedHammingKernel& kernel, std::string& bank,
                       std::string& index) {
  if (!binary_named(expression, "+"))
    return false;
  const Expression* product = expression.left.get();
  const Expression* call = expression.right.get();
  if (!call_named(*call, kernel.rule, 1U)) {
    product = expression.right.get();
    call = expression.left.get();
  }
  if (!call_named(*call, kernel.rule, 1U))
    return false;
  const auto same = [&](const Expression& e) { return expression_is_identifier(e, target); };
  const bool doubled =
      (binary_named(*product, "*") &&
       ((same(*product->left) && expression_is_number(*product->right, 2.0)) ||
        (same(*product->right) && expression_is_number(*product->left, 2.0)))) ||
      (binary_named(*product, "+") && same(*product->left) && same(*product->right));
  return doubled && indexed_bank_expression(call->args.front(), bank, index);
}

// FL0 counts down regardless of the source direction. A later loop may reuse
// the index if it initializes it independently, but a read of the exit value
// must keep the original loop.
bool private_loop_counter(const V2Program& program, const std::vector<V2Statement>& statements,
                          const std::string& counter) {
  std::set<const V2Statement*> independent;
  for (std::size_t i = 0; i < statements.size(); ++i) {
    const auto& statement = statements.at(i);
    if (statement.kind == kPackedBcdHornerThresholdStatement &&
        statement.args.at(1) == counter) {
      independent.insert(&statement);
    } else if (i > 0 && statement.kind == "v2_while" &&
               identifier_target(statements.at(i - 1U)) == counter &&
               integer_assignment(statements.at(i - 1U))) {
      independent.insert(&statement);
    }
  }
  return !program_reads_name_outside(program, counter, independent);
}

bool rewrite_horner_block(V2Program& program, std::vector<V2Statement>& statements,
                          const PackedHammingKernel& kernel,
                          std::vector<OptimizationReport>& optimizations) {
  bool rewritten = false;
  for (std::size_t index = 0; index < statements.size(); ++index) {
    if (index + 2U < statements.size()) {
      const std::optional<std::string> target = identifier_target(statements.at(index));
      const std::optional<std::string> counter = identifier_target(statements.at(index + 1U));
      const std::optional<int> start = integer_assignment(statements.at(index + 1U));
      const V2Statement& loop = statements.at(index + 2U);
      const bool ascending = start == 1 && loop.predicate && loop.predicate->op == "<=";
      if (target && counter && start && *target != *counter && *target != kernel.sample &&
          integer_assignment(statements.at(index)) == 0 && loop.body.size() == 2U &&
          matches_unit_step(loop.body.back(), *counter, ascending) &&
          loop.body.front().kind == "v2_assign" &&
          identifier_target(loop.body.front()) == target && loop.body.front().expr.has_value()) {
        const std::optional<Expression> recurrence =
            parse_expression_safe(*loop.body.front().expr, loop.body.front().line);
        std::string bank;
        std::string call_index;
        if (recurrence.has_value() &&
            match_horner_term(*recurrence, *target, kernel, bank, call_index) &&
            call_index == *counter) {
          const auto* field = state_field(program, bank);
          if (!field || !field->bank)
            continue;
          const int iterations = field->bank->max;
          if (iterations < 1 || iterations > kPackedBcdLaneBits || !state_bank_is(program, bank, 1, iterations) ||
              *start != (ascending ? 1 : iterations) ||
              !compare_loop_bound(loop, *counter, ascending ? "<=" : ">=",
                                  ascending ? iterations : 1) ||
              !private_loop_counter(program, statements, *counter))
            continue;
          const int loop_line = loop.line;
          V2Statement packed{
              .kind = kPackedBcdHornerThresholdStatement,
              .target = *target,
              .expr = kernel.mask,
              .op = ascending ? "ascending" : "descending",
              .args = {*target,
                       *counter,
                       indexed_text(bank, *counter),
                       kernel.sample,
                       std::to_string(kernel.digits),
                       std::to_string(kernel.divisor),
                       packed_bcd_plane_mask(),
                       kernel.counter,
                       std::to_string(iterations),
                       kernel.accumulator,
                       "0",
                       std::to_string(kernel.bias)},
              .line = loop.line,
          };
          statements.at(index) = std::move(packed);
          statements.erase(statements.begin() + static_cast<std::ptrdiff_t>(index + 1U),
                           statements.begin() + static_cast<std::ptrdiff_t>(index + 3U));
          optimizations.push_back(OptimizationReport{
              .name = "packed-bcd-horner-threshold-loop",
              .detail = "Lowered a " + std::to_string(iterations) +
                        "-term indexed Horner recurrence through a proved packed-BCD "
                        "popcount threshold at line " + std::to_string(loop_line) + ".",
          });
          rewritten = true;
          continue;
        }
      }
    }
    V2Statement& statement = statements.at(index);
    rewritten = rewrite_horner_block(program, statement.body, kernel, optimizations) || rewritten;
    rewritten = rewrite_horner_block(program, statement.then_body, kernel, optimizations) ||
                rewritten;
    rewritten = rewrite_horner_block(program, statement.else_body, kernel, optimizations) ||
                rewritten;
  }
  return rewritten;
}

// K logical operations skip the leading mantissa digit. Only arithmetic
// extraction from a bounded integer proves a scalar bit. In particular,
// bit_and(value, selector) / selector does not implement this operation.
const Expression* scalar_bit_value(const Expression& expression, const std::string& selector) {
  if (!binary_named(expression, "%") || !expression_is_number(*expression.right, 2.0) ||
      !call_named(*expression.left, "int", 1U))
    return nullptr;
  const Expression& quotient = expression.left->args.front();
  if (!binary_named(quotient, "/") || !expression_is_identifier(*quotient.right, selector) ||
      quotient.left->kind != "identifier")
    return nullptr;
  return quotient.left.get();
}

const Expression* other_call_argument(const Expression& call, const std::string& callee,
                                      const Expression& expected) {
  if (!call_named(call, callee, 2U))
    return nullptr;
  if (expression_same(call.args.front(), expected))
    return &call.args.back();
  if (expression_same(call.args.back(), expected))
    return &call.args.front();
  return nullptr;
}

bool packed_program_mentions_identifier_outside(
    const V2Program& program, const std::string& identifier,
    const std::vector<const V2Statement*>& ignored);

bool random_octet_mask(const Expression& expression) {
  if (!binary_named(expression, "+"))
    return false;
  return (expression_is_number(*expression.left, 8.0) &&
          call_named(*expression.right, "random", 0U)) ||
         (expression_is_number(*expression.right, 8.0) &&
          call_named(*expression.left, "random", 0U));
}

struct OneHotUpdateMatch {
  std::string bank;
  std::string index;
  std::string sample;
  std::string desired;
  std::string observed;
  std::string full;
  std::string mask_op;
  std::optional<std::string> literal_mask;
  int iterations = 0;
};

std::optional<OneHotUpdateMatch> match_one_hot_update(const V2Program& program,
                                                       const V2Statement& selector_init,
                                                       const V2Statement& index_init,
                                                       const V2Statement& loop,
                                                       const PackedHammingKernel& kernel) {
  const std::optional<std::string> selector = identifier_target(selector_init);
  const std::optional<std::string> index = identifier_target(index_init);
  const std::optional<int> iterations = integer_assignment(index_init);
  if (!selector || !index || selector == index || !iterations || *iterations < 1 ||
      *iterations > kPackedBcdLaneBits || integer_assignment(selector_init) != 1 ||
      !compare_loop_bound(loop, *index, ">=", 1))
    return std::nullopt;

  // Resolve named flags by their uses. The indexed store must precede both
  // induction steps, but neither the flags nor those steps need a fixed order.
  std::map<std::string, const V2Statement*> bindings;
  const V2Statement* materialized = nullptr;
  const V2Statement* indexed_store = nullptr;
  const V2Statement* advance = nullptr;
  bool decremented = false;
  for (const auto& step : loop.body) {
    const auto name = identifier_target(step);
    if (indexed_store) {
      if (!decremented && matches_unit_step(step, *index))
        decremented = true;
      else if (!advance && name == selector)
        advance = &step;
      else
        return std::nullopt;
    } else if (step.kind != "v2_assign" || !step.expr || !step.target) {
      return std::nullopt;
    } else if (!name) {
      indexed_store = &step;
    } else if (materialized || name == selector || name == index) {
      return std::nullopt;
    } else if (state_is_packed(program, *name)) {
      materialized = &step;
    } else {
      const auto* field = state_field(program, *name);
      if (!field || field->type != "flag" || !bindings.emplace(*name, &step).second ||
          packed_program_mentions_identifier_outside(program, *name, {&loop}))
        return std::nullopt;
    }
  }
  if (!indexed_store || !advance || !decremented) return std::nullopt;
  const auto& selector_update = *advance;
  if (selector_update.kind != "v2_update" || identifier_target(selector_update) != selector ||
      selector_update.op != "*=" || !selector_update.expr)
    return std::nullopt;
  const auto factor = parse_expression_safe(*selector_update.expr, selector_update.line);
  if (!factor || !expression_is_number(*factor, 2.0) ||
      packed_program_mentions_identifier_outside(program, *selector, {&selector_init, &loop}))
    return std::nullopt;

  const V2Statement& update = *indexed_store;
  if (update.kind != "v2_assign" || !update.target || !update.expr)
    return std::nullopt;
  const std::optional<Expression> target = parse_expression_safe(*update.target, update.line);
  const std::optional<Expression> rhs = parse_expression_safe(*update.expr, update.line);
  if (!target.has_value() || !rhs.has_value())
    return std::nullopt;
  std::string bank;
  std::string target_index;
  if (!indexed_bank_expression(*target, bank, target_index) || target_index != *index ||
      !state_bank_is(program, bank, 1, *iterations))
    return std::nullopt;

  const Expression* change = other_call_argument(*rhs, "bit_xor", *target);
  if (change == nullptr || !call_named(*change, "bit_and", 2U))
    return std::nullopt;

  std::optional<Expression> correction;
  std::string mask_op = "random";
  std::optional<std::string> literal_mask;
  const Expression* gated = nullptr;
  if (materialized) {
    const V2Statement& assign = *materialized;
    const auto temp = identifier_target(assign);
    if (assign.kind != "v2_assign" || !temp || !assign.expr || !state_is_packed(program, *temp) ||
        packed_program_mentions_identifier_outside(program, *temp, {&loop}))
      return std::nullopt;
    const auto& args = change->args;
    const auto& mask = expression_is_identifier(args.front(), *temp) ? args.back() : args.front();
    if ((!expression_is_identifier(args.front(), *temp) &&
         !expression_is_identifier(args.back(), *temp)) ||
        !call_has_identifier_arg(mask, mask.callee, *temp))
      return std::nullopt;
    if (mask.callee == "sin" || mask.callee == "cos") {
      mask_op = mask.callee;
    } else {
      // The argument is a plain read. A unary function consisting solely of
      // a literal return supplies a fixed mask, even if it shadows a builtin.
      const auto rule = std::find_if(program.rules.begin(), program.rules.end(),
                                     [&](const auto& r) { return r.name == mask.callee; });
      if (rule == program.rules.end() || rule->params.size() != 1 || rule->body.size() != 1 ||
          rule->body.front().kind != "v2_return" || !rule->body.front().expr)
        return std::nullopt;
      const auto value = parse_expression_safe(*rule->body.front().expr, rule->line);
      if (!value || !number_value(*value))
        return std::nullopt;
      mask_op = "literal";
      literal_mask = expression_source(*value);
    }
    correction = parse_expression_safe(*assign.expr, assign.line);
    if (!correction || expression_reads_name(*correction, *temp))
      return std::nullopt;
    gated = &*correction;
  } else if (random_octet_mask(change->args.front())) {
    gated = &change->args.back();
  } else if (random_octet_mask(change->args.back())) {
    gated = &change->args.front();
  }
  if (gated == nullptr || !call_named(*gated, "bit_and", 2U))
    return std::nullopt;

  // (sample XOR bank[i] XOR (full * wanted_bit)) AND
  // (full * (wanted_bit != observed_bit)). The split takes the low bit
  // first, so the descending bank index must pair with a doubling selector.
  const Expression& adjusted = gated->args.front();
  const Expression& mismatch = gated->args.back();
  if (!call_named(adjusted, "bit_xor", 2U) || !binary_named(mismatch, "*") ||
      !binary_named(*mismatch.right, "!="))
    return std::nullopt;
  const Expression* sample = other_call_argument(adjusted.args.front(), "bit_xor", *target);
  const Expression& desired = adjusted.args.back();
  if (!sample || !expression_is_identifier(*sample, kernel.sample) ||
      !binary_named(desired, "*") || !expression_same(*desired.left, *mismatch.left) ||
      !expression_same(*desired.right, *mismatch.right->left))
    return std::nullopt;
  const auto full = resolved_const_expression(program, *desired.left);
  const auto full_text = simple_expression_text(*desired.left);
  std::set<std::string> used;
  const auto bit_expression = [&](const Expression& bit) -> std::optional<Expression> {
    if (bit.kind != "identifier") return bit;
    const auto it = bindings.find(bit.name);
    if (it == bindings.end()) return std::nullopt;
    used.insert(bit.name);
    const auto& binding = *it->second;
    return parse_expression_safe(*binding.expr, binding.line);
  };
  const auto wanted_bit = bit_expression(*desired.right);
  const auto observed_bit = bit_expression(*mismatch.right->right);
  if (!wanted_bit || !observed_bit || used.size() != bindings.size())
    return std::nullopt;
  const Expression* wanted = scalar_bit_value(*wanted_bit, *selector);
  const Expression* observed = scalar_bit_value(*observed_bit, *selector);
  if (!full || !full_text || !wanted || !observed ||
      !expression_is_number(*full, repeated_seven_mask_value(kPackedBcdPayloadDigits, true)) ||
      !state_range_is(program, observed->name, 0, (1 << *iterations) - 1))
    return std::nullopt;
  std::set<std::string> operands{wanted->name, observed->name, *index, *selector, kernel.counter,
                                 kernel.digit, kernel.half, kernel.sample};
  if (operands.size() != 8U) return std::nullopt;
  for (const auto& name : used)
    if (!operands.insert(name).second) return std::nullopt;

  return OneHotUpdateMatch{
      .bank = bank,
      .index = *index,
      .sample = kernel.sample,
      .desired = wanted->name,
      .observed = observed->name,
      .full = *full_text,
      .mask_op = mask_op,
      .literal_mask = literal_mask,
      .iterations = *iterations,
  };
}

struct BinaryScoreTerms {
  std::string reward;
  std::string offset;
};

std::optional<std::string> match_binary_score(const V2Statement& statement,
                                              const OneHotUpdateMatch& update,
                                              BinaryScoreTerms& terms) {
  if (statement.kind != "v2_update" || statement.op != "+=" || !statement.expr)
    return std::nullopt;
  const auto target = identifier_target(statement);
  const auto expression = parse_expression_safe(*statement.expr, statement.line);
  if (!target || target == update.desired || target == update.observed || target == update.sample ||
      !expression || !binary_named(*expression, "-") || !binary_named(*expression->left, "*"))
    return std::nullopt;
  const auto& product = *expression->left;
  const bool literal_first = product.left->kind == "number";
  const auto factor = number_value(literal_first ? *product.left : *product.right);
  const auto offset = number_value(*expression->right);
  // K max preserves zero; every nonzero fraction is strictly below any
  // positive integral reward. Neither term depends on the bank width.
  if (!factor || !offset || *factor < 1 || *factor > 99999999 || *offset < 0 ||
      *offset > 99999999 || *factor != std::trunc(*factor) || *offset != std::trunc(*offset))
    return std::nullopt;
  terms = {std::to_string(static_cast<int>(*factor)), std::to_string(static_cast<int>(*offset))};
  const auto* magnitude = literal_first ? product.right.get() : product.left.get();
  const Expression* difference = magnitude;
  if (call_named(*magnitude, "abs", 1U) && call_named(magnitude->args.front(), "sign", 1U) &&
      binary_named(magnitude->args.front().args.front(), "-")) {
    difference = &magnitude->args.front().args.front();
  } else if (!binary_named(*magnitude, "!=")) {
    return std::nullopt;
  }
  const bool same_order = expression_is_identifier(*difference->left, update.desired) &&
                          expression_is_identifier(*difference->right, update.observed);
  const bool reverse_order = expression_is_identifier(*difference->right, update.desired) &&
                             expression_is_identifier(*difference->left, update.observed);
  return same_order || reverse_order ? target : std::nullopt;
}

bool packed_expression_mentions_identifier(const Expression& expression,
                                           const std::string& identifier) {
  if (expression.kind == "identifier" && expression.name == identifier)
    return true;
  for (const ExpressionPtr& child :
       {expression.index, expression.expr, expression.left, expression.right}) {
    if (child != nullptr && packed_expression_mentions_identifier(*child, identifier))
      return true;
  }
  return std::any_of(expression.args.begin(), expression.args.end(),
                     [&](const Expression& argument) {
                       return packed_expression_mentions_identifier(argument, identifier);
                     });
}

bool packed_text_contains_identifier_token(const std::string& text,
                                           const std::string& identifier) {
  const auto identifier_character = [](char value) {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           (value >= '0' && value <= '9') || value == '_';
  };
  for (std::size_t offset = text.find(identifier); offset != std::string::npos;
       offset = text.find(identifier, offset + 1U)) {
    const bool left_boundary = offset == 0U || !identifier_character(text.at(offset - 1U));
    const std::size_t end = offset + identifier.size();
    const bool right_boundary = end == text.size() || !identifier_character(text.at(end));
    if (left_boundary && right_boundary)
      return true;
  }
  return false;
}

bool packed_text_mentions_identifier(const std::string& text, int line,
                                     const std::string& identifier) {
  if (text.empty())
    return false;
  const std::optional<Expression> expression = parse_expression_safe(text, line);
  return expression.has_value()
             ? packed_expression_mentions_identifier(*expression, identifier)
             : packed_text_contains_identifier_token(text, identifier);
}

bool packed_statement_mentions_identifier(
    const V2Statement& statement, const std::string& identifier,
    const std::vector<const V2Statement*>& ignored) {
  if (std::find(ignored.begin(), ignored.end(), &statement) != ignored.end())
    return false;
  const auto text_mentions = [&](const std::string& text) {
    return packed_text_mentions_identifier(text, statement.line, identifier);
  };
  if ((statement.target.has_value() && text_mentions(*statement.target)) ||
      (statement.expr.has_value() && text_mentions(*statement.expr)) ||
      std::any_of(statement.args.begin(), statement.args.end(), text_mentions)) {
    return true;
  }
  if (statement.predicate.has_value()) {
    const V2Predicate& predicate = *statement.predicate;
    if (text_mentions(predicate.left) || text_mentions(predicate.right) ||
        text_mentions(predicate.collection) || text_mentions(predicate.item)) {
      return true;
    }
  }
  if (statement.items.has_value()) {
    for (const DisplayItem& item : *statement.items) {
      if (item.name == identifier ||
          (item.expr && packed_expression_mentions_identifier(*item.expr, identifier))) {
        return true;
      }
    }
  }
  for (const V2RawInput& input : statement.inputs) {
    if (packed_text_mentions_identifier(input.expr, input.line, identifier))
      return true;
  }
  for (const V2RawOutput& output : statement.outputs) {
    if (packed_text_mentions_identifier(output.target, output.line, identifier))
      return true;
  }
  if (std::find(statement.clobbers.begin(), statement.clobbers.end(), identifier) !=
          statement.clobbers.end() ||
      std::find(statement.preserves.begin(), statement.preserves.end(), identifier) !=
          statement.preserves.end()) {
    return true;
  }
  for (const RawBlockLine& raw_line : statement.lines) {
    if (packed_text_contains_identifier_token(raw_line.text, identifier))
      return true;
  }
  const auto block_mentions = [&](const std::vector<V2Statement>& block) {
    return std::any_of(block.begin(), block.end(), [&](const V2Statement& child) {
      return packed_statement_mentions_identifier(child, identifier, ignored);
    });
  };
  if (block_mentions(statement.body) || block_mentions(statement.then_body) ||
      block_mentions(statement.else_body)) {
    return true;
  }
  for (const V2MatchCase& match_case : statement.cases) {
    if (std::any_of(match_case.values.begin(), match_case.values.end(), text_mentions) ||
        (match_case.action != nullptr &&
         packed_statement_mentions_identifier(*match_case.action, identifier, ignored))) {
      return true;
    }
  }
  return statement.otherwise != nullptr &&
         packed_statement_mentions_identifier(*statement.otherwise, identifier, ignored);
}

bool packed_program_mentions_identifier_outside(
    const V2Program& program, const std::string& identifier,
    const std::vector<const V2Statement*>& ignored) {
  for (const V2Const& constant : program.consts) {
    if (packed_text_mentions_identifier(constant.expr, constant.line, identifier))
      return true;
  }
  for (const V2StateField& field : program.state) {
    if ((field.initial.has_value() &&
         packed_text_mentions_identifier(*field.initial, field.line, identifier)) ||
        (field.initial_stack.has_value() &&
         packed_text_contains_identifier_token(*field.initial_stack, identifier))) {
      return true;
    }
  }
  const auto block_mentions = [&](const std::vector<V2Statement>& block) {
    return std::any_of(block.begin(), block.end(), [&](const V2Statement& statement) {
      return packed_statement_mentions_identifier(statement, identifier, ignored);
    });
  };
  if (block_mentions(program.body))
    return true;
  return std::any_of(program.rules.begin(), program.rules.end(), [&](const V2Rule& rule) {
    return block_mentions(rule.body);
  });
}

struct EncodedInputSite {
  std::size_t position;
  std::optional<std::string> saved_observation;
};

std::optional<EncodedInputSite> encoded_input_site(
    const V2Program& program, const std::vector<V2Statement>& statements,
    std::size_t index, const OneHotUpdateMatch& update, bool reduce_digit) {
  if (index < 2U) return std::nullopt;
  std::size_t pos = index - 1U;
  // An adjacent copy can be made while the observed value is in X, before
  // adding the anchor. Its only reader must be the preceding display.
  std::optional<std::string> saved;
  const auto& copy = statements.at(pos - 1U);
  if (copy.kind == "v2_assign" && copy.expr == update.observed) {
    saved = identifier_target(copy);
    if (!saved || !state_range_is(program, *saved, 0, (1 << update.iterations) - 1))
      return std::nullopt;
    --pos;
  }
  const V2Statement* reduction = nullptr;
  if (reduce_digit) {
    if (!pos) return std::nullopt;
    reduction = &statements.at(--pos);
    if (reduction->kind != "v2_assign" || identifier_target(*reduction) != update.desired ||
        !reduction->expr)
      return std::nullopt;
    const auto expr = parse_expression_safe(*reduction->expr, reduction->line);
    if (!expr || !binary_named(*expr, "%") ||
        !expression_is_identifier(*expr->left, update.desired) ||
        !expression_is_number(*expr->right, 8))
      return std::nullopt;
  }
  if (!saved && !reduction) {
    while (pos && statements.at(pos - 1U).kind == "v2_show") --pos;
  }
  if (pos == 0) return std::nullopt;
  const auto& entered = statements.at(--pos);
  if (entered.kind != "v2_assign" || identifier_target(entered) != update.desired || !entered.expr)
    return std::nullopt;
  if (saved) {
    if (!pos) return std::nullopt;
    const auto& show = statements.at(pos - 1U);
    if (show.kind != "v2_show" || !show.items || show.items->size() != 1U ||
        show.items->front().name != *saved || show.items->front().expr ||
        packed_program_mentions_identifier_outside(program, *saved, {&copy, &show}))
      return std::nullopt;
  }
  const auto input = parse_expression_safe(*entered.expr, entered.line);
  if (!input || !call_named(*input, "entered", 2U) ||
      !expression_is_number(input->args.front(), 0) ||
      !expression_is_number(input->args.back(), reduce_digit ? 9 : (1 << update.iterations) - 1))
    return std::nullopt;
  if (packed_program_mentions_identifier_outside(
          program, update.desired, {&entered, reduction, &statements.at(index - 1U),
                                    &statements.at(index + 2U), &statements.at(index + 3U)}))
    return std::nullopt;
  return EncodedInputSite{pos, saved};
}

bool initialized_to(const V2Program& program, const std::optional<std::string>& initial, int value) {
  if (!initial) return false;
  const auto expression = parse_expression_safe(*initial, 0);
  if (!expression) return false;
  const auto resolved = resolved_const_expression(program, *expression);
  return resolved && number_value(*resolved) == value;
}

bool match_history_prepend(const V2Statement& statement, const OneHotUpdateMatch& update) {
  if (statement.kind != "v2_assign" || identifier_target(statement) != update.sample ||
      !statement.expr)
    return false;
  const auto expression = parse_expression_safe(*statement.expr, statement.line);
  const auto full = parse_expression_safe(update.full, statement.line);
  if (!expression || !full || !call_named(*expression, "bit_or", 2U))
    return false;
  const Expression& shifted = expression->args.front();
  const Expression& encoded = expression->args.back();
  if (!binary_named(shifted, "+") || !expression_is_number(*shifted.right, 2.0) ||
      !call_named(*shifted.left, "bit_and", 2U) ||
      !expression_is_identifier(shifted.left->args.front(), update.sample))
    return false;
  const Expression& mask = shifted.left->args.back();
  return call_named(mask, "frac", 1U) && expression_same(mask.args.front(), *full) &&
         binary_named(encoded, "+") && expression_is_number(*encoded.left, 10.0) &&
         expression_is_identifier(*encoded.right, update.desired);
}

bool rewrite_one_hot_block(V2Program& program, std::vector<V2Statement>& statements,
                           const PackedHammingKernel& kernel,
                           std::vector<OptimizationReport>& optimizations) {
  bool rewritten = false;
  for (std::size_t index = 0; index < statements.size(); ++index) {
    if (index + 2U < statements.size()) {
      const std::optional<OneHotUpdateMatch> update = match_one_hot_update(
          program, statements.at(index), statements.at(index + 1U), statements.at(index + 2U),
          kernel);
      if (update && private_loop_counter(program, statements, update->index)) {
        BinaryScoreTerms terms;
        const auto score = index > 0 ? match_binary_score(statements.at(index - 1U), *update, terms)
                                     : std::nullopt;
        // For a decimal digit d, (10 + d) AND 7.7777777 encodes 8.(d % 8).
        // The wider domain requires an explicit reduction and no other uses.
        const bool reduce_digit = update->iterations == kPackedBcdLaneBits &&
                                  state_range_is(program, update->desired, 0, 9);
        const auto input_site = score && index + 3U < statements.size() &&
                                        match_history_prepend(statements.at(index + 3U), *update)
                                    ? encoded_input_site(program, statements, index, *update,
                                                         reduce_digit)
                                    : std::nullopt;
        if (!state_range_is(program, update->desired, 0, (1 << update->iterations) - 1) &&
            !(reduce_digit && input_site))
          continue;
        const bool keep_encoded = input_site.has_value();
        const auto* desired = state_field(program, update->desired);
        const auto* observed = state_field(program, update->observed);
        V2Statement& first = statements.front();
        // An ascending K indirect load increments its selector before reading.
        // On this closed loop the input slot is dead until entered(), so it
        // can start at zero and double as that selector. Check the first
        // iteration separately from the reset performed on every backedge.
        // A continue before input could skip that reset.
        const bool rotate =
            keep_encoded && input_site->position > 0 && index + 4U == statements.size() &&
            program.body.size() == 1U && program.body.front().kind == "v2_loop" &&
            &statements == &program.body.front().body &&
            first.kind == kPackedBcdHornerThresholdStatement && first.op == "ascending" &&
            first.args.at(0) == update->observed && first.args.at(1) == update->index &&
            desired && initialized_to(program, desired->initial, 0) && observed &&
            initialized_to(program, observed->initial, 0) &&
            std::all_of(statements.begin() + 1,
                        statements.begin() + static_cast<std::ptrdiff_t>(input_site->position),
                        [&](const auto& item) {
                          return item.kind == "v2_show" ||
                                 (item.kind == "v2_preview" && item.expr &&
                                  state_field(program, *item.expr));
                        });
        if (rotate) {
          first.args.at(9) = update->desired;
          first.args.at(10) = "1";
          // A closed loop can omit the AND only when the sample starts
          // empty, shifts in octal inputs and the same zero-initialized
          // bank changes exclusively by XOR with octal corrections.
          const auto* sample = state_field(program, update->sample);
          const auto* bank = state_field(program, update->bank);
          if (sample && initialized_to(program, sample->initial, 1 << kPackedBcdLaneBits) &&
              bank && initialized_to(program, bank->initial, 0) &&
              kernel.digits == kPackedBcdPayloadDigits &&
              first.args.at(2) == indexed_text(update->bank, update->index) &&
              first.args.at(3) == update->sample && kernel.mask == update->full)
            first.expr.reset();
        }
        const std::size_t begin = score ? index - 1U : index;
        V2Statement prepare{
            .kind = kPackedBcdBinaryPrepareStatement,
            .target = kernel.half,
            .expr = reduce_digit ? std::optional{update->full} : std::nullopt,
            .op = keep_encoded ? "retain" : "temporary",
            .name = input_site ? input_site->saved_observation : std::nullopt,
            .args = {kernel.digit, kernel.half, update->desired, update->observed, "10"},
            .line = statements.at(index).line,
        };
        V2Statement packed_update{
            .kind = kPackedBcdOneHotUpdateStatement,
            .target = indexed_text(update->bank, update->index),
            .expr = update->literal_mask,
            .op = update->mask_op,
            .args = {indexed_text(update->bank, update->index), update->index,
                     update->sample, kernel.digit, kernel.half, update->full,
                     kernel.counter, packed_bcd_plane_mask(), std::to_string(update->iterations)},
            .line = statements.at(index + 2U).line,
        };
        const int line = packed_update.line;
        if (score) {
          statements.at(index) = V2Statement{
              .kind = kPackedBcdNonzeroScoreStatement,
              .target = *score,
              .args = {*score, kernel.half, terms.reward, terms.offset},
              .line = statements.at(begin).line,
          };
          optimizations.push_back(OptimizationReport{
              .name = "packed-bcd-nonzero-score-reuse",
              .detail = "Reused the packed XOR mismatch for a binary score update.",
          });
        }
        statements.at(begin) = std::move(prepare);
        statements.at(index + 1U) = std::move(packed_update);
        if (keep_encoded) {
          // The update reads the entire old sample, including the oldest
          // digit. Only now may we shift in the saved, encoded input.
          const int history_line = statements.at(index + 3U).line;
          statements.at(index + 2U) = V2Statement{
              .kind = kPackedBcdHistoryPrependStatement,
              .target = update->sample,
              .args = {update->sample, update->desired, update->full},
              .line = history_line,
          };
          if (rotate) {
            statements.at(index + 3U) = V2Statement{
                .kind = kPackedBcdLoopResetStatement,
                .target = update->observed,
                .args = {update->observed, update->desired},
                .line = history_line,
            };
          } else {
            statements.erase(statements.begin() + static_cast<std::ptrdiff_t>(index + 3U));
          }
          if (reduce_digit || input_site->saved_observation) {
            const auto start = input_site->position + 1U;
            statements.erase(statements.begin() + static_cast<std::ptrdiff_t>(start),
                             statements.begin() + static_cast<std::ptrdiff_t>(begin));
            index -= begin - start;
          }
          optimizations.push_back(OptimizationReport{
              .name = "packed-bcd-history-prepend",
              .detail = "Retained the encoded input until after the last sample read.",
          });
        } else {
          statements.erase(statements.begin() + static_cast<std::ptrdiff_t>(index + 2U));
        }
        optimizations.push_back(OptimizationReport{
            .name = "packed-bcd-one-hot-bitplane-loop",
            .detail = "Lowered a " + std::to_string(update->iterations) +
                      "-step indexed one-hot update through a shared proved BCD bit-plane "
                      "split at line " + std::to_string(line) + ".",
        });
        rewritten = true;
        continue;
      }
    }
    V2Statement& statement = statements.at(index);
    rewritten = rewrite_one_hot_block(program, statement.body, kernel, optimizations) || rewritten;
    rewritten = rewrite_one_hot_block(program, statement.then_body, kernel, optimizations) ||
                rewritten;
    rewritten = rewrite_one_hot_block(program, statement.else_body, kernel, optimizations) ||
                rewritten;
  }
  return rewritten;
}

// Keep the full masked word. Extracting its fraction here would lose the
// leading 8 required by the MK-61's seven-digit logical operations.
void replace_count(std::vector<V2Statement>& block, std::size_t index,
                   std::size_t source_index, const std::string& accumulator) {
  const auto& init = block.at(index + source_index);
  const auto source = parse_expression_safe(*init.expr, init.line);
  block.at(index) = V2Statement{
      .kind = kPackedBcdPopcountStatement,
      .target = accumulator,
      .expr = expression_source(source->args.front()),
      .args = {packed_bcd_plane_mask(), "10"},
      .line = init.line,
  };
  const auto start = block.begin() + static_cast<std::ptrdiff_t>(index + 1U);
  block.erase(start, start + 3);
}

bool still_called(const V2Program& program, const std::string& name) {
  const std::set<std::string> names{name};
  bool called = false;
  const auto inspect = [&](const V2Statement& statement) {
    if (statement.kind == "v2_invoke" && statement.name == name)
      called = true;
    visit_statement_expressions(statement, [&](const std::string& text, int line) {
      if (called || text.find(name) == std::string::npos)
        return;
      const auto expression = parse_expression_safe(text, line);
      called = !expression || expression_calls_any(*expression, names);
    });
  };
  visit_statements(program.body, inspect);
  for (const auto& rule : program.rules)
    visit_statements(rule.body, inspect);
  return called;
}

int rewrite_proved_packed_kernels(V2Program& program,
                                  std::vector<OptimizationReport>& optimizations) {
  int applied = 0;
  for (std::size_t index = 0; index < program.rules.size();) {
    const std::optional<PackedHammingKernel> kernel =
        match_hamming_kernel(program, program.rules.at(index));
    if (!kernel.has_value() ||
        !rewrite_horner_block(program, program.body, *kernel, optimizations)) {
      ++index;
      continue;
    }
    (void)rewrite_one_hot_block(program, program.body, *kernel, optimizations);
    if (still_called(program, kernel->rule)) {
      // Horner only consumed the indexed calls. Preserve the callable body
      // for displays, other expressions and procedures using the same rule.
      replace_count(program.rules.at(index).body, 0, kernel->source_index, kernel->accumulator);
      ++index;
    } else {
      program.rules.erase(program.rules.begin() + static_cast<std::ptrdiff_t>(index));
    }
    optimizations.push_back(OptimizationReport{
        .name = "packed-bcd-popcount-fold",
        .detail = "Replaced a sequential " + std::to_string(kernel->digits) +
                  "-digit BCD popcount function by a shared proved bit-plane split and "
                  "horizontal fold.",
    });
    ++applied;
  }
  return applied;
}

std::optional<PackedBcdPopcountMatch>
match_packed_bcd_popcount(const V2Program& program, const V2Statement& a,
                          const V2Statement& b, const V2Statement& c, const V2Statement& loop) {
  if (loop.kind != "v2_while" || loop.negated || !loop.predicate) return std::nullopt;
  for (const auto& rule : program.rules)
    if (rule.name == "int" || rule.name == "frac" || rule.name == "bit_and")
      return std::nullopt;

  const std::array<const V2Statement*, 3> init{&a, &b, &c};
  std::size_t source_index = init.size();
  std::string source, accumulator, counter;
  int digits = 0;
  for (std::size_t i = 0; i < init.size(); ++i) {
    const auto target = identifier_target(*init[i]);
    if (!target) return std::nullopt;
    const auto value = integer_assignment(*init[i]);
    if (!value) {
      source_index = i;
      source = *target;
    } else if (*value == 0) {
      accumulator = *target;
    } else {
      counter = *target;
      digits = *value;
    }
  }
  if (source.empty() || accumulator.empty() || counter.empty() || source == counter ||
      source == accumulator || counter == accumulator || digits < 1 ||
      digits > kPackedBcdPayloadDigits ||
      !assignment_masks_fractional_bcd_digits(program, *init[source_index], digits) ||
      (!compare_loop_bound(loop, counter, ">=", 1) && !compare_loop_bound(loop, counter, ">", 0)))
    return std::nullopt;
  const auto& masked = *init[source_index];
  if (expression_text_reads_name(*masked.expr, masked.line, counter) ||
      expression_text_reads_name(*masked.expr, masked.line, accumulator))
    return std::nullopt;

  enum class Phase { Fraction, Scaled, Advanced };
  Phase phase = Phase::Fraction;
  DigitBindings bindings;
  std::vector<std::string> scratch;
  bool counted = false, decremented = false;
  for (const auto& step : loop.body) {
    const auto target = identifier_target(step);
    if (!target || !step.expr) return std::nullopt;
    if (*target == counter) {
      if (decremented || !matches_unit_step(step, counter)) return std::nullopt;
      decremented = true;
    } else if (*target == source) {
      if (phase == Phase::Fraction && matches_source_scale(step, source))
        phase = Phase::Scaled;
      else if (phase == Phase::Scaled && matches_source_fraction(step, source))
        phase = Phase::Advanced;
      else
        return std::nullopt;
    } else {
      const auto expr = parse_expression_safe(*step.expr, step.line);
      if (!expr) return std::nullopt;
      const auto* rhs = &*expr;
      if (*target == accumulator) {
        if (counted) return std::nullopt;
        if (step.kind == "v2_assign" && binary_named(*expr, "+")) {
          if (expression_is_identifier(*expr->left, accumulator)) rhs = expr->right.get();
          else if (expression_is_identifier(*expr->right, accumulator)) rhs = expr->left.get();
          else return std::nullopt;
        } else if (step.kind != "v2_update" || step.op != "+=") {
          return std::nullopt;
        }
      } else if (step.kind != "v2_assign" || bindings.contains(*target)) {
        return std::nullopt;
      }
      const auto values = digit_values(*rhs, bindings, source, phase == Phase::Scaled);
      if (!values) return std::nullopt;
      if (*target == accumulator) {
        for (std::size_t d = 0; d < values->size(); ++d)
          if (values->at(d) != std::popcount(d)) return std::nullopt;
        counted = true;
      } else {
        bindings.emplace(*target, *values);
        scratch.push_back(*target);
      }
    }
  }
  if (!counted || !decremented || phase != Phase::Advanced) return std::nullopt;
  const std::set<const V2Statement*> excluded{&a, &b, &c, &loop};
  if (program_reads_name_outside(program, source, excluded) ||
      program_reads_name_outside(program, counter, excluded))
    return std::nullopt;
  for (const auto& name : scratch)
    if (program_reads_name_outside(program, name, excluded) ||
        expression_text_reads_name(*masked.expr, masked.line, name))
      return std::nullopt;

  return PackedBcdPopcountMatch{
      .source_index = source_index,
      .source = source,
      .accumulator = accumulator,
      .counter = counter,
      .digit = scratch.empty() ? "" : scratch.front(),
      .half = scratch.size() < 2U ? "" : scratch[1],
      .digits = digits,
      .line = loop.line,
  };
}

int rewrite_block(V2Program& program, std::vector<V2Statement>& statements,
                  std::vector<OptimizationReport>& optimizations);

int rewrite_nested(V2Program& program, V2Statement& statement,
                   std::vector<OptimizationReport>& optimizations) {
  int applied = rewrite_block(program, statement.body, optimizations) +
                rewrite_block(program, statement.then_body, optimizations) +
                rewrite_block(program, statement.else_body, optimizations);
  for (V2MatchCase& match_case : statement.cases) {
    if (match_case.action != nullptr)
      applied += rewrite_nested(program, *match_case.action, optimizations);
  }
  if (statement.otherwise != nullptr)
    applied += rewrite_nested(program, *statement.otherwise, optimizations);
  return applied;
}

int rewrite_block(V2Program& program, std::vector<V2Statement>& statements,
                  std::vector<OptimizationReport>& optimizations) {
  int applied = 0;
  for (std::size_t index = 0; index < statements.size();) {
    if (index + 3U < statements.size()) {
      const std::optional<PackedBcdPopcountMatch> match = match_packed_bcd_popcount(
          program, statements.at(index), statements.at(index + 1U), statements.at(index + 2U),
          statements.at(index + 3U));
      if (match.has_value()) {
        replace_count(statements, index, match->source_index, match->accumulator);
        optimizations.push_back(OptimizationReport{
            .name = "packed-bcd-popcount-fold",
            .detail = "Folded " + std::to_string(match->digits) +
                      " explicitly masked BCD digits through three bit planes and a proved "
                      "digit sum at line " + std::to_string(match->line) +
                      "; all discarded scratch results have no reads outside the matched fold.",
        });
        ++applied;
        ++index;
        continue;
      }
    }
    applied += rewrite_nested(program, statements.at(index), optimizations);
    ++index;
  }
  return applied;
}

} // namespace

int fold_proved_packed_bcd_popcount_loops(
    V2Program& program, std::vector<OptimizationReport>& optimizations) {
  int applied = rewrite_proved_packed_kernels(program, optimizations);
  applied += rewrite_block(program, program.body, optimizations);
  for (V2Rule& rule : program.rules)
    applied += rewrite_block(program, rule.body, optimizations);
  return applied;
}

} // namespace mkpro::core
