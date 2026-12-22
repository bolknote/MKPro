#pragma once

#include "mkpro/core/post_layout_control_flow.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace mkpro::core::detail {

// Whole, isolated display arm, including its entry labels and terminal stop.
// Both endpoints are inclusive. Relocation still requires the caller's
// original counter pins and complete post-layout control-flow proof.
struct TerminalArm {
  std::size_t begin;
  std::size_t stop;
};

std::optional<TerminalArm> terminal_result_arm(
    const std::vector<MachineItem>& code, std::size_t entry);

// Redirect only the named branch past one operation. Other callers can
// still enter the original operation and are not given this certificate.
bool can_bypass_stack_cell(
    const std::vector<MachineItem>& code, const AuthoritativePostLayoutControlFlow& flow,
    std::size_t branch, std::size_t entry);

} // namespace mkpro::core::detail
