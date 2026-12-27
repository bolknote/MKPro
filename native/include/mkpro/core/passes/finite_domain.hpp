#pragma once

#include "mkpro/core/result.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace mkpro::core::passes {

// A proposal is tied to this exact closed image and preload environment.
// Only the compiler's normal layout materializer may publish it.
struct FiniteDomainProposal {
  std::vector<MachineItem> items;
  std::size_t saved = 0;
  std::size_t rows = 0;
  std::size_t work = 0;
  std::string reason;
};

FiniteDomainProposal finite_domain_superoptimizer(
    const std::vector<MachineItem>& items, const std::vector<PreloadReport>& preloads,
    std::size_t budget = 100000);

} // namespace mkpro::core::passes
