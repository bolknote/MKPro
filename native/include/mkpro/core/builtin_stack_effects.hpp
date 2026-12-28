#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/emit/integer_power.hpp"
#include "mkpro/core/emit/lowering/expr.hpp"
#include "mkpro/core/emit/lowering_context.hpp"
#include "mkpro/core/emit/lowering_helpers.hpp"
#include "mkpro/core/expression_operators.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/v2_const.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <set>
#include <string>

namespace mkpro::core {

// Most scalar builtins replace one operand. An explicitly seeded random draw
// stages its seed in Y as well as X and therefore destroys pending operands.
// Propagate that ABI effect through expressions and user-function calls before
// choosing stack-only evaluation. This is not a purity or reorderability test.
class BuiltinStackEffects {
public:
  explicit BuiltinStackEffects(const LoweringContext* context = nullptr) : context_(context) {}

  bool clobbers_pending_operands(const Expression& expression, unsigned held = 0) {
    // Count the stack used by the emitted formula, including the leading
    // 1 in an equality. One additional value belongs to the caller.
    if (held >= 3)
      return true;
    // A postponed definition is an expression at its first use, not a
    // one-slot recall. For r -= 4 followed by r += (3 < y*r), computing
    // the comparison can otherwise push its leading 1 out of T. Within
    // its own definition r still denotes the previous, stored value.
    if (context_ && expression.kind == "identifier" && !context_->deferred_values.empty()) {
      const auto pending = context_->deferred_values.find(expression.name);
      if (pending != context_->deferred_values.end() && !pending->second.evaluated &&
          expanding_.insert(expression.name).second) {
        const bool clobbers = clobbers_pending_operands(pending->second.value, held);
        expanding_.erase(expression.name);
        return clobbers;
      }
    }
    if (expression.kind == "binary" && is_comparison_operator(expression.op))
      return clobbers_pending_operands(emit::comparison_value_expression(expression), held);
    // Logical negation pushes a 1 above the normalized value before subtraction.
    if (expression.op == "&&" || expression.op == "||" ||
        (expression.op == "!" && held >= 2U))
      return true;
    // Computing an indirect address can leave the selector in Y after the
    // recall. Keep caller operands out of the way until the value is in X.
    if (expression.index && !numeric_index_value(*expression.index) &&
        !direct_bank_selector(expression))
      return true;
    if (context_ && expression.op == "%" && expression.left && expression.right &&
        emit::needs_quotient_guard(*expression.left,
                                   numeric_value_of_expression(*expression.right, context_->constants),
                                   *context_))
      return true;
    if (expression.kind == "call") {
      std::string callee = expression.callee;
      std::transform(callee.begin(), callee.end(), callee.begin(),
                     [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
      if (held && context_ && (callee == "int" || callee == "frac") &&
          expression.args.size() == 1 && emit::needs_part_guard(expression.args.front(), *context_))
        return true;
      // These macros hide temporaries and, for membership and updates,
      // a bit operation which leaves its own operand in Y. Count the
      // expanded expression with the caller's existing stack depth.
      if (callee.starts_with("cell_") || callee == "diag_left_index" ||
          callee == "diag_right_index") {
        if (const auto expanded = emit::packed_grid_expression_macro(callee, expression.args))
          return clobbers_pending_operands(*expanded, held);
      }
      // Converting a dense draw into a decimal coordinate, or dividing a
      // small roll by subtraction, uses X, Y and Z. Only T remains free.
      if (held && context_ && expression.args.size() == 1) {
        const auto& arg = expression.args.front();
        if (callee == "random" && arg.kind == "identifier") {
          const auto it = context_->boards.find(arg.name);
          if (it != context_->boards.end() && it->second && it->second->height > 1 &&
              it->second->width > 1 && it->second->width < 10)
            return true;
        }
        if (callee == "int" && arg.kind == "binary" && arg.op == "/" && arg.left &&
            ((context_->preceding_draw && arg.left->kind == "identifier" &&
              context_->preceding_draw->target == arg.left->name) ||
             emit::setup_expression_contains_any_random(*arg.left)))
          return true;
      }
      // К max leaves its first operand in Y. Mathematical min/max can
      // select that instruction too, depending on the operand ranges.
      // A scaled integer draw needs X and Y, including the В↑ in x - frac(x).
      // With two more values held inside this operand the four-level stack
      // cannot also retain the caller's pending value.
      // Setup stages random macro arguments in a register, leaving the
      // captured value in X. The digit_add formula also needs the value,
      // delta, index and 1 concurrently for a variable decimal place.
      // Spatial counts and packed bit macros can use the whole stack.
      // A bitwise operation also leaves a copy of an argument in Y.
      // A two-bound draw holds the lower bound while scaling the draw.
      if (callee == "neighbor_count" || callee == "line_count" ||
          callee == "bit_mask" || callee == "bit_has" || callee == "bit_set" ||
          callee == "bit_clear" || callee == "bit_toggle" || callee == "bit_and" ||
          callee == "bit_or" || callee == "bit_xor" ||
          (callee == "random" && expression.args.size() == 2U &&
           (held > 0 || !context_)) ||
          callee == "digit_set" || callee == "near_any" ||
          (!context_ && (emit::packed_grid_macro_arity(callee) == expression.args.size() ||
                         emit::small_set_macro_arity_ok(callee, expression.args.size())) &&
           emit::setup_expression_contains_any_random(expression)) ||
          // Setup expands digit_add through pow10(index - 1), including
          // literal indices, and may need a fourth slot for the 1. Its int
          // workaround needs a copy for x - frac(x) even for a scalar read.
          (!context_ && callee == "int" && held >= 2U) ||
          (callee == "digit_add" && expression.args.size() == 3 &&
           (!context_ || held > 0 || !numeric_value_of_expression(expression.args[1], {}))) ||
          ((callee == "grid_norm" || callee == "grid_wrap") && (held >= 2 || !context_)) ||
          (callee == "eq_any" && held > 0) ||
          callee == "max0" || callee == "min0" || callee == "max" || callee == "min" ||
          (callee == "random" && (expression.args.size() == 3U || held >= 2U)) ||
          rule_clobbers(expression.callee))
        return true;
      if (callee == "pow" && expression.args.size() == 2U) {
        // F x^y leaves the exponent in Y, unlike a multiplication. A
        // specialized chain consumes its copies and leaves a single value.
        const auto& base = expression.args[0];
        const auto& exponent = expression.args[1];
        const auto n = emit::integer_power_exponent(
            context_ ? numeric_value_of_expression(exponent, context_->constants)
                     : numeric_value_of_expression(exponent, {}));
        if (!n)
          return !context_ || numeric_value_of_expression(base, context_->constants) != 10 ||
                 clobbers_pending_operands(exponent, held);
        const int factors = std::popcount(static_cast<unsigned>(std::abs(*n)));
        const unsigned extra = *n == 0 ? 1U : static_cast<unsigned>(factors - 1);
        return held + extra >= 3U || clobbers_pending_operands(base, held);
      }
    }
    for (const ExpressionPtr* child : {&expression.index, &expression.expr, &expression.left}) {
      if (*child != nullptr && clobbers_pending_operands(**child, held))
        return true;
    }
    if (expression.right &&
        clobbers_pending_operands(*expression.right, held + (expression.op == "%" ? 2U : 1U)))
      return true;
    for (const auto& arg : expression.args) {
      if (clobbers_pending_operands(arg, held))
        return true;
      ++held;
    }
    return false;
  }

private:
  // If the source index already names the physical register, an indirect
  // recall needs no arithmetic. The emitter also balances a plain selector
  // copy out of a self-mutating register with F reverse.
  bool direct_bank_selector(const Expression& expression) const {
    if (!context_ || expression.index->kind != "identifier")
      return false;
    const auto bank =
        context_->state_banks.find(bank_member_key(expression.base, expression.field));
    if (bank == context_->state_banks.end() || !bank->second->bank)
      return false;
    const auto& field = *bank->second;
    for (int i = field.bank->min; i <= field.bank->max; ++i) {
      const auto reg = context_->register_index_by_name.find(state_bank_element_name(field, i));
      if (reg == context_->register_index_by_name.end() || reg->second != i)
        return false;
    }
    return true;
  }

  bool expression_text_clobbers(const std::string& text, int line) {
    return !text.empty() && clobbers_pending_operands(parse_expression(text, line));
  }

  bool rule_clobbers(const std::string& name) {
    if (!context_ || !context_->rules.contains(name))
      return false;
    // Calls inside guarded expression regions cannot be lifted to statement
    // temporaries. Without a stack-preservation proof, isolate their operands.
    if (context_->isolate_pending_user_call_operands)
      return true;
    if (!visited_.insert(name).second)
      return false;
    return statements_clobber(context_->rules.at(name)->body);
  }

  bool statements_clobber(const std::vector<V2Statement>& statements) {
    return std::any_of(statements.begin(), statements.end(),
                       [&](const V2Statement& statement) { return statement_clobbers(statement); });
  }

  bool statement_clobbers(const V2Statement& statement) {
    if (statement.expr.has_value() && expression_text_clobbers(*statement.expr, statement.line))
      return true;
    if (statement.name.has_value() && rule_clobbers(*statement.name))
      return true;
    for (const std::string& arg : statement.args) {
      if (expression_text_clobbers(arg, statement.line))
        return true;
    }
    if (statement.predicate.has_value()) {
      const V2Predicate& predicate = *statement.predicate;
      for (const std::string* text :
           {&predicate.left, &predicate.right, &predicate.collection, &predicate.item}) {
        if (expression_text_clobbers(*text, statement.line))
          return true;
      }
    }
    if (statement.items.has_value()) {
      for (const DisplayItem& item : *statement.items) {
        if (item.expr.has_value() && clobbers_pending_operands(*item.expr))
          return true;
      }
    }
    if (statements_clobber(statement.body) || statements_clobber(statement.then_body) ||
        statements_clobber(statement.else_body))
      return true;
    for (const V2MatchCase& branch : statement.cases) {
      if (branch.action != nullptr && statement_clobbers(*branch.action))
        return true;
    }
    return statement.otherwise != nullptr && statement_clobbers(*statement.otherwise);
  }

  const LoweringContext* context_;
  std::set<std::string> visited_;
  std::set<std::string> expanding_;
};

} // namespace mkpro::core
