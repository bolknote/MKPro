#pragma once

#include "mkpro/core/result.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <string>
#include <string_view>

namespace mkpro {

// One switch removes exactly one alternative. No aliases for combinations of
// optimizations: a comparison must leave all competing alternatives enabled.
struct OptimizationSwitch {
  std::string_view name;
  bool affects_lowering = false;
};

inline constexpr std::array optimization_switches{
    OptimizationSwitch{"sign-projection", true},
    OptimizationSwitch{"joint-data-address-allocation"},
    OptimizationSwitch{"joint-literal-mask-allocation"},
    OptimizationSwitch{"ms-affine-origin"},
    OptimizationSwitch{"ms-entry-literal"},
    OptimizationSwitch{"finite-domain-arithmetic"},
    OptimizationSwitch{"stack-t-broadcast"},
    OptimizationSwitch{"fl-signed-mantissa-step"},
    OptimizationSwitch{"monotone-zero-branch"},
    OptimizationSwitch{"finite-word-predicate"},
    OptimizationSwitch{"observed-comparison-threshold"},
    OptimizationSwitch{"ms-repeated-scalar"},
    OptimizationSwitch{"zggog-entry"},
    OptimizationSwitch{"long-monster-entry"},
    OptimizationSwitch{"long-order-integer-projection"},
    OptimizationSwitch{"private-countdown-scheduling"},
};

inline bool known_optimization_switch(std::string_view name) {
  return std::any_of(optimization_switches.begin(), optimization_switches.end(),
                     [name](const auto& entry) { return entry.name == name; });
}

// A rejected alternative can leave notes on a successful compilation.
// Compare only complete images, treating diagnostics exactly as the CLI does.
inline std::string optimization_image_failure(const CompileResult& result) {
  for (const auto& diagnostic : result.diagnostics) {
    if (diagnostic.severity == DiagnosticSeverity::Error)
      return "error[" + diagnostic.code + "]: " + diagnostic.message;
  }
  if (!result.implemented || result.steps.empty()) return "no executable listing";
  return {};
}

// Invoke the visitor synchronously with the delivered incumbent and one
// independently finalized counterfactual. Neither reference escapes the call.
using OptimizationComparison = std::function<void(
    std::string_view, const CompileResult&, const CompileResult&)>;
void compare_optimization_variants(const std::string& source, const CompileOptions& options,
                                   const OptimizationComparison& visit);

} // namespace mkpro
