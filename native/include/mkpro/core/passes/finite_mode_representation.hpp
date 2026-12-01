#pragma once

#include "mkpro/core/passes/helpers.hpp"
#include "mkpro/core/closed_numeric_layout.hpp"

#include <map>
#include <memory>
#include <string>

namespace mkpro::core::passes {

// Select the stored representation of a finite, internal mode from its uses.
// Definitions may receive finite literal inputs through exact call/return
// contexts. Independently certified K sign producers may also seed finite
// images: every exact invocation retains its own row, and the decoder cost
// competes with all consumers. Unknown/raw inputs and side entries reject.
// A shared encoding is selected jointly with separately synthesized
// arithmetic consumer decoders and stable indirect-address constraints.
// Predicate-only reads may join finite and ordinary dynamic epochs when every
// finite row keeps its truth value and both numeric continuations prove safe.
// Opaque max boundaries require restoration instead of an ordering assumption:
// a singleton finite integer may be rematerialized at a proved fresh-entry
// boundary, with its code cost and all changed stack/X1/X2 slots accounted for.
// At a proved predicate exit, the decoded X may be restored independently
// of the carrier. VP and sign editing require a true fallthrough. Arithmetic
// sign/integer/fraction decoders can read live X on either edge, but must
// prove their changed last-X/X2 unobserved. The encoded carrier relation
// may also end at an exact unary/store recovery on an admitted predicate edge:
// subsequent opaque arithmetic receives the original register value. Raw
// coefficient epochs still require their separate, closed observation proof.
// Other unsupported or unprojected observations fail closed. Calls retain their exact
// return contexts; aliases, external entries and hidden stack state are proof
// obligations, not assumptions based on source names.
PassResult finite_mode_representation(const std::vector<IrOp>& ops,
                                      const PassContext& context);
struct FiniteModeCandidateOptions {
  int maximum_growth_cells = 0;
  std::size_t maximum_candidates = 8;
  bool allow_target_relayout = false;
  // Non-null means the complete delivered preload environment, even if empty.
  // IR-only callers must leave it null: absence of metadata is not free storage.
  const std::vector<PreloadReport>* runtime_preloads = nullptr;
  // The caller has symbolized physical references and validated all existing
  // compiler-owned decimal charges. These charges stay rewrite barriers and
  // every unchanged indirect target retains its exact address. The policy for
  // an observed stock-machine empty return is physical 01 in this context.
  bool preserve_compiler_selector_charges = false;
  // Conditional command-identity bindings owned by the joint search. They
  // describe the runtime destinations, not the current speculative geometry.
  // Complete encoded origins may refine callback contexts for the relational
  // data proof only; the unrefined CFG still owns relocation and publication.
  // A caller must discharge every binding before publishing an artifact.
  const std::map<std::string, int>* assumed_target_addresses = nullptr;
  // Neutral producer/consumer composition belongs to the independent joint lane.
  bool normalize_unit_arguments = false;
  // Complete-artifact lane only: encode a proved Main preload and its closed
  // finite transitions. Existing callers retain their independent search.
  bool encode_preloaded_state = false;
  // Independently priced late-artifact precision, not a greedy IR assumption.
  bool precise_entry_facts = false;
  // Independent candidate lane; never replace an opaque-boundary recovery
  // candidate merely because only some finite rows admit a sign cut.
  bool nonnegative_max_cuts = false;
  // Complete-artifact lane only. Preserve every command executed under a
  // formal hardware counter at the same physical address; transformations
  // elsewhere may still compete without expanding the shared continuation.
  bool preserve_formal_execution_frames = false;
  // Requires complete final placement: preserve every encoded entry as an
  // explicit address equation while allowing data-proved canonical bodies.
  // Legacy clients keep the stronger whole-frame freeze above.
  bool relocate_canonical_formal_frames = false;
  // Supplied only by an owner of a whole-program expected_mode_only("deg")
  // contract. A DEG emulator default or a numeric seed is not a contract.
  bool fixed_degree_mode = false;
};

struct FiniteModePreloadReplacement {
  PreloadReport before;
  PreloadReport after;
};

struct DeferredFiniteModeRepresentation {
  PassResult transformation;
  std::map<std::string, int> required_target_addresses;
  // Exact ownership snapshots. Only the complete-artifact caller can apply
  // these after matching every original preload field; ordinary IR passes
  // cannot silently replace an already-owned initialization.
  std::vector<FiniteModePreloadReplacement> preload_replacements;
  // Independent, freshly checked permission for byte-preserving placement of
  // a closed raw numeric orbit. It never authorizes scalar simplification.
  std::shared_ptr<const ClosedNumericLayoutCertificate> numeric_layout_certificate = {};
};

// Revalidate a compiler-owned phase/selector copy after physical placement.
// A moved or removed required charge must not silently lose its fixed target.
std::optional<std::string> phase_selector_copy_rejection(
    const std::vector<MachineItem>& items, const std::vector<PreloadReport>& preloads,
    AddressSpaceModel model, bool required = false, bool fixed_degree_mode = false);

// The relational data/stack proof is complete, but placement is deliberately
// NOT performed. This type is not an executable artifact. Only a joint-search
// finalizer that proves all required destinations may publish its contents.
std::vector<DeferredFiniteModeRepresentation>
deferred_finite_mode_representation_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const FiniteModeCandidateOptions& options = {});

// Each alternative is independently proved. A neutral/larger representation
// is an enabling search node, never a locally published regression.
std::vector<PassResult> finite_mode_representation_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const FiniteModeCandidateOptions& options = {});

IrPass finite_mode_representation_pass();

} // namespace mkpro::core::passes
