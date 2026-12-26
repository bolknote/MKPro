#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/result.hpp"

#include <string>
#include <vector>

namespace mkpro::core {

// The leading nibble is a sign/anchor. Each of the remaining nibbles
// can hold three independent bits without entering non-decimal BCD.
inline constexpr int kPackedBcdPayloadDigits = 7;
inline constexpr int kPackedBcdLaneBits = 3;
inline std::string packed_bcd_plane_mask() {
  return std::string(kPackedBcdPayloadDigits, '1') + ".1";
}

inline constexpr const char* kPackedBcdPopcountStatement =
    "v2_internal_packed_bcd_popcount";
inline constexpr const char* kPackedBcdHornerThresholdStatement =
    "v2_internal_packed_bcd_horner_threshold";
inline constexpr const char* kPackedBcdBinaryPrepareStatement =
    "v2_internal_packed_bcd_binary_prepare";
inline constexpr const char* kPackedBcdNonzeroScoreStatement =
    "v2_internal_packed_bcd_nonzero_score";
inline constexpr const char* kPackedBcdOneHotUpdateStatement =
    "v2_internal_packed_bcd_one_hot_update";
inline constexpr const char* kPackedBcdHistoryPrependStatement =
    "v2_internal_packed_bcd_history_prepend";
inline constexpr const char* kPackedBcdLoopResetStatement =
    "v2_internal_packed_bcd_loop_reset";

int fold_proved_packed_bcd_popcount_loops(
    V2Program& program, std::vector<OptimizationReport>& optimizations);

} // namespace mkpro::core
