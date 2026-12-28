#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/result.hpp"

#include <optional>
#include <string>
#include <vector>

namespace mkpro::core::passes {

// Applied only to an existing, independently selected sign representation.
void reduce_sign_projections(V2Program& program, const std::vector<SignPackedStatePlan>& plans);

struct HardwareRewrite {
  std::string name;
  std::string detail;
  std::vector<MachineItem> items;
  std::size_t saved = 0;
  std::optional<ManualStartupSequenceReport> startup;
};

// Proposals, not permission to publish: the caller still owns final layout,
// setup identity, the static gate and cost comparison.
std::vector<HardwareRewrite> hardware_representations(
    const CompileResult& program, const CompileOptions& options);

} // namespace mkpro::core::passes
