#pragma once

#include "mkpro/core/ast.hpp"

#include <map>
#include <optional>
#include <set>
#include <utility>

namespace mkpro {
struct LoweringContext;
}

namespace mkpro::core {

using IntegerBounds = std::pair<long long, long long>;
using BoundedFields = std::map<std::string, const V2StateField*>;

std::set<std::string> unstable_scalar_ranges(const V2Program& program,
                                              const std::map<std::string, Expression>& constants);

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
