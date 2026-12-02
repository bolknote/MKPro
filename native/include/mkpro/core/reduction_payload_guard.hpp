#pragma once

#include "mkpro/core/post_layout_numeric_ranges.hpp"

namespace mkpro::core {

// The original key is negative until the first accepted sample. Exchange
// the private key/payload homes during the scan only: the old key is then
// the empty payload marker and the old payload is a dominated Kmax seed.
struct ReductionPayloadGuard {
  std::size_t key_read, key_store, compare, update_guard, payload_store;
  std::size_t exit_read, exit_guard, exit_payload;
  int key, payload;
};

std::vector<ReductionPayloadGuard> reduction_payload_guard_shapes(
    const std::vector<MachineItem>& items);
bool prove_reduction_payload_guard(const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<PreloadReport>& preloads, const ReductionPayloadGuard& shape,
    NumericRangeInputPolicy input_policy, std::size_t maximum_work = 200000);

} // namespace mkpro::core
