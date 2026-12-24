#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/reduction_payload_schedule.hpp"

#include <map>
#include <set>

namespace mkpro::core {

// Prove the full arithmetic, including fractional results at the boundary
// of the eight-digit mantissa, before sharing a rounded remainder body.
std::optional<int> fractional_residue_width(const Expression& expression,
                                            const std::string& parameter);

// A candidate may postpone a pure, terminal preview until physical homes
// are known. The projected source alone is NOT an implementation of the
// input program. Only a closed, rechecked return may discharge the request.
struct RetainedPayloadPreview {
  std::string projected_source;
  std::string field;
  std::string coordinate;
  int width;
  int capture_line;
  int stop_line;
  std::string initial_value;
};

// Symbolic X:Y at the typed stop reached by a bare return. The item
// identity is for the current placement only; no fixed prompt PC is assumed.
struct ReturnDisplay {
  int x;
  int y;
  std::size_t stop_item;
  bool operator==(const ReturnDisplay&) const = default;
};

std::optional<ReturnDisplay> prove_return_display(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& graph);

std::optional<RetainedPayloadPreview>
defer_retained_payload_preview(const std::string& source);

std::optional<LayoutSearchArtifact>
fold_retained_payload_return(const CompileResult& delivered,
                             const CompileOptions& options,
                             const RetainedPayloadPreview& request);

// Reprice all ordinary preloaded flow words as one transaction. Each
// (register, destination) obligation is checked against the original CFG.
std::optional<std::vector<PreloadReport>> relocate_stable_flow_words(
    const LayoutSearchArtifact& root, const AuthoritativePostLayoutControlFlow& graph,
    const std::map<int, int>& destinations);

// Keep ties until both main and setup have been materialized.
std::vector<LayoutSearchArtifact>
rounded_phase_tail_candidates(const CompileResult& delivered, const CompileOptions& options);


// Exchange a stable selector and a phase projection to close a shared
// continuation at the physical program boundary. Requires a final reproof.
std::optional<LayoutSearchArtifact>
fold_rounded_phase_tail(const CompileResult& delivered, const CompileOptions& options);

// Keep the signed return edge; specialize only its private terminal arm.
// The caller must certify the emitted installer against the original one.
std::optional<LayoutSearchArtifact>
fold_signed_terminal_continuation(const LayoutSearchArtifact& root,
                                  const PostLayoutControlFlowOptions& control,
                                  const std::set<std::string>& reserved);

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

// Offer a smaller image only if the borrowed continuation works in every
// incoming frame. Includes a newly enabled wrap at the physical boundary.
std::optional<LayoutSearchArtifact>
fold_contextual_continuations(const LayoutSearchArtifact& root,
                              const PostLayoutControlFlowOptions& control);

struct UnitSelectorEntryProof {
  int target;
  std::optional<std::size_t> discarded_store;
  std::optional<std::size_t> empty_branch;
  std::optional<std::size_t> phase_flip = {};
  std::vector<std::size_t> phase_branches = {};
};

// The seed interval must be the one proved for this scheduling transaction.
std::optional<LayoutSearchArtifact> fuse_phase_continuations(
    const LayoutSearchArtifact& root, const PostLayoutControlFlowOptions& control,
    const PayloadSeedDomain& domain, const CompileOptions& options, bool fixed_degrees,
    bool refine_exponent_band = false);

// Address of each sign flip mapped to its private register. No blanket
// exemption for other stores or other uses of the same encoded word.
std::map<int, int> verified_phase_sign_flips(const std::vector<MachineItem>& items,
                                             const std::vector<PreloadReport>& words,
                                             AddressSpaceModel model);

// Rebuild the charge and stack proof from the delivered image. No optimizer
// flag, address printed in a comment or optimization report is evidence.
std::optional<UnitSelectorEntryProof> prove_unit_selector_entry(const CompileResult& delivered,
                                                                const CompileOptions& options,
                                                                std::size_t store_item);

} // namespace mkpro::core
