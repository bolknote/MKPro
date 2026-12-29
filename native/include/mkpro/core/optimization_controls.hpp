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

// The same selection is accepted by the CLI and the impact runner. Keep
// exact component names: a prefix of another switch never disables it.
inline bool valid_optimization_selection(std::string_view names) {
  const auto comma = names.find(',');
  if (comma == std::string_view::npos) return known_optimization_switch(names);
  const auto left = names.substr(0, comma);
  const auto right = names.substr(comma + 1U);
  return left != right && known_optimization_switch(left) && known_optimization_switch(right);
}

inline bool optimization_disabled(const CompileOptions& options, std::string_view name) {
  const std::string_view names = options.disabled_optimization;
  if (names.empty()) return false;
  const auto comma = names.find(',');
  return names.substr(0, comma) == name ||
         (comma != std::string_view::npos && names.substr(comma + 1U) == name);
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
// Pair callback: both active, A disabled, B disabled, both disabled.
// Other switches and the entry contract are held fixed in all four builds.
using OptimizationPairComparison = std::function<void(
    std::string_view, std::string_view, const CompileResult&, const CompileResult&,
    const CompileResult&, const CompileResult&)>;
void compare_optimization_variants(const std::string& source, const CompileOptions& options,
                                   const OptimizationComparison& visit,
                                   const OptimizationPairComparison& visit_pair = {});

} // namespace mkpro
