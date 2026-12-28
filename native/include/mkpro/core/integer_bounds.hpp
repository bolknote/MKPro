#pragma once

#include "mkpro/core/ast.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace mkpro {
struct LoweringContext;
}

namespace mkpro::core {

using IntegerBounds = std::pair<long long, long long>;
using BoundedFields = std::map<std::string, const V2StateField*>;

// For range proofs only. Trace consecutive copies and simple, closed
// return formulas without duplicating or moving a draw.
std::optional<Expression> preceding_roll(const V2Program* program,
                                         const std::vector<V2Statement>& block, std::size_t index);

std::set<std::string> unstable_scalar_ranges(const V2Program& program,
                                              const std::map<std::string, Expression>& constants);

// Arithmetic shortcuts need a bound that holds at runtime. The display
// planner also uses declaration bounds as field widths before refining them
// with its own all-sites proofs.
std::optional<IntegerBounds> runtime_integer_bounds(const Expression& expression,
                                                    const LoweringContext& context);
bool compact_minmax_order(const LoweringContext& context, const Expression& left,
                          const Expression& right);
bool exact_integer_order(const LoweringContext& context, const Expression& left,
                         const Expression& right);
bool integral_steps_only(const LoweringContext& context, const Expression& expression);
bool reversible_condition_difference(const LoweringContext& context, const Expression& a,
                                     const Expression& b);

// Exact for every integer dividend up to the given magnitude, including
// the intermediate digits required by the MK-61's eight-digit mantissa.
bool exact_decimal_division(long long magnitude, double divisor);

// For scalar formulas with builtin calls only. A missing interval gives no
// permission to assume a small value or an integral quotient.
std::optional<IntegerBounds> integer_bounds(const Expression& expression,
                                            const std::map<std::string, Expression>& constants,
                                            const BoundedFields& fields,
                                            const LoweringContext* context = nullptr);
std::optional<std::pair<int, int>> coord_field_bounds(const LoweringContext& context,
                                                      const V2StateField& field);

} // namespace mkpro::core
