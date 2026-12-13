#pragma once

#include "mkpro/core/post_layout_numeric_ranges.hpp"

namespace mkpro::core {

// Equal-width alternative for 10^x * (unit / ten). This is only a data
// certificate; the caller owns the released preload and all control bindings.
// The proof uses the complete selector-consistent graph of the input image.
std::optional<std::vector<MachineItem>> shift_decade_product(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<PreloadReport>& preloads, std::size_t power,
    NumericRangeInputPolicy input_policy);

} // namespace mkpro::core
