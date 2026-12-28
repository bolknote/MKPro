#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace mkpro::core {

// Timed F-marker ABI. The plain read at 00 (swap, recall marker, rotate)
// delivers U above the incoming X. Neither Z/T nor the entry shadow is an
// output. Only a separately proved operation may replace the final rotate.
struct MsConstant {
  static constexpr int marker = 1;
  static constexpr int scratch = 7;

  std::string u;
  std::vector<std::string> startup_keys() const;
  // Capture the actual ordinary word in X rather than re-entering a
  // compiler-selected literal. This ABI consumes X and scratch.
  static std::vector<std::string> startup_keys_from_x();
};

// Fused subtraction at PC=00 produces U-Z, X instead. Slots are
// numbered from X; -1 is an unused incoming stack word.
struct MsAffine : MsConstant {
  int variable = -1;
  int addend = -1;
  int multiplier = 0;
  int scale = 1;
};

// For a nonnegative affine form over decimal digit inputs, find an exact
// factorization ((U - z) * multiplier + y) * scale. The optional y and
// scale do not need to be materialized when absent or equal to one.
std::optional<MsAffine> plan_ms_affine(int origin, const std::array<int, 4>& weights);

} // namespace mkpro::core
