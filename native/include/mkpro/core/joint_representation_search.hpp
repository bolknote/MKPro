#pragma once

#include "mkpro/core/layout_search_artifact.hpp"
#include "mkpro/core/passes/helpers.hpp"
#include "mkpro/core/search_frontier.hpp"

#include <functional>
#include <vector>

namespace mkpro::core {

// Share independently addressed plain returns, then solve all selector and
// placement obligations. Fallthrough, manual/formal entries and saved return
// continuations are not candidates. Only smaller fully closed artifacts escape.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
addressed_return_pooling_layout_transactions(
    const LayoutSearchArtifact& artifact, const CompileOptions& options);

// Close a zero-tested D3/return materialization and its displaced selector
// families atomically. Only a smaller, fully placed artifact is exported.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
zero_underflow_conditional_return_layout_transactions(
    const LayoutSearchArtifact& artifact, const CompileOptions& options);

// Complete-root composition of argument ABI, lazy projection, null callback
// completion and selector/literal placement. Only smaller closed artifacts
// escape; the compiler still materializes and statically validates each one.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
nullable_callback_projection_layout_transactions(
    const LayoutSearchArtifact& artifact, const CompileOptions& options);

// Reprice a producer-side sign representation together with selector/data
// placement. The unchanged delivered representation remains an incumbent.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
eager_unit_projection_layout_transactions(
    const LayoutSearchArtifact& artifact, const CompileOptions& options);

// Exchange a complete stable address family for exact decimal literal storage.
// Compare the cost only after direct operands, literal reloads and placement.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
selector_literal_rental_layout_transactions(
    const LayoutSearchArtifact& artifact, const CompileOptions& options);

std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
reduction_payload_guard_layout_transactions(
    const LayoutSearchArtifact& artifact, const CompileOptions& options,
    bool fixed_degree_mode = false);

// Preserve an already proved checkpoint across memory-model search roots only
// when opcode effects, selectors and exact execution/return contexts agree.
// This is not a relocation or permission to reinterpret short-side aliases.
std::optional<LayoutSearchArtifact> transport_layout_search_artifact(
    const LayoutSearchArtifact& artifact, FeatureProfile source_profile,
    FeatureProfile target_profile, std::string* rejection = nullptr);

// Atomic data/allocation/layout edges for a complete runtime environment.
// Also available to late finalization: a root already expanded by an older
// search must not hide a newly enabled smaller closed artifact.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
contextual_copy_layout_transactions(const LayoutSearchArtifact& artifact,
                                    const CompileOptions& options);

// Compose exact copy forwarding, caller-only materialization, register epochs,
// finite preload encoding and final placement without a local-size commitment.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
contextual_copy_transport_layout_transactions(const LayoutSearchArtifact& artifact,
                                              const CompileOptions& options);

// Encode a delivered finite-state initializer and close its selector/layout
// obligations atomically. Existing initializer ownership must match exactly.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
preloaded_finite_state_layout_transactions(const LayoutSearchArtifact& artifact,
                                         const CompileOptions& options,
                                         bool fixed_degree_mode = false);

// Reusable proof-valid edges; the compiler's existing complete-artifact
// finalizer, not a local cell delta, decides whether to publish a candidate.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
expand_joint_representation_transactions(const LayoutSearchArtifact& artifact,
                                         const CompileOptions& options,
                                         bool preload_environment_complete = true);

// This search keeps semantic alternatives with unresolved physical bindings.
// Encoding, register-web equalities and region sharing can compose before a
// single placement/preload solution is required. The finalizer sees only
// closed, independently checked artifacts, never a conditional candidate.
inline constexpr TransactionSearchLimits kJointRepresentationConstraintLimits{
    .maximum_expansions = 12, .maximum_candidates = 64,
    .maximum_depth = 6, .maximum_growth_cells = 4};

// The caller explicitly requested the fast portfolio. Limit only exploration,
// never proof work, growth accounting, memory semantics or publication gates.
inline constexpr TransactionSearchLimits joint_representation_search_limits(bool fast) {
  return fast ? TransactionSearchLimits{.maximum_expansions=2,.maximum_candidates=12,
      .maximum_depth=2,.maximum_growth_cells=4} : kJointRepresentationConstraintLimits;
}

using JointRepresentationFinalizer =
    std::function<std::optional<LayoutSearchArtifact>(const LayoutSearchArtifact&)>;
// Rebase a private order-only reduction and solve selector/literal placement
// as one late edge. Only smaller, fully closed artifacts escape; this does not
// consume or recursively replay the historical representation search beams.
std::vector<ProvedSearchTransition<LayoutSearchArtifact>>
order_reduction_selector_layout_transactions(const LayoutSearchArtifact& root,
                                             const CompileOptions& options);

TransactionSearchResult<LayoutSearchArtifact> search_joint_representation_constraints(
    const LayoutSearchArtifact& root, const CompileOptions& options,
    const JointRepresentationFinalizer& finalize = {},
    const TransactionSearchLimits& limits = kJointRepresentationConstraintLimits,
    bool preload_environment_complete = true);

// Validate nonwinning complete artifacts in a separate bounded composition
// frontier. Exploration never replaces the mandatory publication finalizer.
TransactionSearchResult<LayoutSearchArtifact> search_joint_representation_constraints(
    const LayoutSearchArtifact& root, const CompileOptions& options,
    const JointRepresentationFinalizer& finalize, const TransactionSearchLimits& limits,
    bool preload_environment_complete,
    const JointRepresentationFinalizer& finalize_intermediate);

namespace passes {
PassResult joint_representation_search(const std::vector<IrOp>& ops,
                                       const PassContext& context);
IrPass joint_representation_search_pass();
} // namespace passes
} // namespace mkpro::core
