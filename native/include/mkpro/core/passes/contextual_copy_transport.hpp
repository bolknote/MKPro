#pragma once

#include "mkpro/core/passes/helpers.hpp"
#include "mkpro/core/passes/register_coalesce.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"

#include <map>
#include <string>

namespace mkpro::core::passes {
struct ContextualCopyTransportOptions {
  std::size_t maximum_work = 200000;
  std::size_t maximum_candidates = 2;
  std::size_t maximum_copy_sites = 8;
  int maximum_growth_cells = 4;
  // Conditional complete-artifact analysis. Both pointers must be supplied
  // together. Encoded origins name the old selector words' command identities,
  // not the pending geometry; the caller must close every equation before
  // publication. Omission preserves the historical closed-layout API.
  const PostLayoutControlFlowOptions* control = nullptr;
  const std::map<std::string,int>* encoded_target_origins = nullptr;
  // Complete delivered initializer environment, never setup assumptions at a
  // manual resume. Required only for independent finite-identity/GVN queries.
  const std::vector<PreloadReport>* runtime_preloads = nullptr;
  // Complete-artifact opt-in. Direct formal entries retain their exact rooted
  // counter/return contexts in every emitted relocation proof. Indirect formal
  // aliases remain unsupported; both control and encoded origins are required.
  bool preserve_formal_execution_frames = false;
};
// Conditional, complete-program transactions. Forward only static reads whose
// every exact caller has the same source word. Sink a still-observed copied
// value past the matched return, never across an observation or source write.
// The caller must close all original selector/placement obligations before
// publication. No original initializer or arithmetic constant is retuned here.
struct ContextualCopyTransportCandidate {
  PassResult transformation;
  std::vector<std::size_t> materialized_stores;
  // Origins certified for newly introduced selector families, not a preload
  // overwrite or permission to retarget an existing data-bearing family.
  std::map<std::string,int> selector_origins = {};
  // New command-label bindings are distinct from runtime selector-register
  // word origins. Never store a label in the register-origin namespace.
  std::map<std::string,int> target_origins = {};
};
// Share a straight-line argument prologue between symbolic calls, jumps and
// physical fallthrough. The ordinary callee label stays AFTER the prologue.
PassResult shared_fallthrough_call_entry(const std::vector<IrOp>& ops,
                                        const PassContext& context);
IrPass shared_fallthrough_call_entry_pass();
std::vector<ContextualCopyTransportCandidate> contextual_copy_transport_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});
// Discover non-adjacent copies, including a callee's argument store, from
// grounded full-word X/register congruences in every exact execution context.
// Reuse the same source-stability, old-destination demand and return transport
// proofs as syntactic copies. Unknown recall normalization is not equality.
std::vector<ContextualCopyTransportCandidate> contextual_grounded_copy_transport_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});
// Size-neutral roots only: route an eligible read of a copied finite phase
// back to its initializer's home for a subsequent representation search.
// The ordinary accumulator and all its definitions remain independent.
std::vector<PassResult> finite_copy_recall_roots(const std::vector<IrOp>& ops,
    const PassContext& context, const ContextualCopyTransportOptions& limits);
// Independent per-context alternatives: the destination is dead after the
// store, X already equals its exact word, or every future use before overwrite
// is a direct normalizing recall with the same certified canonical result.
// Selector/FL/indirect-alias observations require raw-word equality. Pure leaf summaries are
// proved only on the complete finite integral domain of each actual caller.
// Mixed callers may combine equality with completed guarded exclusions of
// every possible destination observation in each unresolved definition state.
std::vector<ContextualCopyTransportCandidate> contextual_redundant_copy_store_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});
// Remove a fresh 1..9 literal before an unchanged direct store only when every
// exact caller already has its canonical word in X and all removed stack-lift
// effects are unobservable. Numeric interval equality alone is insufficient.
std::vector<ContextualCopyTransportCandidate> contextual_redundant_literal_store_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});
// Reuse a complete finite self-negating stable-word orbit as a selector for
// an existing plain return. The source data word is not recoded here; full
// word preservation, typed roots, X2 and exact return aliasing are mandatory.
std::vector<ContextualCopyTransportCandidate> contextual_finite_return_selector_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});
// Splice an existing total pure quantizing helper into an ignored return.
// All changed stack/X1/X2 values must die before every later observation;
// source data and every pending selector identity remain unchanged.
std::vector<ContextualCopyTransportCandidate> contextual_pure_return_completion_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});
// Independent totality lane: a readonly scalar leaf may replace an ignored
// return only after proving every extra operation total for all original
// caller stack values. Unknown input, mutable/raw data, possible zero division
// and live stack/X1/X2 reject. No caller/game recognizer is involved.
std::vector<ContextualCopyTransportCandidate> contextual_total_return_completion_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});
// Add a store at an existing producer only when its old destination word is
// dead on every continuation, then independently eliminate later copies of
// that value. Neutral alternatives are intentional: dead stack loads and
// finite control/data encodings can repay them in the same layout transaction.
std::vector<ContextualCopyTransportCandidate> contextual_anticipatory_copy_store_candidates(
    const std::vector<IrOp>& ops,const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});
// Bounded, fairly enumerated transitive value-origin preferences, followed by
// sibling-copy affinities in the remaining budget. Neither common ancestry nor
// a common source name is an equality claim; complete-web allocation and downstream data proofs are
// mandatory, including when a producer helper transforms its argument.
std::vector<RegisterWebRecoloringRequest> contextual_copy_origin_register_requests(
    const std::vector<IrOp>& ops,std::size_t maximum_requests=16);
// Neutral semantic candidate: redirect one independently proved ignored
// conditional return edge through an existing total readonly leaf ending
// at the same return. Publication requires a profitable final layout; other
// callers retain their original value and exact return-frame contracts.
std::vector<ContextualCopyTransportCandidate> contextual_edge_return_completion_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});
// Delay a proved sign-only storage projection independently of null callbacks.
// Normalize ordinary-data callers at their callsite and decode every affected
// recall. Complete reaching definitions, packed signs, aliases and stack/X1/X2
// proofs are required; the caller still owns every placement equation.
std::vector<ContextualCopyTransportCandidate> contextual_lazy_unit_projection_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});

// Inverse choice: share a sign operation at a producer instead of at a
// caller and at reads. Certify the exact inverse edits on the pending CFG;
// a different definition of the same physical register is not rewritten.
std::vector<ContextualCopyTransportCandidate> contextual_eager_unit_projection_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});

// Conditional compound alternative. Sink a sign projection only in epochs
// observed exclusively through that projection, retaining normalization in
// callers with ordinary data observations. Reuse a canonical-zero private
// selector as a null callback through an existing bounded readonly traversal.
// Complete arithmetic totality, private-word death and all stack/X1/X2 effects
// are proved on the same original graph before their disjoint edits compose.
// Null completion may also stand independently; an unrelated sign projection
// is not an admission requirement for its existing totality/death proof.
// The caller must close every selector/data and formal-frame equation.
std::vector<ContextualCopyTransportCandidate> contextual_nullable_callback_projection_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});

// Re-materialize a shared X argument from its own memory home, moving its
// entry store to physical fallthrough while proved memory-view callers bypass
// it. Equality is either full canonical-word equality or a closed positive
// integral recall/FL epoch relation ending at a retained overwrite. The latter
// preserves the actual denormalized counter word, not a canonical-word fact.
// Both caller classes retain independent stack/X2 and return-entry proofs.
std::vector<ContextualCopyTransportCandidate> contextual_memory_backed_entry_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const ContextualCopyTransportOptions& limits = {});

} // namespace mkpro::core::passes
