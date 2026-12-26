#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace mkpro::core {

// ABI of the timed F marker: at entry X carries an optional addend,
// Z the variable. The three-cell prefix at PC=00 produces U-Z, X.
// Slots are numbered from X; -1 is an unused incoming stack word.
struct MsAffine {
  static constexpr int marker = 1;
  static constexpr int scratch = 7;

  int variable = -1;
  int addend = -1;
  int multiplier = 0;
  int scale = 1;
  std::string u;

  std::vector<std::string> startup_keys() const;
};

// For a nonnegative affine form over decimal digit inputs, find an exact
// factorization ((U - z) * multiplier + y) * scale. The optional y and
// scale do not need to be materialized when absent or equal to one.
std::optional<MsAffine> plan_ms_affine(int origin, const std::array<int, 4>& weights);

} // namespace mkpro::core
