#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/emit/lowering_context.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mkpro::core::emit {

// The ROM splits a quotient below 1E-100 incorrectly. The guarded
// sequence temporarily uses X/Y/Z, so scheduling needs the same predicate.
bool needs_part_guard(const Expression& expression, const LoweringContext& context);
bool needs_quotient_guard(const Expression& dividend, std::optional<double> divisor,
                          const LoweringContext& context);

// A missing bound gives no guarantee that a pending stack operand survives.
std::optional<unsigned> pure_numeric_stack_peak(const Expression& expression);
bool preserves_pending_x(const Expression& expression);
bool can_share_binary_operand(const LoweringContext& context, const Expression& operand,
                              std::string_view op);

struct ExpressionEmitApi {
  MachineEmitter& emitter;
  std::function<void(const std::string&)> emit_recall;
  std::function<bool(const Expression&)> lower_expression_to_x;
  std::function<bool(const Expression&)> lower_expression_to_x_no_constant_fold;
  std::function<void(const std::string&, std::string)> emit_store;
  std::function<bool(const Expression&)> lower_call_to_x;
  std::function<bool(const Expression&)> call_needs_binary_temp;
  std::function<bool(const Expression&, const std::string&)> expression_contains_identifier;
  std::function<bool(const Expression&)> x_holds_expression;
  std::function<bool(const std::string&)> ensure_hidden_register;
  std::function<void(const std::string&, std::optional<std::string>, std::optional<int>,
                     std::optional<CellRole>)>
      emit_number_or_preload;
};

std::optional<bool> lower_basic_expression_to_x(ExpressionEmitApi& api, LoweringContext& context,
                                                const Expression& expression);
bool lower_binary_expression_to_x(ExpressionEmitApi& api, LoweringContext& context,
                                  const Expression& expression, bool allow_constant_fold = true);
std::optional<bool> lower_calculator_builtin_call_to_x(ExpressionEmitApi& api,
                                                       LoweringContext& context,
                                                       const Expression& expression);
std::optional<bool> lower_current_xy_leading_packed_digit_rmw_to_x(
    ExpressionEmitApi& api, LoweringContext& context, const Expression& expression,
    const std::string& current_y_name);
std::optional<std::pair<int, std::string>> x_transform_unary_opcode(const std::string& name);
bool expression_leads_with_read(const Expression& expression);
bool setup_expression_contains_any_random(const Expression& expression);
bool can_stack_above_current_x(const Expression& expression);
inline bool is_small_set_macro_name(std::string_view name) {
  return name == "near_any" || name == "eq_any";
}
inline bool small_set_macro_arity_ok(std::string_view name, std::size_t count) {
  return name == "near_any" ? count >= 3U : name == "eq_any" && count >= 2U;
}
std::optional<Expression> small_set_expression_macro(const std::string& name,
                                                     const std::vector<Expression>& args);
std::optional<std::size_t> calculator_builtin_arity(const std::string& name);
std::optional<std::size_t> packed_grid_macro_arity(const std::string& name);
std::optional<Expression> packed_grid_expression_macro(const std::string& name,
    const std::vector<Expression>& args, std::string_view packed_score_center = {});
std::optional<int> grid_norm_call_width(const std::vector<Expression>& args);
// Only produced after validating and inlining an ordinary arithmetic expression.
inline constexpr std::string_view kFractionalResidue = "__mkpro_fractional_residue";
inline bool is_grid_norm_name(std::string_view name) {
  return name == "grid_norm" || name == "grid_wrap" || name == kFractionalResidue;
}
std::string grid_norm_use_count_key(GridNormKey key);
void emit_grid_norm_body(ExpressionEmitApi& api, GridNormKey key, bool finite_domain_branchless);

} // namespace mkpro::core::emit
