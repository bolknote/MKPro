#pragma once

#include "mkpro/core/post_layout_numeric_ranges.hpp"

namespace mkpro::core {

// Equal-width alternative for 10^x * (unit / ten). The entry is the
// beginning of the expression, not necessarily its power instruction.
// The caller owns the released preload and all control bindings.
std::optional<std::vector<MachineItem>> shift_decade_product(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<PreloadReport>& preloads, std::size_t entry,
    NumericRangeInputPolicy input_policy);

struct DecadeProductShift {
  std::vector<MachineItem> items;
  std::size_t first;
  std::size_t last; // inclusive, in the unedited image
};

// Find the expression which consumes this particular read as divisor.
// Return the whole footprint for checking alternate program counters.
std::optional<DecadeProductShift> shift_decade_product_using(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<PreloadReport>& preloads, std::size_t divisor_read,
    NumericRangeInputPolicy input_policy);

} // namespace mkpro::core
