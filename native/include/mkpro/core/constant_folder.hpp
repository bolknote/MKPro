#pragma once

#include "mkpro/core/ast.hpp"

#include <map>
#include <optional>
#include <string>

namespace mkpro::core {

enum class ConstantFoldMode {
  Full,
  DecimalPowersOnly,
};

struct ConstantFoldResult {
  int applied = 0;
  int grd_angle_assumptions = 0;
  std::optional<std::string> packed_score_center;
  int centered_packed_scores = 0;
};

// Use the same decimal operations for named constants and inline formulas.
enum class ConstantFoldCost { Ignore, Respect };
std::optional<Expression> fold_numeric_constant(const Expression& expression,
                                                const std::map<std::string, Expression>& constants,
                                                ConstantFoldCost cost = ConstantFoldCost::Ignore);

// For diagnostics only. A repeating quotient has a calculator value even
// when emitting the division is preferable to substituting a literal.
std::optional<Expression> validation_literal(const Expression& expression,
                                            const std::map<std::string, Expression>& constants);

// Only report a stall proved with the same decimal alignment as comparisons.
bool constant_range_stalls(const Expression& first, const Expression& last, int step,
                           const std::map<std::string, Expression>& constants);

std::string expression_source(const Expression& expression);

ConstantFoldResult fold_program_constants(V2Program& program,
                                          const std::map<std::string, Expression>& constants,
                                          ConstantFoldMode mode = ConstantFoldMode::Full,
                                          bool recognize_centered_packed_scores = false);

// Before input protocol and call-count planning, splice top-level branches
// comparing a named single-digit numeric constant with a single digit.
int fold_top_level_constant_choices(V2Program& program);

}  // namespace mkpro::core
