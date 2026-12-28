#pragma once

#include "mkpro/core/post_layout_numeric_ranges.hpp"

#include <array>
#include <functional>
#include <optional>
#include <vector>

namespace mkpro::core::detail {

// A subset of closed visits, indexed by ORIGINAL execution state. An
// absent row is not a fact about that state. In particular these rows
// cannot be used to approve a transformation or to restrict CFG edges.
using ProgressStackRows = std::vector<std::optional<std::array<OrdinaryStackValue, 4>>>;
using RejectProgressPrefix = std::function<bool(const ProgressStackRows&)>;
class ProgressReuse;

// nullopt means the caller supplied a conclusive counterexample. Otherwise
// return the ordinary complete proof (including its usual exhaustion flag).
std::optional<PostLayoutNumericRangeProof> bounded_stack_unless_rejected(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& lift, const std::vector<std::size_t>& queries,
    const std::vector<PreloadReport>& preloads, std::size_t maximum_work,
    NumericRangeInputPolicy policy, const RejectProgressPrefix& reject,
    ProgressReuse* reuse = nullptr);

bool order_reduction_prefix_crosses_band(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& lift, std::size_t first, std::size_t last,
    const ProgressStackRows& rows);

} // namespace mkpro::core::detail
