#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/result.hpp"

#include <array>
#include <optional>
#include <vector>

namespace mkpro::core::finite_display {

// X,Y,Z,T, not source declaration order. A state outside these slots may
// survive only through its effect on future observations.
using Slots = std::array<int, 4>;
struct Opening {
  Slots inputs;
  int display;
};
struct Transition {
  int previous;
  int input;
  int display;
  bool terminal;
};
struct Observations {
  std::vector<int> input_digits;
  std::vector<ManualSetupInput> inputs;
  std::vector<Opening> openings;
  std::vector<std::vector<Transition>> stages;
  int width = 0;
};

// Both the finite interpreter and the layout search are partial. Failure
// leaves the ordinary compiler result (including diagnostics) untouched.
std::optional<Observations> observe(const V2Program& program);
std::optional<CompileResult> synthesize(const Observations& trace, const CompileOptions& options);

} // namespace mkpro::core::finite_display
