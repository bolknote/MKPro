#pragma once

#include "mkpro/core/ast.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/result.hpp"

#include <compare>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mkpro {

struct GridNormKey {
  int width;
  bool fractional = false;
  auto operator<=>(const GridNormKey&) const = default;
};

struct SpatialSumHelperRequest {
  std::string key;
  std::string label;
  std::string mask;
  Expression cell;
  std::string counter;
  std::string operation;
};

struct SpatialLineProgressionHelperRequest {
  std::string key;
  std::string label;
  std::string mask;
  Expression cell;
  std::string counter;
  std::string operation;
};

struct LineCountHelperRequest {
  std::string key;
  std::string label;
  Expression cell;
  V2Board board;
  std::string counter;
};

struct SpatialHitHelperRequest {
  std::string mask;
  std::string scratch;
  std::string label;
  bool check_line_bounds = false;
};

struct TerminalTailHelperRequest {
  std::string key;
  std::string label;
  std::vector<V2Statement> body;
  int line = 0;
};

struct LiteralDisplayHelperRequest {
  std::string key;
  std::string label;
  std::string literal;
  int line = 0;
};

struct PackedDisplayHelperRequest {
  std::string key;
  std::string label;
  V2Statement statement;
  int line = 0;
};

struct DisplayByteHelperRequest {
  std::string key;
  std::string label;
  V2Statement statement;
  int line = 0;
};

struct ShowSequenceHelperRequest {
  std::string key;
  std::string label;
  V2Statement first;
  V2Statement second;
  int line = 0;
};

struct RandomCellHelperRequest {
  std::string key;
  std::string label;
  Expression expr;
  int line = 0;
};

struct ExpressionHelperRequest {
  std::string key;
  std::string label;
  Expression expr;
  int line = 0;
};

struct ExpressionHelperStackEntryRequest {
  std::string key;
  std::string helper_label;
  std::string entry_label;
  std::vector<std::string> temps;
  int call_sites = 0;
};

enum class FunctionStackEntryAbi {
  StackExpression,
  MaterializedRegisters,
  StackThrough,
  StackSsaGuarded,
};

struct FunctionStackEntryPlan {
  std::vector<std::string> params;
  int call_sites = 0;
  int total_call_sites = 0;
  bool primary = false;
  FunctionStackEntryAbi abi = FunctionStackEntryAbi::StackExpression;
  bool preserves_caller_y = false;
};

struct RuleStackInputEntryPlan {
  std::string input;
  int call_sites = 0;
  int total_call_sites = 0;
  bool primary = false;
};

struct PredecrementIndexedStackRulePlan {
  std::string input;
  std::string selector;
  std::string bank_key;
  int call_sites = 0;
  int estimated_savings = 0;
};

struct PredecrementIndexedStackProducerPlan {
  std::string rule;
  std::string input;
  std::string bank_element;
  int bank_index = 0;
};

struct NearAnyHelperRequest {
  std::string key;
  std::string label;
  std::string kind = "near_any";
  Expression value;
  Expression radius;
  int line = 0;
};

struct NearAnyHelperStats {
  int candidate_count = 0;
  int condition_count = 0;
  int ordinary_cost = 0;
  int helper_call_cost = 0;
  int helper_cost = 0;
};

struct XParamProcLowering {
  std::string param;
  V2Statement first;
  std::string kind;
  std::string other;
};

struct XParamYStackProcLowering {
  std::string x_param;
  std::string y_name;
};

struct BankSelectorCacheEntry {
  std::size_t next_item = 0;
  std::string key;
  std::set<std::string> deps;
  std::string base;
  std::string index_text;
  int offset = 0;
};

struct DeferredValueMaterialization {
  Expression value;
  int source_line = 0;
  bool demand_driven = false;
  bool evaluated = false;
  std::size_t store_insertion_index = 0;
};

struct LoweringContext {
  MachineEmitter emitter;
  const V2Program* program = nullptr;
  // Built lazily for this immutable source program and shared by speculative layouts.
  using LiveAfter = std::map<const V2Statement*, std::set<std::string>>;
  std::shared_ptr<const LiveAfter> source_live_after;
  FeatureProfile feature_profile = FeatureProfile::Standard;
  std::optional<FeatureProfile> register_allocation_profile;
  FeatureProfile allocation_profile() const {
    if (register_allocation_profile &&
        feature_profile_max_register_index(*register_allocation_profile) <
            feature_profile_max_register_index(feature_profile))
      return *register_allocation_profile;
    return feature_profile;
  }
  // Internal standard-target proof probe: allocate R0..Re with the ordinary
  // standard policy, then use Rf only as one overflow color. A proved forced
  // share must eliminate Rf before standard lowering continues.
  bool standard_rf_overflow_allocation = false;
  bool provisional_logical_register_allocation = false;
  int provisional_logical_register_cursor = 0;
  std::map<std::string, int> forced_logical_register_indices;
  std::set<std::string> forced_logical_preload_owners;
  bool apply_forced_logical_register_indices = false;
  std::set<std::string> logical_register_variables;
  std::map<std::string, int> logical_fixed_registers;
  std::map<std::string, int> logical_preferred_registers;
  std::map<std::string, std::string> registers;
  std::map<std::string, int> register_index_by_name;
  // Original logical owners whose entry value must win when a forced lifetime
  // share makes several source names resolve to one physical preload.
  std::map<int, std::set<std::string>> forced_share_preload_owners;
  std::map<std::string, const V2Rule*> rules;
  std::map<std::string, int> proc_call_counts;
  std::map<std::string, int> known_zero_proc_call_counts;
  std::set<std::string> inline_statement_rules;
  std::set<std::pair<std::string, int>> terminal_underflow_unit_decrements;
  std::map<std::string, XParamProcLowering> x_param_procs;
  // Procedures whose single X parameter is proved to be a sign-only value.
  // Their callers may forward any value with the requested nonzero sign; the
  // callee canonicalizes it to +/-1 once at entry.
  std::set<std::string> sign_normalized_x_param_procs;
  std::map<std::string, XParamYStackProcLowering> x_param_y_stack_procs;
  std::optional<std::string> current_y_variable;
  // Subset of MachineEmitter::current_x_aliases whose register memory is
  // proved to contain the same value. A plain mark_current_x() is only a stack
  // fact; emit_recall()/emit_store() establish memory synchronization.
  std::set<std::string> current_x_memory_aliases;
  // Sign proof for the current named X value: -1, 0 (unknown/zero), or +1.
  // It is consumed only together with a matching current_x_variable fact.
  int current_x_known_sign = 0;
  // Pure definitions whose evaluation is delayed until the first real
  // lowering-time recall. The register is materialized at that point, so all
  // later readers retain ordinary semantics; generic IR DSE removes the store
  // when that first reader is also the last one before an overwrite.
  std::map<std::string, DeferredValueMaterialization> deferred_values;
  std::vector<std::string> deferred_value_order;
  const std::vector<V2Statement>* deferred_value_block = nullptr;
  std::size_t deferred_value_region_end = 0;
  std::set<std::string> ephemeral_input_targets;
  std::set<std::string> required_input_storage;
  std::map<std::string, Expression> loop_prompt_initials;
  std::map<int, std::string> loop_prompt_by_line;
  std::map<std::string, std::string> loop_prompt_inputs;
  std::set<std::string> stack_only_state_fields;
  std::set<std::string> inline_call_stack;
  std::map<std::string, const V2StateField*> state_fields;
  // Counter declarations do not clamp writes. Instruction selection must
  // only assume a declared interval if every store preserves it.
  std::set<std::string> unstable_scalar_ranges;
  std::vector<ManualInteractionProtocolFact> interaction_protocols;
  std::map<const V2Statement*, ManualInteractionAnchor> prompt_interaction_anchors;
  std::map<const V2Statement*, ManualInteractionAnchor> entered_interaction_anchors;
  std::map<std::string, std::set<int>> path_excluded_numeric_values;
  std::map<std::string, const V2Board*> boards;
  std::map<std::string, const V2World*> worlds;
  std::map<std::string, const V2StateField*> state_banks;
  std::set<std::string> random_values;
  std::set<std::string> random_results;
  // Values which can carry the full exponent range of keyboard input.
  std::set<std::string> input_values;
  std::set<std::string> input_results;
  // Only live while lowering the immediate straight-line consumer.
  const V2Statement* preceding_draw = nullptr;
  std::map<std::string, BankSelectorCacheEntry> bank_selector_cache;
  std::map<std::string, std::vector<std::string>> segmented_cells;
  std::set<std::string> scaled_coord_lists;
  std::set<std::string> scaled_coord_cell_names;
  std::set<std::string> scaled_coord_line_count_targets;
  std::set<std::string> scaled_coord_variables;
  std::set<std::string> removable_coord_lists;
  std::map<std::string, int> line_count_group_counts;
  std::map<std::string, std::string> line_count_helper_labels;
  std::vector<LineCountHelperRequest> line_count_helpers;
  std::map<std::string, std::string> segmented_hit_helpers;
  std::vector<std::string> segmented_hit_helper_order;
  std::map<std::string, std::string> bit_mask_helper_labels;
  std::vector<std::string> bit_mask_helper_order;
  std::optional<std::string> bit_mask_helper_scratch;
  // Reserved temporary, dead between complete scalar updates.
  std::optional<std::string> idle_scalar_scratch;
  std::optional<std::string> packed_bcd_split_helper_label;
  std::optional<std::string> packed_bcd_full_helper_label;
  std::optional<std::string> packed_bcd_low_mask;
  std::optional<std::string> packed_bcd_full_mask;
  std::optional<std::string> packed_bcd_loop_back_selector;
  int bit_mask_helper_calls = 0;
  int bit_mask_condition_helper_calls = 0;
  // Set only when the constant folder binds an explicit center to a shared helper.
  std::string packed_score_center;
  std::optional<std::string> packed_score_helper;
  std::optional<std::string> packed_score_accumulator_helper;
  std::optional<std::string> packed_score_subtractor_accumulator_helper;
  std::set<std::string> reported_signed_packed_score_accumulator_rejections;
  std::map<std::string, std::string> spatial_sum_helper_labels;
  std::map<std::string, SpatialHitHelperRequest> spatial_hit_helpers;
  std::vector<std::string> spatial_hit_helper_order;
  std::map<std::string, std::string> indirect_helper_registers;
  std::vector<SpatialSumHelperRequest> spatial_sum_helpers;
  std::map<std::string, std::string> spatial_line_progression_helper_labels;
  std::vector<SpatialLineProgressionHelperRequest> spatial_line_progression_helpers;
  std::vector<TerminalTailHelperRequest> terminal_tail_helpers;
  std::map<std::string, int> literal_display_use_counts;
  std::map<std::string, std::string> literal_display_helper_labels;
  std::vector<LiteralDisplayHelperRequest> literal_display_helpers;
  std::map<std::string, int> packed_display_use_counts;
  std::map<std::string, std::string> packed_display_helper_labels;
  std::vector<PackedDisplayHelperRequest> packed_display_helpers;
  std::map<std::string, std::string> display_byte_helper_labels;
  std::vector<DisplayByteHelperRequest> display_byte_helpers;
  std::map<std::string, int> show_sequence_use_counts;
  std::map<std::string, std::string> show_sequence_helper_labels;
  std::vector<ShowSequenceHelperRequest> show_sequence_helpers;
  std::map<std::string, int> expression_use_counts;
  std::map<std::string, int> expression_call_counts;
  std::map<std::string, std::string> random_cell_helper_labels;
  std::vector<RandomCellHelperRequest> random_cell_helpers;
  std::map<std::string, std::string> expression_helper_labels;
  std::map<std::string, int> expression_helper_regular_call_sites;
  std::vector<ExpressionHelperRequest> expression_helpers;
  std::map<std::string, ExpressionHelperStackEntryRequest> expression_helper_stack_entries;
  std::map<std::string, std::string> expression_helper_single_x_plans;
  std::map<GridNormKey, std::string> grid_norm_helper_labels;
  std::vector<GridNormKey> grid_norm_helper_order;
  std::map<int, std::pair<std::int64_t, std::int64_t>> finite_grid_norm_domains;
  std::map<std::string, FunctionStackEntryPlan> stack_entry_functions;
  std::map<std::string, RuleStackInputEntryPlan> stack_input_rule_entries;
  std::map<std::string, PredecrementIndexedStackRulePlan>
      predecrement_indexed_stack_rules;
  std::map<int, PredecrementIndexedStackProducerPlan>
      predecrement_indexed_stack_producers;
  std::map<std::string, NearAnyHelperStats> near_any_helper_stats;
  std::map<std::string, std::string> near_any_helper_labels;
  std::vector<NearAnyHelperRequest> near_any_helpers;
  std::optional<std::string> spatial_count_counter_override;
  std::optional<std::string> tail_show_target;
  std::set<std::string> transient_show_targets;
  std::map<std::string, std::string> preloaded_numbers;
  std::vector<std::string> preloaded_number_order;
  std::map<std::string, std::string> retunable_natural_fractional_selector_prefixes;
  std::map<std::string, int> emitted_number_use_counts;
  std::map<std::string, int> proved_retunable_natural_fractional_use_counts;
  std::set<std::string> suppress_constant_preloads;
  std::set<std::string> reserve_suppressed_constant_preload_slots;
  std::optional<std::string> negative_zero_degree_register;
  std::vector<FractionalConstantSelectorPlan> fractional_constant_selectors;
  std::map<std::string, Expression> constants;
  std::map<std::string, std::string> raw_constants;
  std::vector<Diagnostic> diagnostics;
  std::vector<OptimizationReport> optimizations;
  std::optional<OptimizationReport> pending_coord_list_line_count_formatted_report_fusion;
  int constant_indexed_state_resolutions = 0;
  // All-sites integral ranges keyed by (display operation, scalar field).
  std::map<std::pair<std::string, std::string>, std::pair<int, int>> frame_field_domains;
  std::optional<std::string> current_rule_name;
  std::optional<std::string> current_loop_label;
  struct LoopTargets {
    std::string exit;
    std::string next;
  };
  std::vector<LoopTargets> loop_targets;
  bool uses_formatted_coord_report = false;
  bool segmented_bitplanes = false;
  bool segmented_line_count_scan = false;
  bool use_packed_score_helper = false;
  bool packed_score_accumulator_helpers = false;
  bool outline_single_use_packed_score_shared_tails = false;
  bool use_packed_score_accumulator_helper = false;
  bool use_packed_score_accumulator_for_singletons = false;
  bool packed_score_helper_paid_by_non_accumulator_groups = false;
  bool stack_resident_temps = false;
  bool share_logical_flag_stores = false;
  bool stack_argument_helper_entries = false;
  bool single_x_expression_helper_entries = false;
  bool setup_only_counted_loop_init = false;
  bool empty_stack_loop_return = false;
  bool x_param_value_functions = false;
  bool preloaded_indexed_update_prefix = false;
  bool cached_expression_operand_forwarding = false;
  bool sign_normalized_x_param = false;
  bool x_param_y_stack_stored_entry = false;
  bool stack_argument_function_entries = false;
  bool stack_through_function_entries = false;
  bool stack_ssa_function_entries = false;
  bool branch_y_payload_forwarding = false;
  bool shared_bit_mask_helper_calls = false;
  bool compact_bit_mask_helper_body = false;
  bool domain_error_guards = false;
  bool show_read_guarded_transfer = false;
  bool comparison_guarded_update_selectors = false;
  bool indirect_underflow_decrement = false;
  bool recall_stored_input_after_decrement = false;
  bool dead_source_residual_temp_reuse = false;
  bool single_bit_mask_op_copy_reuse = false;
  bool emitting_literal_display_helper = false;
  bool emitting_packed_display_helper = false;
  bool emitting_display_byte_helper = false;
  bool emitting_show_sequence_helper = false;
  bool emitting_random_cell_helper = false;
  bool emitting_expression_helper = false;
  bool emitting_near_any_helper = false;
  // Guarded expression regions retain calls at their evaluation point rather
  // than lifting them to unconditional statements. Protect pending operands.
  bool isolate_pending_user_call_operands = false;
  bool share_random_cell = false;
  bool hoist_shared_helpers = false;
  bool hoist_procs = false;
  bool aggressive_terminal_direct = false;
  bool aggressive_post_layout_indirect_flow = false;
  bool preloaded_indirect_flow = false;
  bool disable_candidate_search = false;
  bool free_residual_dispatch_scratch = false;
  bool defer_temporary_registers = false;
  bool invert_branch_order = false;
  bool preserve_dispatch_case_order = false;
  bool order_procs_by_call_count = false;
  bool assume_dead_selector_integer_part = false;
  std::vector<SynthesizedDispatchPlan> synthesized_dispatch_plans;
  std::string proc_layout_strategy;
};

} // namespace mkpro
