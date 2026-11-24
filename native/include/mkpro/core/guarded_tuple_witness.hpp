#pragma once

#include "mkpro/core/ast.hpp"

namespace mkpro::core {

// Offer a shared checked processor only when every execution of its formerly
// unchecked entry has a live admission witness. Failure leaves the AST intact.
bool factor_witnessed_bitmap_processors(V2Program& program, bool ordinary_keyboard);

} // namespace mkpro::core
