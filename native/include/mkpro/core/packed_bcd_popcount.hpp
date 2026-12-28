#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/result.hpp"

#include <optional>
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

// For a bounded integer numerator the quotient is observed only through
// truncation. The last two digits of the multiplier can then encode a label.
std::optional<std::string> integer_quotient_multiplier(int minimum, int maximum,
                                                       int divisor, int address);

inline constexpr const char* kPackedThresholdRole = "packed-threshold:";
inline constexpr const char* kPackedLowMaskRole = "packed-low-plane-mask";
inline constexpr const char* kPackedHornerSeed = "packed-horner-seed";
inline constexpr const char* kPackedFoldEdge = "packed-horizontal-fold";
inline constexpr const char* kPackedDigitStore = "packed-single-digit";
inline constexpr const char* kPackedShiftStore = "packed-lane-shift";
inline constexpr const char* kPackedCountSeed = "packed-count-seed";
inline constexpr const char* kPackedResetEdge = "packed-zero-backedge";

struct PackedBcdLayout {
  std::vector<MachineItem> items;
  std::vector<PreloadReport> preloads;
  std::vector<OptimizationReport> optimizations;
  std::optional<RegisterShare> share;
  std::size_t saved = 0;
};

std::optional<PackedBcdLayout> compact_packed_bcd_layout(const CompileResult& program);

} // namespace mkpro::core
