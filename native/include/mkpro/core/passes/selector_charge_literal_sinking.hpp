#pragma once

#include "mkpro/core/passes/helpers.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"

namespace mkpro::core { struct NaturalTargetComponentLayoutOptions; }

namespace mkpro::core::passes {

// Move a caller's literal behind a shared selector store instead of restoring
// it by rotating the stack. Every other caller must prove that its displaced
// input is dead. This runs only on symbolic, compiler-owned selector charges.
PassResult selector_charge_literal_sinking(const std::vector<IrOp>& ops,
                                           const PassContext& context);

// Re-derive the sunk literal and its unique producer identity from the final
// artifact, then prove the continuation for one independently checked charge.
// The caller must also prove that this charge reaches the named store and
// that all incoming entries/selector uses are accounted for.
bool prove_selector_charge_sunk_literal_entry(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    std::size_t store, std::size_t charge_start, int leaf,
    // Data-only preparation: follow the owned symbolic command while its
    // encoded origin is pending. Final-artifact callers keep the default.
    bool deferred_command_targets = false);

// Semantic non-digit entry: a normalized zero equality edge through a just
// stored low selector. Re-prove the canonical source word, matched entry and
// all displaced stack/X1/X2 effects. Final binding additionally requires 99.
bool prove_selector_zero_flow_sunk_literal_entry(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    std::size_t store, std::size_t branch, bool require_final_binding);

// Final nullable-callback entry: additionally require the real plain return
// at physical 00 and a canonical stable-selector callback to that command.
// No report, descriptive annotation or guessed zero value is a certificate.
bool prove_selector_zero_flow_null_callback_entry(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    std::size_t store, std::size_t branch);

// Return the actual speculative store only after proving the normalized zero
// edge, ordinary return at 00 and no observation on the opposite edge.
std::optional<std::size_t> proved_early_null_charge(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    std::size_t store, std::size_t branch);

struct SelectorChargeLiteralLayoutResult {
  std::vector<MachineItem> items;
  std::vector<PreloadReport> preloads;
  AuthoritativePostLayoutControlFlow final_control_flow;
  std::vector<AppliedOptimization> optimizations;
  int applied = 0;
  int removed_cells = 0;
  std::vector<std::string> reasons;
};

// Retry the same IR proof after tail-entry/fallthrough layout. Numeric targets
// become opaque command identities; every indirect destination must keep its
// physical address, so no preload or runtime selector is silently retuned.
// Empty-stack return semantics require an explicit caller-supplied policy.
SelectorChargeLiteralLayoutResult optimize_post_layout_selector_charge_literal_sinking(
    const std::vector<MachineItem>& items,
    const PostLayoutControlFlowOptions& options = {});

// Joint data/control materialization: place the literal-consuming leaf at
// the literal's value, then reuse its selector as the data input. Other
// modes must independently discard that input. Compare only final layouts.
// Geometry is also solved after literal erasure; immutable companion addresses
// are explicit deferred obligations, never permission to change observed data.
SelectorChargeLiteralLayoutResult optimize_selector_data_literal_coalescing(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control,
    const NaturalTargetComponentLayoutOptions& layout_options);


struct DeferredSelectorDataLiteralLayout {
  // Conditional IR, never executable output until both placement and the
  // final entry certificate have been discharged by the owning transaction.
  std::vector<MachineItem> items;
  std::string family_id;
  std::string selector_register;
  std::string target_label;
  int literal_value = 0;
  int removed_cells = 0;
  std::vector<std::string> charge_targets;
};

// Erase only a re-proved compiler-owned literal. All remaining selector
// bindings belong to the enclosing transaction, including immutable preloads.
// The returned data/address equality is a required placement, not a hint.
std::vector<DeferredSelectorDataLiteralLayout>
prepare_deferred_selector_data_literal_layouts(
    const std::vector<MachineItem>& items,
    const PostLayoutControlFlowOptions& options,
    std::size_t maximum_candidates = 4);

// Reconstruct the complete family on the delivered artifact, including every
// charge, entry predecessor and private-register alias. Re-prove address/data,
// stack, X1/X2 and return-context equality after all other pending rewrites.
bool prove_deferred_selector_data_literal_layout(
    const DeferredSelectorDataLiteralLayout& preparation,
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& control);

struct SelectorDataLiteralLayoutFrontier {
  std::vector<SelectorChargeLiteralLayoutResult> alternatives;
  std::vector<std::string> reasons;
};

// Keep independently proved alternatives, including neutral or bounded-debt
// transactions which release a conflicting immutable flow selector.
// Only the caller's complete downstream result may replace the incumbent.
SelectorDataLiteralLayoutFrontier selector_data_literal_layout_frontier(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control,
    const NaturalTargetComponentLayoutOptions& layout_options);

// A separate frontier: run only after preserving the ordinary compiler's
// fully finalized incumbent. Complete call-family allocation and erasure are
// solved atomically; returned debt must still be repaid by finalization.
SelectorDataLiteralLayoutFrontier joint_selector_allocation_layout_frontier(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control,
    const NaturalTargetComponentLayoutOptions& layout_options);

} // namespace mkpro::core::passes
