#pragma once

#include "mkpro/core/ast.hpp"

#include <map>
#include <optional>
#include <utility>

namespace mkpro {
struct LoweringContext;
}

namespace mkpro::core {

using IntegerBounds = std::pair<long long, long long>;
using BoundedFields = std::map<std::string, const V2StateField*>;

// For scalar formulas with builtin calls only. A missing interval gives no
// permission to assume a small value or an integral quotient.
std::optional<IntegerBounds> integer_bounds(const Expression& expression,
                                            const std::map<std::string, Expression>& constants,
                                            const BoundedFields& fields,
                                            const LoweringContext* context = nullptr);
std::optional<std::pair<int, int>> coord_field_bounds(const LoweringContext& context,
                                                      const V2StateField& field);

} // namespace mkpro::core
