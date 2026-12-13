#pragma once

#include "mkpro/core/reduction_payload_schedule.hpp"

namespace mkpro::core {

// The translation certificate belongs to the current scheduling transaction,
// not to a historical optimization report. With no certificate, data targets
// cannot move. Degree identities require a runtime (not setup-only) contract.
std::optional<LayoutSearchArtifact>
project_unit_selector_layout(const LayoutSearchArtifact& root,
                             const PostLayoutControlFlowOptions& control,
                             const CompileOptions& options, bool fixed_degrees,
                             const std::optional<PayloadSeedDomain>& domain = std::nullopt);

// Share the final explicit return with the physical return at zero, even
// for multiple entries, only when every matched execution frame agrees.
std::optional<LayoutSearchArtifact>
close_wrapping_return(const LayoutSearchArtifact& root,
                      const PostLayoutControlFlowOptions& control);

struct UnitSelectorEntryProof {
  int target;
  std::optional<std::size_t> discarded_store;
  std::optional<std::size_t> empty_branch;
};

// Rebuild the charge and stack proof from the delivered image. No optimizer
// flag, address printed in a comment or optimization report is evidence.
std::optional<UnitSelectorEntryProof> prove_unit_selector_entry(const CompileResult& delivered,
                                                                const CompileOptions& options,
                                                                std::size_t store_item);

} // namespace mkpro::core
