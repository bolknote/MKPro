#pragma once

#include "mkpro/core/feature_profile.hpp"
#include "mkpro/core/ir.hpp"
#include "mkpro/core/machine_profile.hpp"
#include "mkpro/core/resolved_address.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace mkpro {

enum class DiagnosticSeverity {
  Note,
  Warning,
  Error,
};

struct Diagnostic {
  DiagnosticSeverity severity;
  std::string code;
  std::string message;
};

struct ResolvedStep {
  int address = 0;
  // -1 denotes an unencoded logical address operand, never a machine opcode.
  int opcode = 0;
  std::string hex;
  std::string mnemonic;
  std::optional<std::string> comment;
  std::optional<ResolvedAddress> address_target;
};

struct PreloadReport {
  std::string register_name;
  std::string value;
  bool counts_against_program = false;
  // Compiler-proved family whose final two delivered digits may be rebuilt as
  // a natural indirect-flow target. Plain values describe fractional families;
  // `packed:<prefix>` describes an eight-digit packed mask whose observed data
  // projection excludes the final two selector digits. Presence means every
  // data recall was produced by a lowering that certified the same family.
  // "phase-mask:<original>" certifies a different, final-layout-only family:
  // the complete mask is read only before the address operation realigns it.
  std::optional<std::string> retunable_natural_fractional_prefix;
  std::optional<std::string> setup_target_name;
  bool setup_expression = false;
  std::optional<std::string> setup_expression_text;
  std::optional<int> setup_source_line;
  // Immutable data-preload provenance from semantic lowering. Flow-only
  // addresses have no value here. Rebinding changes value, never this fact;
  // only exact equality proves that the delivered data preload is unchanged.
  // Missing provenance is unknown, not permission to treat a selector as data.
  std::optional<std::string> lowered_data_value;
  // A captured startup stack word checked and rewritten to one of these
  // canonical integers by the generated setup. Empty means unrestricted.
  std::vector<int> setup_input_values = {};
  // A source-owned initializer moved by a proved direct-home transposition.
  // register_name is its destination; setup_target_name anchors the logical
  // owner across intermediate layouts and repeated publication callbacks.
  std::optional<std::string> transposed_setup_home;
  bool operator==(const PreloadReport&) const = default;
};

struct OptimizationReport {
  std::string name;
  std::string detail;
};

struct ReferenceReport {
  std::string name;
  int reference_steps = 0;
  int reference_span = 0;
  int reference_entries = 0;
  std::vector<std::string> reference_gaps;
  int compiled_steps = 0;
  int delta = 0;
  std::string parity;
};

struct OptimizerCapabilityReport {
  std::string id;
  std::string category;
  std::string source;
  std::string status;
  std::string detail;
  std::vector<std::string> required_features;
};

struct OptimizerReport {
  bool automatic = false;
  int active = 0;
  int considered = 0;
  int candidate = 0;
  int planned = 0;
  std::vector<OptimizerCapabilityReport> capabilities;
};

struct IrReport {
  bool lowered = false;
  bool v2 = false;
  int intent_nodes = 0;
  int effect_ops = 0;
  int layout_cells = 0;
};

struct RuntimeCostReport {
  bool available = false;
  long long score = 0;
  std::string unit = "centiseconds";
  int entry_count = 0;
  int cfg_states = 0;
  int branch_points = 0;
  int cyclic_sccs = 0;
  int loop_traversal_bound = 8;
  std::string policy;
  std::string reason;
};

inline constexpr std::size_t finite_domain_default_work = 100000;

// Separate from candidate ranking: the decision trace belongs to this
// invocation, not to the layout or the cache entry that supplied its input.
struct OptimizationDecision {
  std::string name;
  std::string status;
  std::string reason;
  std::size_t before = 0;
  std::size_t after = 0;
  std::size_t setup_before = 0;
  std::size_t setup_after = 0;
  std::size_t work = 0;
  std::optional<std::size_t> limit;
  std::size_t alternatives = 0;
  bool exhausted = false;
};

struct CandidateReport {
  std::string site;
  std::string variant;
  int steps = 0;
  bool selected = false;
  std::string reason;
};

struct SizeAttributionEntry {
  std::string kind;
  std::string label;
  int cells = 0;
  int occurrences = 0;
  int first_address = 0;
  int last_address = 0;
  std::string detail;
};

struct SizeOpportunityReport {
  std::string site;
  std::string variant;
  int current_steps = 0;
  int candidate_steps = 0;
  int savings = 0;
  std::string reason;
  std::string blocker_kind;
  std::map<std::string, std::string> details;
};

struct SizeSelectedOptimizationReport {
  std::string site;
  std::string variant;
  int current_steps = 0;
  int baseline_steps = 0;
  int savings = 0;
  std::string reason;
  std::map<std::string, std::string> details;
};

struct SizeBlockerSummaryReport {
  std::string blocker_kind;
  int opportunities = 0;
  int potential_savings = 0;
  int best_savings = 0;
  std::string best_site;
  std::string best_variant;
  std::string best_reason;
  std::map<std::string, std::string> best_details;
};

struct SizeNextActionSummaryReport {
  std::string source;
  std::string action;
  std::string status;
  int opportunities = 0;
  int potential_savings = 0;
  int best_savings = 0;
  std::string best_site;
  std::string best_variant;
  std::string best_blocker_kind;
  std::string best_reason;
  std::map<std::string, std::string> best_details;
};

struct SizeSpillSummaryReport {
  std::string name;
  int total_cells = 0;
  int recall_cells = 0;
  int store_cells = 0;
  int recall_occurrences = 0;
  int store_occurrences = 0;
  int first_address = 0;
  int last_address = 0;
};

struct SizeHelperSummaryReport {
  std::string label;
  int total_cells = 0;
  int body_cells = 0;
  int call_site_cells = 0;
  int body_occurrences = 0;
  int call_occurrences = 0;
  int register_traffic_cells = 0;
  int register_recall_cells = 0;
  int register_store_cells = 0;
  int register_traffic_occurrences = 0;
  int first_address = 0;
  int last_address = 0;
  std::map<std::string, std::string> details;
};

struct SizeHelperSpillSummaryReport {
  std::string helper_label;
  std::string name;
  int total_cells = 0;
  int recall_cells = 0;
  int store_cells = 0;
  int recall_occurrences = 0;
  int store_occurrences = 0;
  int first_address = 0;
  int last_address = 0;
};

struct SizeAbiBlockerReport {
  std::string kind;
  std::string label;
  int line = 0;
  int materialize_cells = 0;
  std::string reason;
  std::map<std::string, std::string> details;
};

struct SizeAttributionReport {
  int total_cells = 0;
  std::vector<SizeAttributionEntry> entries;
  std::vector<SizeHelperSummaryReport> helpers;
  std::vector<SizeHelperSpillSummaryReport> helper_spills;
  std::vector<SizeAbiBlockerReport> abi_blockers;
  std::vector<SizeSelectedOptimizationReport> selected_optimizations;
  std::vector<SizeOpportunityReport> opportunities;
  std::vector<SizeBlockerSummaryReport> blockers;
  std::vector<SizeNextActionSummaryReport> next_actions;
  std::vector<SizeSpillSummaryReport> spills;
};

// Human-readable proof report derived from local verifier results. This is an
// output artifact only: optimizer candidate selection must re-run the relevant
// verifier at the optimization boundary and must not trust caller-supplied
// ProofReport entries.
struct ProofReport {
  std::string id;
  std::string status;
  std::string detail;
};

struct ManualStartupSequenceReport {
  std::vector<std::string> steps;
  std::string reason;
};

struct SetupProgramReport {
  std::vector<ResolvedStep> steps;
  std::string reason;
  std::vector<OptimizationReport> optimizations;
};

struct ManualSetupInput {
  std::string name;
  std::string stack;
  std::optional<int> min;
  std::optional<int> max;
  std::vector<int> allowed_values = {};
};

struct RegisterShare {
  std::string free_register;
  std::string keep_register;
};

struct LogicalRegisterAssignment {
  std::string name;
  std::string register_name;
  // This logical value (or an observable setup action that produces it) owns
  // the setup-time contents when several disjoint lifetimes share a register.
  bool preload_owner = false;
};

struct FractionalConstantSelectorPlan {
  std::string value;
  int target = 0;
  // In deferred mode target is only a representable carrier seed, not a
  // destination constraint. The component-layout solver chooses the command
  // identity and binds its final physical address together with the preload.
  bool deferred_binding = false;
};

struct SynthesizedDispatchProofConstraint {
  double input = 0.0;
  int target = 0;
};

// A solved computed-dispatch for one `match` statement: instead of a k-way
// compare chain, the selector value is transformed by op(scale*x + offset) and
// used as an indirect jump (К БП r), landing directly on the matching case body.
// The formula is found post-layout by the address-formula solver so that each
// case value resolves to that case body entry address. The proof constraints are
// captured at the fixpoint that solved the final post-layout entry addresses, so
// the optimizer gate can re-check this candidate statically without falling back
// to emulator-backed behavioral equivalence.
struct SynthesizedDispatchPlan {
  int match_line = 0;            // identifies the match statement to rewrite
  std::string selector_register; // stable register holding the raw selector value
  std::string indirect_register; // stable register used for the К БП indirect jump
  int op_opcode = -1;            // unary op applied last (-1 = identity)
  std::string op_name;           // human-readable op name (for listing comments)
  double scale = 1.0;            // affine pre-multiply
  double offset = 0.0;           // affine pre-add
  std::vector<SynthesizedDispatchProofConstraint> proof_constraints;
  bool default_guard = false;     // true => explicit unmatched values branch to `otherwise`
  bool proof_angle_fixed = false; // true => proof_angle_mode pins trig op semantics
  std::string proof_angle_mode;   // "deg", "rad", or "grd" for proof re-checks
};

struct SignPackedStatePlan {
  std::string state;
  std::string carrier;
  int bit = 0;
};

enum class DeliveryMode {
  Manual,
  Loader,
  Hex,
};

enum class OutputFormat {
  Listing,
  Hex,
  Mk61s,
  Dot,
  Json,
  Keys,
  All,
};

// Internal region choices. LocalMinimum preserves the ordinary pass policy;
// the other forms are independent candidates, never publication permissions.
enum class CalleeHoleRegionChoice {
  LocalMinimum,
  ErasedEntry,
  PreservedEntry,
  NormalizedBoundaries,
};

struct CompileOptions {
  DeliveryMode delivery = DeliveryMode::Manual;
  OutputFormat output = OutputFormat::Listing;
  FeatureProfile feature_profile = FeatureProfile::Standard;
  // Internal optimizer root. The public target profile remains unchanged, but
  // lowering and candidate search use this strict subset of target features.
  std::optional<FeatureProfile> optimizer_feature_profile_override;
  // Allocation-only root: constrain register colors without changing opcode,
  // formal-address, return-stack or program-memory semantics. A larger bank
  // than the effective target is never enabled by this option.
  std::optional<FeatureProfile> optimizer_register_profile_override;
  std::optional<int> budget;
  bool analysis = false;
  bool strict = false;
  // Opt-in runtime contract for normal decimal keyboard input. Does not bound
  // coordinates or alter the source; raw BCD/supernumber input is excluded.
  bool ordinary_decimal_keyboard_input = false;
  // Permit a timed, manual Ms charge on stock hardware. This is a
  // delivery capability, not a change to the register count or budget.
  bool allow_ms = false;
  bool aggressive_terminal_direct = false;
  bool invert_branch_order = false;
  bool canonicalize_if_chains = false;
  bool free_residual_dispatch_scratch = false;
  bool preserve_dispatch_case_order = false;
  bool single_bit_mask_op_copy_reuse = false;
  bool indirect_underflow_decrement = false;
  bool alias_x_reuse = false;
  bool segmented_bitplanes = false;
  bool segmented_line_count_scan = false;
  bool tail_branch_inversion = false;
  bool conditional_branch_trampoline = false;
  bool shared_straight_line_call_bodies = false;
  // Extract one skeleton from straight-line regions that are identical except
  // for the target of their (single, repeated) leaf call. Callers charge a
  // spare stable register with their leaf address and the skeleton dispatches
  // through К ПП r. A globally unused R0..R6 may also be used when a final-code
  // equality proof shows that its adjusted charge disappears from X/Y/Z/T/X2
  // before the dispatch. Verified by callee_hole_indirect_call_targets_proved.
  bool callee_hole_straight_line_helper = false;
  // Compare a larger interprocedural region after exposing short symbolic
  // tails and proving an X/Y/Z-preserving selector-charge ABI. The complete
  // candidate, not an expanded intermediate, competes on final size.
  bool callee_hole_boundary_normalization = false;
  // Keep one proof-valid region form through the later layout stages even
  // when another form is locally smaller. Automatic search compares at most
  // three forms of its finalized, over-budget incumbent, not every root.
  CalleeHoleRegionChoice callee_hole_region_choice =
      CalleeHoleRegionChoice::LocalMinimum;
  // Move a proved dead/common literal across a selector charge only in an
  // independently finalized candidate. Local savings can disturb anchors.
  bool selector_charge_literal_sinking = false;
  // Recolor equal-shaped terminal regions as one allocation/sharing package.
  // Automatic search retains the ordinary finalized incumbent independently.
  bool register_aware_tail_sharing = false;
  bool disable_interprocedural_opts = false;
  bool coalesce_copies = false;
  // Run a dedicated first IR phase that uses a bounded exact-return-stack
  // proof for the store→symbolic-call→overwrite shape. It refuses numeric or
  // already materialized indirect targets; the finalization transaction owns
  // those forms. Removing the store can surrender more profitable layout
  // coincidences, so candidate search decides per program.
  bool exact_stack_dead_store_elimination = false;
  // Exact terminal erasure competes on final layout, not local deletion count.
  bool exact_terminal_dead_code_elimination = false;
  // Admit a two-producer selector-seed rewrite with no immediate cell saving.
  // Automatic search enables it only on a separate regenerated candidate and
  // requires a strictly smaller proof-valid final artifact before selection.
  bool allow_size_neutral_selector_seed_reuse = false;
  bool aggressive_indirect_call_threshold = false;
  bool dual_use_constant_indirect_flow = false;
  bool aggressive_post_layout_indirect_flow = false;
  bool return_stack_script = false;
  // Internal competing lowering. Also determines the layout cache key.
  bool normalize_private_countdowns = false;
  bool disable_return_stack_script = false;
  bool disable_return_suffix_gadget = false;
  // Candidate-search phase ordering: first converge proved register/value
  // cleanup without materializing flow addresses, then let callee-hole
  // extraction establish a shared skeleton before return-suffix
  // canonicalization inspects it on the next fixed-point iteration. The
  // ordinary ordering remains a competing final-size candidate.
  bool defer_return_suffix_until_callee_hole = false;
  // Internal final-layout frontier control. Zero keeps every jointly proved
  // natural target; a positive value bounds simultaneous helper anchors so
  // downstream layout composition can compare locally non-dominating forms.
  std::size_t maximum_natural_target_anchors = 0;
  // Opt-out used by focused unit tests that pin a specific mid-level lowering
  // (e.g. shared-helper / direct-ПП structure). The aggressive post-layout
  // indirect-flow rescue is enabled by default for every program; setting this
  // suppresses only that late repacking while leaving the rest of candidate
  // search (helper sharing, etc.) intact.
  bool disable_aggressive_post_layout = false;
  bool preloaded_indirect_flow = false;
  // Allow the post-layout indirect-flow rescue to convert FORWARD direct
  // transfers (target after the call site) into 1-cell indirect calls/jumps
  // through a register whose value resolves to that forward address. Runtime
  // К ПП/К БП is direction-agnostic; correctness is still guaranteed because
  // every rewrite is validated to decode to the proven target address.
  bool forward_indirect_flow = false;
  bool runtime_indirect_call_flow = false;
  bool general_constant_preloads = false;
  // Reuse a physically unused R0-RE after IR cleanup for a proved ordinary
  // literal. Compete against flow-selector allocation on final artifact size.
  bool late_literal_preloads = false;
  bool stack_resident_temps = false;
  bool share_logical_flag_stores = false;
  bool share_random_cell = false;
  bool startup_aware_constant_preloads = false;
  bool guarded_prologue_gadgets = false;
  bool shared_bit_mask_helper_calls = false;
  bool compact_bit_mask_helper_body = false;
  bool signed_abs_match_pairs = false;
  bool synthesize_parametric_siblings = false;
  bool witnessed_bitmap_processors = false;
  bool pack_counter_stripes = false;
  bool sentinel_decimal_pack = false;
  // Pack simultaneously-live bounded scalars into fixed-width decimal fields.
  // Automatic candidates are filtered by the ordinary CFG register-liveness
  // coalescer and still compete on final emitted size.
  bool bounded_decimal_tuple_pack = false;
  bool trig_fractional_pack = false;
  bool sign_pack_state = false;
  bool packed_score_accumulator_helpers = false;
  // Keep otherwise-inline single-use procedures available to the generic
  // packed-score shared-tail lowerer. Candidate search compares the complete
  // out-of-line artifact with the ordinary inline form before selection.
  bool outline_single_use_packed_score_shared_tails = false;
  bool canonicalize_repeated_unary_update_args = false;
  bool alternating_sign_toggle_args = false;
  // Close the main program loop with one-cell empty-stack В/О returns behind
  // a В/О pad at physical 00 (the MK-61 continues at 01 after an empty-stack
  // В/О; see emulator_vo_empty_continuation_facts). Only applies when the
  // main loop head is the very first emitted command.
  bool empty_stack_loop_return = false;
  bool x_param_value_functions = false;
  // Extend caller-preloaded indexed updates to ordinary continuations. The
  // selector placement changes the whole layout, so retain the ordinary ABI
  // as a separately finalized competitor instead of trusting local savings.
  bool preloaded_indexed_update_prefix = false;
  // A helper-tail operand ABI with independently proved caller-side repairs.
  // Compare its complete final layout with the ordinary helper-root ABI.
  bool helper_callsite_operand_repair = false;
  // Reuse anonymous expression operands already proved to be in X. A local
  // saving may disturb final layout, so keep the ordinary scheduler candidate.
  bool cached_expression_operand_forwarding = false;
  // Canonicalize unit-literal X parameters once in the callee so callers may
  // forward any already-live value with the required sign. Keep this as a
  // layout candidate: the extra callee cell can prevent address packing.
  bool sign_normalized_x_param = false;
  bool x_param_y_stack_stored_entry = false;
  bool stack_argument_helper_entries = false;
  // Try a shared-expression ABI that forwards one proved current-X argument.
  // This remains a separate measured candidate because a narrower helper can
  // preserve final-layout geometry that a locally smaller X/Y ABI disturbs.
  bool single_x_expression_helper_entries = false;
  bool stack_argument_function_entries = false;
  bool stack_through_function_entries = false;
  bool stack_ssa_function_entries = false;
  bool branch_y_payload_forwarding = false;
  bool inline_floor_packed_row_expressions = false;
  bool unroll_counted_loops = false;
  bool setup_only_counted_loop_init = false;
  bool domain_error_guards = false;
  bool show_read_guarded_transfer = false;
  bool comparison_guarded_update_selectors = false;
  bool recall_stored_input_after_decrement = false;
  bool aggressive_indirect_call = false;
  bool dead_source_residual_temp_reuse = false;
  bool hoist_shared_helpers = false;
  bool hoist_procs = false;
  bool order_procs_by_call_count = false;
  std::string proc_layout_strategy;
  // A fixed guarded-copy schedule is a replay root, not a second search.
  // Empty selects automatic search, zero selects the canonical readback order.
  std::optional<std::size_t> guarded_copy_order;
  bool disable_candidate_search = false;
  bool fast_candidate_search = true;
  int fast_candidate_threshold_ms = 500;
  // Compete with eager scratch allocation; never force a particular register map.
  bool defer_temporary_registers = false;
  bool collect_coalesce_shares = false;
  // Internal two-pass source allocator. The probe permits provisional physical
  // aliases solely to emit a complete logical access trace; a normal compile
  // then re-lowers from source using the proved final assignment below.
  bool collect_logical_register_allocation = false;
  // Speculative compact coloring of the same logical interference graph.
  // Ignore soft physical preferences and request a greedy witness only;
  // fixed hardware constraints and regenerated-assignment proofs still apply.
  bool compact_logical_register_allocation = false;
  // Internal collection-only ABI repair: old assignments are preferences in a
  // fresh graph, never inherited sharing certificates. Regeneration still
  // uses ordinary hard assignments and the complete interference verifier.
  bool repair_logical_register_assignment_preferences = false;
  // Same-width hardware constant rematerialization; compare only final layouts.
  bool zero_underflow_constant_rematerialization = false;
  // Independent complete-search root, not an explicit lowering variant.
  bool zero_underflow_optimizer_root = false;
  // Keep low-cost FL/indirect-selector classes while compacting logical
  // values. This is a separately finalized candidate, not a hard source hint.
  bool preserve_logical_register_instruction_classes = false;
  // Remove stores in the logical namespace before coloring, and replay that
  // cleanup before verifying/emitting a forced assignment. This is separate
  // from compact coloring so the original finalized candidate remains available.
  bool logical_register_dead_store_elimination = false;
  // Requested setup-time constant preloads. This is optimizer intent, not a
  // proof artifact: indirect-flow gates must still prove branch selectors from
  // final PreloadReport entries rather than trusting this map.
  std::map<std::string, std::string> preloaded_constant_registers;
  // Candidate-wide resource constraint, not a fixed lowering request.
  // Suppressing a pool value alone must leave automatic search enabled.
  std::set<std::string> suppress_constant_preloads;
  // Suppressed values whose former preload slots must remain free for later
  // layout-owned uses instead of being backfilled by lower-ranked constants.
  std::set<std::string> reserve_suppressed_constant_preload_slots;
  std::vector<FractionalConstantSelectorPlan> fractional_constant_selectors;
  // When true, the lowering omits the `К {x}` fractional-recovery op that
  // normally restores a dual-use register's data value after its integer part
  // has been retuned to an address. This is only sound when the integer part is
  // erased before every data read (the reference program relies on exactly
  // this). Static candidate selection treats this as dangerous unless final
  // artifacts prove the erase happens before any arithmetic consumer.
  bool assume_dead_selector_integer_part = false;
  // Solved computed-dispatch plans (one per rewritten match). Default empty:
  // normal compiles keep the compare-chain lowering untouched.
  std::vector<SynthesizedDispatchPlan> synthesized_dispatch_plans;
  std::vector<std::string> force_fractional_constant_selector_preloads;
  std::vector<std::string> pack_counter_stripe_names;
  std::vector<std::string> sentinel_decimal_pack_names;
  std::vector<std::string> bounded_decimal_tuple_pack_names;
  std::vector<std::string> trig_fractional_pack_names;
  std::vector<SignPackedStatePlan> sign_packed_state_plans;
  std::vector<RegisterShare> forced_register_shares;
  std::vector<LogicalRegisterAssignment> forced_logical_register_assignments;
  // Diagnostic controls. Neither changes the target's program memory budget.
  std::string disabled_optimization;
  std::size_t finite_domain_work_limit = finite_domain_default_work;
};

inline FeatureProfile effective_optimizer_feature_profile(const CompileOptions& options) {
  return options.optimizer_feature_profile_override.value_or(options.feature_profile);
}

struct OptimizerLayoutContinuation;

struct CompileResult {
  bool implemented = false;
  FeatureProfile feature_profile = FeatureProfile::Standard;
  std::optional<int> budget;
  std::vector<Diagnostic> diagnostics;
  std::vector<std::string> warnings;
  std::vector<MachineItem> items;
  std::vector<ManualInteractionProtocolFact> interaction_protocols;
  std::vector<ResolvedStep> steps;
  std::map<std::string, std::string> registers;
  std::map<std::string, std::string> labels;
  std::vector<PreloadReport> preloads;
  std::vector<ManualSetupInput> manual_setup_inputs;
  std::optional<ManualStartupSequenceReport> manual_startup_sequence;
  std::vector<OptimizationReport> optimizations;
  std::optional<ReferenceReport> reference;
  OptimizerReport optimizer;
  IrReport ir;
  RuntimeCostReport runtime_cost;
  SizeAttributionReport size_attribution;
  std::vector<CandidateReport> candidates;
  std::vector<MachineFeatureUseReport> machine_features_used;
  std::vector<ProofReport> proofs;
  std::vector<EmulatorFactReport> emulator_facts;
  std::vector<CandidateReport> rejected_candidates;
  std::optional<SetupProgramReport> setup_program;
  std::optional<std::string> expected_mode;
  // A setup check alone does not constrain the angle switch after startup.
  bool runtime_angle_fixed = false;
  std::vector<RegisterShare> coalesce_shares;
  std::vector<LogicalRegisterAssignment> logical_register_assignments;
  std::string hex;
  std::string listing;
  std::string setup_hex;
  std::string setup_listing;
  // Immutable, compiler-private IR checkpoints. Copies/cache hits retain the
  // same continuation; public reports contain only closed selected artifacts.
  std::shared_ptr<const OptimizerLayoutContinuation> layout_search_continuation;
  std::vector<OptimizationDecision> optimization_decisions;
};

CompileResult compile_source_stub(std::string source, const CompileOptions& options);
std::string diagnostic_severity_name(DiagnosticSeverity severity);

} // namespace mkpro
