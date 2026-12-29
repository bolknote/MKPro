cmake_minimum_required(VERSION 3.25)

project(MKProNative VERSION 0.1.0 LANGUAGES CXX)

include(CTest)
find_package(Threads REQUIRED)

option(MKPRO_WARNINGS_AS_ERRORS "Treat native compiler warnings as errors" ON)
option(MKPRO_ENABLE_ASAN_UBSAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(MKPRO_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(MKPRO_STATIC "Statically link the CLI (GNU/Clang on non-Apple platforms)" OFF)
option(MKPRO_FORCE_INT128_FALLBACK "Use the software 128-bit integer even where a builtin __int128 exists" OFF)
option(MKPRO_BUILD_TOOLS "Build auxiliary research/diagnostic tools (e.g. the address solver)" OFF)
option(MKPRO_ENABLE_OPTIMIZATION_GOALS "Register aspirational optimization goals separately from regressions" OFF)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

if(MKPRO_ENABLE_ASAN_UBSAN AND MKPRO_ENABLE_TSAN)
  message(FATAL_ERROR "ASan/UBSan and TSan cannot be enabled in the same build")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(mkpro_core STATIC
  src/core/address_formula_solver.cpp
  src/core/ast_json.cpp
  src/core/callee_hole_boundary_normalization.cpp
  src/core/passes/selector_charge_literal_sinking.cpp
  src/core/compiler.cpp
  src/core/constant_folder.cpp
  src/core/guarded_tuple_witness.cpp
  src/core/constant_synthesis.cpp
  src/core/multirole_word_synthesis.cpp
  src/core/passes/idempotent_entry_prologue.cpp
  src/core/post_layout_numeric_ranges.cpp
  src/core/order_reduction_translation.cpp
  src/core/reduction_payload_guard.cpp
  src/core/reduction_payload_schedule.cpp
  src/core/unit_selector_layout.cpp
  src/core/decade_product.cpp
  src/core/post_layout_packed_sign.cpp
  src/core/raw_bcd_word.cpp
  src/core/joint_representation_search.cpp
  src/core/passes/semantic_region_folding.cpp
  src/core/cyclic_end_return.cpp
  src/core/dark_side_suffix_helper.cpp
  src/core/flow_sensitive_call_domains.cpp
  src/core/finite_return_tables.cpp
  src/core/bounded_updates.cpp
  src/core/helper_invariant_recall_hoist.cpp
  src/core/helper_semantic_alias.cpp
  src/core/emit/lowering/coord_list.cpp
  src/core/emit/lowering/display.cpp
  src/core/emit/lowering/expr.cpp
  src/core/emit/lowering_helpers.cpp
  src/core/emit/machine_emitter.cpp
  src/core/emit/lowering/proc_raw_setup.cpp
  src/core/emit/lowering/random.cpp
  src/core/emit/stack_residency_analysis.cpp
  src/core/formal_address.cpp
  src/core/resolved_address.cpp
  src/core/format.cpp
  src/core/indirect_addressing.cpp
  src/core/selector_writeback.cpp
  src/core/interprocedural_dse.cpp
  src/core/interprocedural_value_propagation.cpp
  src/core/ir.cpp
  src/core/late_bound_decimal_selector.cpp
  src/core/machine_profile.cpp
  src/core/natural_target_component_layout.cpp
  src/core/selector_vacancy_call.cpp
  src/core/mk61_trig.cpp
  src/core/opcodes.cpp
  src/core/packed_bcd_popcount.cpp
  src/core/packed_bcd_layout.cpp
  src/core/finite_display_domain.cpp
  src/core/finite_display_layout.cpp
  src/core/ms_affine.cpp
  src/core/parser.cpp
  src/core/phase_selector_materializer.cpp
  src/core/passes/arithmetic_if.cpp
  src/core/passes/branch_target_x_reuse.cpp
  src/core/passes/call_continuation_composition.cpp
  src/core/passes/common_processor_factoring.cpp
  src/core/passes/contextual_copy_layout.cpp
  src/core/passes/contextual_copy_transport.cpp
  src/core/passes/cfg.cpp
  src/core/passes/conditional_branch_trampoline.cpp
  src/core/passes/constant_folding.cpp
  src/core/passes/finite_domain.cpp
  src/core/passes/hardware_representations.cpp
  src/core/passes/private_countdown.cpp
  src/core/passes/hardware_domains.cpp
  src/core/passes/sign_projection.cpp
  src/core/passes/exact_decimal_remainder.cpp
  src/core/passes/cse_display_block.cpp
  src/core/passes/dead_code_after_halt.cpp
  src/core/passes/dead_proc_elimination.cpp
  src/core/passes/dead_store_before_commutative.cpp
  src/core/passes/dead_store_elimination.cpp
  src/core/passes/duplicate_failure_tail.cpp
  src/core/passes/entry_stack_input_reuse.cpp
  src/core/passes/flow_x_reuse.cpp
  src/core/passes/entry_counter_seed.cpp
  src/core/passes/helpers.cpp
  src/core/passes/indirect_addressing.cpp
  src/core/passes/indirect_selector_integer_part.cpp
  src/core/passes/indirect_selector_seed_reuse.cpp
  src/core/passes/finite_mode_representation.cpp
  src/core/passes/helper_entry_store_factoring.cpp
  src/core/passes/selector_data_literal_coalescing.cpp
  src/core/passes/index.cpp
  src/core/passes/verify_rewrite.cpp
  src/core/passes/jump_thread.cpp
  src/core/passes/jump_to_next.cpp
  src/core/passes/last_x_reuse.cpp
  src/core/passes/liveness_analysis.cpp
  src/core/passes/outline.cpp
  src/core/passes/pre_shift_stack_lift.cpp
  src/core/passes/preloaded_indirect_flow.cpp
  src/core/passes/r0_fractional_sentinel.cpp
  src/core/passes/recall_removal.cpp
  src/core/passes/register_coalesce.cpp
  src/core/passes/register_web_coalesce.cpp
  src/core/passes/redundant_prologue.cpp
  src/core/passes/redundant_literal_reload.cpp
  src/core/passes/return_suffix_gadget.cpp
  src/core/passes/return_trampoline.cpp
  src/core/passes/return_zero_jump.cpp
  src/core/passes/shared_call_tail.cpp
  src/core/passes/shared_straight_line_helper.cpp
  src/core/passes/shared_terminal_tail.cpp
  src/core/passes/store_recall_peephole.cpp
  src/core/passes/tail_branch_inversion.cpp
  src/core/passes/tail_call.cpp
  src/core/passes/vp_splice.cpp
  src/core/passes/vp_x2_peephole.cpp
  src/core/passes/x2_dead_restore_before_overwrite.cpp
  src/core/passes/x2_hidden_temp_restore.cpp
  src/core/passes/x2_literal_restore.cpp
  src/core/passes/x2_noop_restore.cpp
  src/core/post_layout_control_flow.cpp
  src/core/post_layout_indirect_flow.cpp
  src/core/runtime_cost.cpp
  src/core/raw_bcd_unary_selector.cpp
  src/core/register_allocator.cpp
  src/core/return_stack_script.cpp
  src/core/rule_cfg.cpp
  src/core/source_effects.cpp
  src/core/rules.cpp
  src/core/shared_helper_continuation.cpp
  src/core/shared_helper_dual_mode_layout.cpp
  src/core/shared_helper_wrapper.cpp
  src/core/stable_register_value_flow.cpp
  src/core/post_layout_progress_bounds.cpp
  src/core/state_banks.cpp
  src/core/super_dark_layout.cpp
  src/core/terminal_report_tail.cpp
  src/core/terminal_cyclic_layout.cpp
  src/core/integer_bounds.cpp
  src/core/v2_const.cpp
  src/oracle.cpp
  src/stub_compiler.cpp
)
target_include_directories(mkpro_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_features(mkpro_core PUBLIC cxx_std_23)
target_link_libraries(mkpro_core PUBLIC Threads::Threads)
if(UNIX AND NOT APPLE)
  # Some Unix libcs keep math routines outside the default C++ link set.
  target_link_libraries(mkpro_core PUBLIC m)
endif()

add_library(mkpro_debug STATIC
  # CLI/debug/regression behavior digest and emulator-backed validation helpers.
  # Keep this target separate from mkpro_core so optimizer candidate selection
  # cannot grow an implicit emulator dependency through the production core
  # target.
  src/core/compiler_behavior_digest.cpp
  src/emulator/mk61.cpp
  src/emulator/rom.cpp
)
target_link_libraries(mkpro_debug PUBLIC mkpro_core)
target_compile_features(mkpro_debug PUBLIC cxx_std_23)

add_executable(mkpro-native src/main.cpp)
target_link_libraries(mkpro-native PRIVATE mkpro_debug)

add_executable(mkpro_semantic_runner EXCLUDE_FROM_ALL tools/semantic_runner.cpp)
target_link_libraries(mkpro_semantic_runner PRIVATE mkpro_debug)
add_custom_target(mkpro_cli DEPENDS mkpro-native)

add_executable(mkpro_tests
  tests/address_formula_solver_test.cpp
  tests/computed_dispatch_test.cpp
  tests/arithmetic_if_pass_test.cpp
  tests/bit_mask_quotient_reuse_test.cpp
  tests/board_width_macros_test.cpp
  tests/emulator_grid_norm_test.cpp
  tests/branch_target_x_reuse_pass_test.cpp
  tests/cfg_test.cpp
  tests/compiler_coord_list_test.cpp
  tests/examples_contract_test.cpp
  tests/compiler_display_test.cpp
  tests/display_fields_test.cpp
  tests/finite_return_table_test.cpp
  tests/bounded_updates_test.cpp
  tests/compiler_test.cpp
  tests/logical_conditions_test.cpp
  tests/loop_control_test.cpp
  tests/expression_operators_test.cpp
  tests/language_semantics_test.cpp
  tests/semantic_contract_test.cpp
  tests/random_ranges_test.cpp
  tests/counted_loop_unroll_test.cpp
  tests/example_sizes_test.cpp
  tests/constant_folding_test.cpp
  tests/cse_display_block_test.cpp
  tests/cyclic_end_return_test.cpp
  tests/dangerous_loading_size_report_test.cpp
  tests/dark_side_suffix_helper_test.cpp
  tests/helper_invariant_recall_hoist_test.cpp
  tests/helper_semantic_alias_compiler_test.cpp
  tests/helper_semantic_alias_test.cpp
  tests/dead_code_after_halt_test.cpp
  tests/dead_proc_elimination_test.cpp
  tests/dead_store_before_commutative_test.cpp
  tests/dead_store_elimination_test.cpp
  tests/finalization_selector_bounds_test.cpp
  tests/fractional_selector_bounds_test.cpp
  tests/display_byte_helper_test.cpp
  tests/display_lowering_test.cpp
  tests/duplicate_failure_tail_test.cpp
  tests/emitter_test.cpp
  tests/entry_stack_input_reuse_test.cpp
  tests/entry_stack_input_reuse_contract_test.cpp
  tests/exact_decimal_arithmetic_test.cpp
  tests/emulator_bitmask_facts_test.cpp
  tests/emulator_constants_dual_use_test.cpp
  tests/emulator_domain_error_guard_test.cpp
  tests/emulator_display_byte_test.cpp
  tests/emulator_fractional_r0_test.cpp
  tests/emulator_hex_arithmetic_facts_test.cpp
  tests/emulator_clock_test.cpp
  tests/emulator_fox_hunt_100_test.cpp
  tests/emulator_function_equivalence_test.cpp
  tests/emulator_functions_demo_test.cpp
  tests/emulator_jack_pot_test.cpp
  tests/emulator_labyrinth777_test.cpp
  tests/emulator_procedure_state_store_test.cpp
  tests/emulator_teleport_test.cpp
  tests/emulator_tic_tac_toe_test.cpp
  tests/emulator_wumpus_test.cpp
  tests/emulator_fl_counter_test.cpp
  tests/emulator_if_chain_dispatch_test.cpp
  tests/emulator_indirect_flow_equivalence_test.cpp
  tests/emulator_indirect_incdec_test.cpp
  tests/emulator_int_frac_shared_tail_test.cpp
  tests/emulator_interprocedural_equivalence_test.cpp
  tests/emulator_zagaday_tsifru_test.cpp
  tests/emulator_shared_binary_operand_test.cpp
  tests/language_fuzz_regression_test.cpp
  tests/emulator_log_selector_premise_test.cpp
  tests/emulator_mk61_test.cpp
  tests/emulator_chet_nechet_test.cpp
  tests/emulator_nekromant_test.cpp
  tests/finite_display_test.cpp
  tests/optimizer_generality_test.cpp
  tests/emulator_near_any_helper_test.cpp
  tests/emulator_number_entry_concat_test.cpp
  tests/emulator_indexed_packed_pow10_test.cpp
  tests/sign_toggle_arg_test.cpp
  tests/callee_hole_helper_test.cpp
  tests/selector_charge_literal_sinking_test.cpp
  tests/callee_hole_boundary_normalization_test.cpp
  tests/emulator_packed_position_test.cpp
  tests/emulator_recall_side_effects_test.cpp
  tests/emulator_regression_test.cpp
  tests/emulator_rom_test.cpp
  tests/emulator_stack_dup_test.cpp
  tests/emulator_stack_resident_equivalence_test.cpp
  tests/emulator_super_dark_test.cpp
  tests/emulator_vo_return_test.cpp
  tests/emulator_vp_splice_equivalence_test.cpp
  tests/emulator_x2_dead_restore_test.cpp
  tests/emulator_x2_preloaded_constant_test.cpp
  tests/emulator_x2_restore_context_test.cpp
  tests/emulator_z_stack_derived_tail_test.cpp
  tests/example_parity_test.cpp
  tests/expression_helper_test.cpp
  tests/fl_dead_flag_branch_test.cpp
  tests/expression_lowering_test.cpp
  tests/flow_structure_passes_test.cpp
  tests/flow_x_reuse_pass_test.cpp
  tests/formal_address_test.cpp
  tests/virtual_address_test.cpp
  tests/format_test.cpp
  tests/functions_test.cpp
  tests/indirect_addressing_test.cpp
  tests/indirect_selector_integer_part_test.cpp
  tests/inline_floor_packed_row_test.cpp
  tests/ir_round_trip_test.cpp
  tests/golden_listing_contract_test.cpp
  tests/last_x_reuse_test.cpp
  tests/late_bound_decimal_selector_test.cpp
  tests/natural_target_component_layout_test.cpp
  tests/shared_helper_wrapper_test.cpp
  tests/liveness_analysis_test.cpp
  tests/lowering_helpers_test.cpp
  tests/machine_profile_test.cpp
  tests/match_blocks_test.cpp
  tests/automatic_minmax_test.cpp
  tests/mk61_trig_test.cpp
  tests/opcodes_test.cpp
  tests/oracle_test.cpp
  tests/packed_counter_stripes_test.cpp
  tests/packed_display_helper_test.cpp
  tests/packed_score_helper_test.cpp
  tests/setup_format_contract_test.cpp
  tests/parser_test.cpp
  tests/phase_selector_materializer_test.cpp
  tests/indirect_selector_seed_reuse_test.cpp
  tests/exact_decimal_remainder_test.cpp
  tests/passes_test.cpp
  tests/post_layout_control_flow_test.cpp
  tests/stable_selector_continuations_test.cpp
  tests/stable_register_value_flow_test.cpp
  tests/post_layout_indirect_flow_test.cpp
  tests/raw_bcd_unary_selector_test.cpp
  tests/r0_fractional_sentinel_test.cpp
  tests/random_cell_helper_test.cpp
  tests/recall_removal_test.cpp
  tests/residual_elseif_test.cpp
  tests/residual_temp_test.cpp
  tests/return_stack_script_test.cpp
  tests/runtime_cost_test.cpp
  tests/register_allocator_test.cpp
  tests/register_coalesce_pass_test.cpp
  tests/register_aware_tail_test.cpp
  tests/rules_test.cpp
  tests/minmax_test.cpp
  tests/segmented_bitplane_test.cpp
  tests/setup_program_test.cpp
  tests/terminal_report_tail_test.cpp
  tests/terminal_cyclic_layout_test.cpp
  tests/typed_indirect_facts_test.cpp
  tests/setup_only_counted_loop_test.cpp
  tests/store_recall_peephole_pass_test.cpp
  tests/show_read_guarded_transfer_test.cpp
  tests/show_sequence_helper_test.cpp
  tests/show_optimization_contract_test.cpp
  tests/small_set_condition_test.cpp
  tests/spatial_helpers_test.cpp
  tests/state_banks_test.cpp
  tests/state_init_counted_loop_test.cpp
  tests/stack_residency_test.cpp
  tests/int128_test.cpp
  tests/strict_allocation_test.cpp
  tests/style_lints_test.cpp
  tests/super_dark_layout_test.cpp
  tests/test_main.cpp
  tests/trig_fractional_pack_test.cpp
  tests/tic_tac_toe_4x4_reference_test.cpp
  tests/tic_tac_toe_4x4_marking_test.cpp
  tests/stack_carried_index_prefix_test.cpp
  tests/retained_operand_update_compare_test.cpp
  tests/v2_const_test.cpp
  tests/x2_register_dataflow_test.cpp
  tests/x2_shape_data_model_test.cpp
  tests/x2_display_cluster_test.cpp
  tests/x2_structural_unary_test.cpp
  tests/x2_structural_bitwise_test.cpp
  tests/x2_structural_hex_binary_test.cpp
  tests/x2_stable_expression_test.cpp
  tests/x2_state_builders_test.cpp
  tests/x2_vp_splice_test.cpp
  tests/x2_vp_entry_test.cpp
  tests/x2_transfer_plain_test.cpp
  tests/x2_value_dataflow_test.cpp
  tests/x2_join_test.cpp
  tests/x2_noop_restore_test.cpp
  tests/x2_hidden_temp_restore_test.cpp
  tests/x2_literal_restore_test.cpp
  tests/x2_preloaded_constant_test.cpp
  tests/vp_x2_peephole_test.cpp
  tests/vp_splice_pass_test.cpp
  tests/pre_shift_stack_lift_pass_test.cpp
  tests/matched_return_stack_lift_test.cpp
  tests/redundant_literal_reload_test.cpp
)
target_link_libraries(mkpro_tests PRIVATE mkpro_debug)

get_filename_component(MKPRO_REPOSITORY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

add_executable(mkpro_validate_trig tools/validate_mk61_trig.cpp)
target_link_libraries(mkpro_validate_trig PRIVATE mkpro_debug)
add_test(
  NAME mkpro.validate_trig
  COMMAND mkpro_validate_trig --source-root ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set_tests_properties(mkpro.validate_trig PROPERTIES
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(MKPRO_NATIVE_TEST_NAMES
  emulator_fox_hunt_100_optimized_loop_returns_to_input
  address_formula_solver_synthesizes_dispatch
  address_formula_solver_verifies_static_proof_obligations
  computed_dispatch_targets_survive_dead_code_elimination
  computed_dispatch_discovery_keeps_program_correct
  guarded_computed_dispatch_default_discovery_keeps_program_correct
  optimizer_analysis_reports_sign_pack_and_address_formula_opportunities
  optimizer_analysis_reports_decimal_and_multi_sign_pack_opportunities
  state_packing_rewrite_options_affect_lowering
  optimizer_static_proof_gate_rejects_unproved_dangerous_candidates
  optimizer_translation_unit_stays_emulator_free
  arithmetic_if_matches_typescript_contract
  bit_mask_quotient_reuse_matches_typescript_contract
  board_width_macros_matches_typescript_contract
  emulator_grid_norm_signed_modulo_matches_language_contract
  grid_norm_unary_wrapper_uses_generic_x_entry_and_forwarding
  branch_target_x_reuse_matches_typescript_contract
  cfg_matches_typescript_contract
  compiler_coord_list_lowering_matches_typescript_contract
  compiler_display_lowering_matches_typescript_contract
  compiler_lowers_initial_v2_subset
  compiler_feature_profile_expanded_program_space_contract
  compiler_feature_profile_raw_rf_contract
  compiler_feature_profile_rf_extends_optimizer_preloads_contract
  compiler_feature_profile_rf_extends_state_allocator_contract
  compiler_logical_register_allocator_handles_arbitrary_live_range_count_contract
  compiler_feature_profile_rf_optimizer_is_size_monotonic_contract
  compiler_feature_profile_rf_analysis_is_size_monotonic_contract
  compiler_alternating_arguments_survive_parameter_elision
  compiler_hoists_prefixed_one_shot_loop_initializers
  counted_loop_unroll_matches_typescript_contract
  constant_folding_matches_typescript_contract
  cse_display_block_matches_typescript_contract
  cyclic_end_return_relocates_only_proved_direct_call_helpers
  dark_side_suffix_helper_rewrites_only_proved_layouts
  helper_invariant_recall_hoist_rewrites_only_proved_calls
  helper_semantic_alias_compiler_composes_with_natural_target_layout
  helper_semantic_alias_compiler_rejects_unproved_source_domains
  helper_semantic_alias_call_origins_survive_return_suffix_merging
  helper_semantic_alias_emulator_pins_x1_transfer_classes
  helper_semantic_alias_rebinds_numeric_indirect_targets_by_identity
  helper_semantic_alias_rejects_extra_entries_and_side_effects
  helper_semantic_alias_rejects_mutating_indirect_call_selectors
  helper_semantic_alias_rejects_stale_certified_bodies
  helper_semantic_alias_rejects_unproved_decimal_or_domain_claims
  helper_semantic_alias_requires_x1_forgetting_continuations
  helper_semantic_alias_rewrites_opaque_equivalent_helpers
  dangerous_loading_size_report_tracks_flow_entry_stack
  wumpus_size_report_tracks_split_entry_repeated_argument
  dead_code_after_halt_matches_typescript_contract
  dead_proc_elimination_matches_typescript_contract
  dead_store_before_commutative_matches_typescript_contract
  dead_store_elimination_matches_typescript_contract
  finalization_selector_bounds_preserve_machine_contract
  fractional_selector_bounds_do_not_require_zero_target
  compiler_explicit_variant_repeats_finalization_after_layout
  display_byte_helpers_match_typescript_contract
  display_lowering_helpers_match_typescript_contract
  duplicate_failure_tail_matches_typescript_contract
  emitter_matches_initial_typescript_contract
  entry_stack_input_reuse_removes_only_proved_entry_stack_recalls
  entry_stack_input_reuse_preserves_direct_call_contract
  exact_decimal_arithmetic_matches_typescript_contract
  fl_dead_flag_branch_compiler_contract
  emulator_bitmask_facts_match_typescript_contract
  emulator_constants_dual_use_matches_typescript_contract
  emulator_domain_error_guard_matches_typescript_contract
  emulator_display_byte_facts_match_typescript_contract
  emulator_fractional_r0_matches_typescript_contract
  emulator_hex_arithmetic_facts_match_typescript_contract
  emulator_function_equivalence_matches_typescript_contract
  emulator_functions_demo_inlined_calls_preserve_results
  emulator_fl_dead_flag_branch_matches_source_contract
  emulator_fl_counter_facts_match_typescript_contract
  emulator_if_chain_dispatch_matches_typescript_contract
  emulator_indirect_flow_equivalence_matches_typescript_contract
  emulator_indirect_incdec_facts_match_typescript_contract
  emulator_int_frac_shared_tail_matches_typescript_contract
  emulator_interprocedural_equivalence_matches_typescript_contract
  emulator_zagaday_tsifru_corrected_revision_preserves_history_and_ui
  emulator_packed_bcd_partial_horner_preserves_threshold
  emulator_binary_call_shared_operand_matches_rom
  emulator_log_selector_premise_matches_typescript_contract
  emulator_jack_pot_random_digits_keep_advancing
  emulator_labyrinth777_preserves_gameplay_contract
  emulator_procedure_stack_carried_assignment_persists_state
  emulator_teleport_dependent_floor_update_preserves_value
  emulator_tic_tac_toe_preserves_gameplay_contract
  emulator_wumpus_winning_shot_reaches_terminal_display
  emulator_mk61_execution_matches_typescript_contract
  emulator_chet_nechet_reference_and_source_contract
  emulator_nekromant_reference_and_source_contract
  finite_display_reduction_contract
  ms_affine_reduction_contract
  emulator_bochonok_exhaustive
  emulator_bochonok_ms_exhaustive
  optimizer_decimal_recurrence_precision_rom
  optimizer_masked_digit_dependency_proof
  optimizer_display_layout_derives_columns
  emulator_near_any_helper_matches_typescript_contract
  emulator_number_entry_concat_matches_typescript_contract
  emulator_indexed_packed_pow10_y_stack_semantics
  emulator_packed_position_facts_match_typescript_contract
  emulator_recall_side_effects_match_typescript_contract
  emulator_regression_opcode_and_stop_flow_matches_typescript_contract
  emulator_regression_basic_scenario_matches_typescript_contract
  emulator_regression_boot_scenarios_match_typescript_contract
  emulator_regression_human_paths_match_typescript_contract
  emulator_regression_tiny_game_drain_path_matches_typescript_contract
  emulator_regression_stack_stop_risk_matches_typescript_contract
  emulator_regression_cos_stack_stop_matches_typescript_contract
  emulator_regression_resource_underflow_matches_typescript_contract
  emulator_regression_wumpus_setup_matches_typescript_contract
  emulator_regression_wumpus_arrow_exhaustion_matches_typescript_contract
  emulator_rom_tables_match_typescript_contract
  emulator_stack_dup_equivalence_matches_typescript_contract
  emulator_stack_resident_equivalence_matches_typescript_contract
  emulator_super_dark_matches_typescript_contract
  emulator_vo_return_matches_typescript_contract
  emulator_vo_empty_continuation_facts
  emulator_vp_splice_equivalence_matches_typescript_contract
  emulator_x2_dead_restore_matches_typescript_contract
  emulator_x2_preloaded_constant_matches_source_contract
  emulator_x2_restore_context_matches_typescript_contract
  emulator_z_stack_derived_tail_matches_typescript_contract
  example_sizes_match_typescript_baselines
  compiler_examples_match_typescript_contract
  supported_examples_match_native_oracles
  expression_helpers_match_typescript_contract
  expression_helper_size_report_counts_entry_y_materialization_coverage
  expression_helper_size_report_tracks_selected_stack_carried_pow10_index
  expression_lowering_helpers_match_typescript_contract
  language_expression_regressions_match_rom
  semantic_contract
  compiler_enforces_final_cell_budget
  flow_structure_passes_match_typescript_contract
  flow_x_reuse_matches_typescript_contract
  formal_address_matches_typescript_contract
  virtual_addresses_preserve_logical_control_flow
  deferred_fractional_selectors_bind_after_logical_layout
  format_primitives_match_typescript_contract
  golden_listing_contract_matches_typescript_contract
  functions_match_typescript_contract
  indirect_flow_target_marker_requires_strict_boundary
  indirect_addressing_matches_typescript_contract
  indirect_selector_integer_part_matches_typescript_contract
  inline_floor_packed_row_matches_typescript_contract
  ir_round_trip_matches_typescript_contract
  last_x_reuse_matches_typescript_contract
  late_bound_decimal_selector_binds_only_proved_pairs
  natural_target_component_layout_is_generic_and_proof_gated
  shared_helper_wrapper_rewrites_only_proved_continuations
  liveness_analysis_matches_typescript_contract
  lowering_helpers_match_typescript_contract
  machine_profile_matches_typescript_contract
  match_blocks_match_typescript_contract
  automatic_minmax_lowering
  mk61_trig_matches_emulator_contract
  mk61_trig_calculate_matches_rom_values
  opcode_catalog_matches_typescript_contract
  oracle_index_loads_committed_artifacts
  packed_counter_stripes_match_typescript_contract
  sentinel_decimal_pack_matches_strategy_contract
  packed_display_helpers_match_typescript_contract
  packed_score_helpers_match_typescript_contract
  parser_matches_initial_v2_source_contract
  parser_logical_conditions
  logical_condition_call_domains
  emulator_logical_conditions
  parser_loop_control
  parser_expression_operators
  emulator_expression_operators
  emulator_dependent_arithmetic
  emulator_comparison_expressions
  emulator_indexed_operand_order
  emulator_one_dimensional_cells
  emulator_expression_effects
  emulator_scientific_constants
  compiler_compact_conditional_values
  parser_named_ranges_and_match_cases
  emulator_assignment_consumers
  emulator_update_evaluation_order
  compiler_declaration_scopes
  compiler_source_validation
  emulator_disjoint_ranges
  emulator_random_origins
  compiler_compact_score_and_ranges
  emulator_observable_calls
  emulator_statement_parameters
  emulator_display_field_order
  emulator_display_formats
  emulator_finite_return_tables
  emulator_bounded_updates
  compiler_display_contract
  emulator_clock_optimized_source_preserves_tick
  compiler_bounded_values
  emulator_repeated_literals
  emulator_input_operands_and_stops
  emulator_scalar_returns_and_numeric_labels
  emulator_initial_values_and_alignment
  emulator_expression_and_board_composition
  emulator_indexed_setup_and_display_interactions
  emulator_decimal_operands_and_neighbors
  parser_random_ranges
  emulator_random_ranges
  emulator_condition_assignments
  emulator_for_ranges
  emulator_loop_transfers
  loop_transfer_call_domains
  phase_selector_materializer_requires_proved_raw_phase_and_factor
  indirect_selector_seed_reuse_preserves_observations
  exact_decimal_remainder_correction_preserves_observations
  compiler_exact_decimal_remainder_correction_is_generic
  expression_parser_matches_initial_contract
  parser_accepts_all_example_sources
  pass_pipeline_matches_initial_typescript_contract
  post_layout_control_flow_matches_typed_contract
  stable_selector_continuations_preserve_contracts
  emulator_stable_selector_continuations_match_rom
  stable_register_value_flow_preserves_manual_protocol_state
  post_layout_indirect_flow_matches_typescript_contract
  raw_bcd_unary_selector_matches_emulator_oracle
  r0_fractional_sentinel_matches_typescript_contract
  random_cell_helpers_match_typescript_contract
  recall_removal_engine_matches_initial_typescript_contract
  residual_elseif_matches_typescript_contract
  residual_temp_matches_typescript_contract
  return_stack_script_matches_mk61_strategy_contract
  runtime_cost_model_prefers_faster_equal_size_candidates
  register_allocator_matches_typescript_contract
  register_coalesce_matches_typescript_contract
  register_aware_tail_sharing_preserves_web_contracts
  emulator_register_aware_tail_sharing_matches_original
  shared_call_tail_preserves_protected_occurrences
  rules_match_typescript_contract
  mathematical_and_hardware_minmax
  alternating_sign_toggle_arg_matches_literal_semantics
  callee_hole_helper_matches_direct_call_semantics
  selector_charge_literal_sinking_is_generic_and_proof_gated
    callee_hole_boundary_fusion_preserves_stack_and_control
    callee_hole_boundary_fusion_final_artifact_contract
  segmented_bitplanes_match_typescript_contract
  setup_program_matches_typescript_contract
  setup_input_domains_match_rom
  terminal_report_tail_rewrites_only_with_explicit_proofs
  terminal_cyclic_layout_derives_complete_proofs_transactionally
  typed_indirect_facts_are_materialized_and_relocated
  setup_only_counted_loop_matches_typescript_contract
  store_recall_peephole_matches_typescript_contract
  show_optimization_strategies_match_typescript_contract
  setup_formatting_matches_typescript_contract
  show_read_guarded_transfer_matches_typescript_contract
  show_sequence_helpers_match_typescript_contract
  small_set_condition_lowering_matches_typescript_contract
  spatial_helpers_match_typescript_contract
  state_banks_match_typescript_contract
  state_init_counted_loop_matches_typescript_contract
  stack_residency_matches_typescript_contract
  int128_fallback_matches_builtin
  strict_allocation_matches_typescript_contract
  style_lints_matches_typescript_contract
  super_dark_layout_matches_typescript_contract
  trig_fractional_pack_matches_strategy_contract
  tic_tac_toe_4x4_manual_ui_contract_probe_matches_emulator
  tic_tac_toe_4x4_reference_transcript_matches_original_listing
  tic_tac_toe_4x4_reference_ui_normalizes_coordinates
  tic_tac_toe_4x4_source_manual_ui_contract_is_explicit
  tic_tac_toe_4x4_source_marking_matches_original_listing
  tic_tac_toe_4x4_source_responses_match_original_listing
  tic_tac_toe_4x4_source_scores_match_original_listing
  tic_tac_toe_4x4_source_moves_match_original_listing
  compiler_stack_carried_index_update_prefix_preserves_continuation
  compiler_retained_operand_update_compare_preserves_observations
  tic_tac_toe_4x4_source_uses_reference_angle_mode
  v2_const_matches_typescript_contract
  x2_register_dataflow_matches_typescript_contract
  x2_shape_data_model_matches_typescript_contract
  x2_display_cluster_matches_typescript_contract
  x2_structural_unary_matches_typescript_contract
  x2_structural_bitwise_matches_typescript_contract
  x2_structural_hex_binary_matches_typescript_contract
  x2_stable_expression_matches_typescript_contract
  x2_state_builders_matches_typescript_contract
  x2_vp_splice_matches_typescript_contract
  x2_vp_entry_matches_typescript_contract
  x2_transfer_plain_matches_typescript_contract
  x2_value_dataflow_matches_typescript_contract
  x2_join_matches_typescript_contract
  x2_noop_restore_matches_typescript_contract
  x2_hidden_temp_restore_matches_typescript_contract
  x2_literal_restore_matches_typescript_contract
  x2_preloaded_constant_matches_typescript_contract
  vp_x2_peephole_matches_typescript_contract
  vp_splice_matches_typescript_contract
  pre_shift_stack_lift_matches_typescript_contract
  matched_return_stack_lift_preserves_contracts
  emulator_matched_return_stack_lift_matches_original
  redundant_literal_reload_is_generic_and_proof_gated
)
# Keep aggregate selectors available in mkpro_tests, but give CTest one timeout
# and one timing result per source. Otherwise unrelated examples consume the
# same timeout, and a late failure hides the remaining catalogue contracts.
set(MKPRO_SHARDED_EXAMPLE_TEST_NAMES
  example_sizes_match_typescript_baselines
  golden_listing_contract_matches_typescript_contract
)
list(REMOVE_ITEM MKPRO_NATIVE_TEST_NAMES ${MKPRO_SHARDED_EXAMPLE_TEST_NAMES})

foreach(test_name IN LISTS MKPRO_NATIVE_TEST_NAMES)
  add_test(NAME "mkpro.${test_name}" COMMAND mkpro_tests --exact "${test_name}")
  set_tests_properties("mkpro.${test_name}" PROPERTIES WORKING_DIRECTORY "${MKPRO_REPOSITORY_ROOT}")
endforeach()

file(GLOB MKPRO_EXAMPLE_FILES CONFIGURE_DEPENDS
  "${MKPRO_REPOSITORY_ROOT}/examples/*.mkpro"
)
foreach(example_file IN LISTS MKPRO_EXAMPLE_FILES)
  file(RELATIVE_PATH example_id "${MKPRO_REPOSITORY_ROOT}/examples" "${example_file}")
  string(REGEX REPLACE "\\.mkpro$" "" example_id "${example_id}")
  foreach(test_name IN LISTS MKPRO_SHARDED_EXAMPLE_TEST_NAMES)
    set(shard_name "mkpro.${test_name}.${example_id}")
    add_test(NAME "${shard_name}" COMMAND mkpro_tests --exact "${test_name}")
    set_tests_properties("${shard_name}" PROPERTIES
      WORKING_DIRECTORY "${MKPRO_REPOSITORY_ROOT}"
      ENVIRONMENT "MKPRO_NATIVE_EXAMPLE_EXACT=${example_id}"
      LABELS "compiler;examples"
      COST 20
    )
  endforeach()
endforeach()

set(MKPRO_EMULATOR_REGRESSION_TEST_NAMES
  emulator_regression_opcode_and_stop_flow_matches_typescript_contract
  emulator_regression_basic_scenario_matches_typescript_contract
  emulator_regression_boot_scenarios_match_typescript_contract
  emulator_regression_human_paths_match_typescript_contract
  emulator_regression_tiny_game_drain_path_matches_typescript_contract
  emulator_regression_stack_stop_risk_matches_typescript_contract
  emulator_regression_cos_stack_stop_matches_typescript_contract
  emulator_regression_resource_underflow_matches_typescript_contract
  emulator_regression_wumpus_setup_matches_typescript_contract
  emulator_regression_wumpus_arrow_exhaustion_matches_typescript_contract
)
foreach(test_name IN LISTS MKPRO_EMULATOR_REGRESSION_TEST_NAMES)
  set_tests_properties("mkpro.${test_name}" PROPERTIES
    LABELS "emulator;integration"
    COST 5
  )
endforeach()

foreach(example_file IN LISTS MKPRO_EXAMPLE_FILES)
  get_filename_component(example_name "${example_file}" NAME_WE)
  add_test(
    NAME "mkpro.emulator_regression.example_load.${example_name}"
    COMMAND mkpro_tests --load-example "${example_file}"
  )
  set_tests_properties("mkpro.emulator_regression.example_load.${example_name}" PROPERTIES
    WORKING_DIRECTORY "${MKPRO_REPOSITORY_ROOT}"
    LABELS "emulator;integration;slow"
    COST 20
  )
endforeach()

set(MKPRO_SLOW_EMULATOR_REGRESSION_TEST_NAMES
  emulator_regression_stack_stop_risk_matches_typescript_contract
  emulator_regression_cos_stack_stop_matches_typescript_contract
  emulator_regression_resource_underflow_matches_typescript_contract
  emulator_regression_wumpus_setup_matches_typescript_contract
  emulator_regression_wumpus_arrow_exhaustion_matches_typescript_contract
)
foreach(test_name IN LISTS MKPRO_SLOW_EMULATOR_REGRESSION_TEST_NAMES)
  set_tests_properties("mkpro.${test_name}" PROPERTIES
    LABELS "emulator;integration;slow"
    COST 20
  )
endforeach()

function(mkpro_configure_target target_name)
  if(MKPRO_FORCE_INT128_FALLBACK)
    target_compile_definitions(${target_name} PRIVATE MKPRO_FORCE_INT128_FALLBACK)
  endif()
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|AppleClang|GNU")
    target_compile_options(${target_name} PRIVATE
      -Wall
      -Wextra
      -Wpedantic
      -Wconversion
      -Wsign-conversion
      -Wshadow
      # Designated initializers intentionally omit trailing members (which are
      # value-initialized); GCC flags every such site, Clang does not.
      -Wno-missing-field-initializers
    )
    if(MKPRO_WARNINGS_AS_ERRORS)
      target_compile_options(${target_name} PRIVATE -Werror)
    endif()
    if(MKPRO_ENABLE_ASAN_UBSAN)
      target_compile_options(${target_name} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
      target_link_options(${target_name} PRIVATE -fsanitize=address,undefined)
    endif()
    if(MKPRO_ENABLE_TSAN)
      target_compile_options(${target_name} PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
      target_link_options(${target_name} PRIVATE -fsanitize=thread)
    endif()
    # Apple does not support statically linking the system C library, so -static
    # is only applied on other Unix-like platforms. macOS portability is handled
    # via CMAKE_OSX_DEPLOYMENT_TARGET / CMAKE_OSX_ARCHITECTURES instead.
    if(MKPRO_STATIC AND NOT APPLE)
      target_link_options(${target_name} PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
  elseif(MSVC)
    # /bigobj: compiler.cpp emits more sections than the default COFF limit.
    # /utf-8: source and execution charset are UTF-8 (the sources contain
    # Cyrillic and arrow characters that code page 1252 cannot represent).
    target_compile_options(${target_name} PRIVATE /bigobj /utf-8)
  endif()
endfunction()

add_executable(mkpro_int128_selftest tests/int128_selftest_main.cpp)
target_include_directories(mkpro_int128_selftest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/tests
)
add_test(NAME int128_selftest COMMAND mkpro_int128_selftest)

mkpro_configure_target(mkpro_core)
mkpro_configure_target(mkpro_debug)
mkpro_configure_target(mkpro-native)
mkpro_configure_target(mkpro_semantic_runner)
mkpro_configure_target(mkpro_tests)
mkpro_configure_target(mkpro_validate_trig)
mkpro_configure_target(mkpro_int128_selftest)

# Auxiliary research tools. Off by default; these intentionally skip the strict
# warning/-Werror configuration applied to the shipping targets because they are
# exploratory probes (heavy implicit numeric conversions in the search grids).
if(MKPRO_BUILD_TOOLS)
  add_executable(mkpro_address_solver tools/address_solver.cpp)
  target_link_libraries(mkpro_address_solver PRIVATE mkpro_core)
  target_include_directories(mkpro_address_solver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
endif()

add_executable(mkpro_finite_mode_representation_tests
  tests/finite_mode_representation_test.cpp)
target_link_libraries(mkpro_finite_mode_representation_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_finite_mode_representation_tests)
add_test(NAME mkpro.finite_mode_representation_compiler_and_rom
  COMMAND mkpro_finite_mode_representation_tests)

add_executable(mkpro_hardware_representations_tests tests/hardware_representations_test.cpp)
target_link_libraries(mkpro_hardware_representations_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_hardware_representations_tests)
add_test(NAME mkpro.hardware_representations_compiler_and_rom
  COMMAND mkpro_hardware_representations_tests)

add_executable(mkpro_hardware_domains_tests tests/hardware_domains_test.cpp)
target_link_libraries(mkpro_hardware_domains_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_hardware_domains_tests)
add_test(NAME mkpro.hardware_domains_compiler_and_rom COMMAND mkpro_hardware_domains_tests)

add_executable(mkpro_optimization_impact tests/optimization_impact.cpp)
target_link_libraries(mkpro_optimization_impact PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_optimization_impact)
add_test(NAME mkpro.optimization_impact_replays_full_compilations
  COMMAND mkpro_optimization_impact --check
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/..")

add_executable(mkpro_helper_entry_store_factoring_tests
  tests/helper_entry_store_factoring_test.cpp)
target_link_libraries(mkpro_helper_entry_store_factoring_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_helper_entry_store_factoring_tests)
add_test(NAME mkpro.helper_entry_store_factoring_compiler_and_rom
  COMMAND mkpro_helper_entry_store_factoring_tests)

add_executable(mkpro_selector_data_literal_coalescing_tests
  tests/selector_data_literal_coalescing_test.cpp)
target_link_libraries(mkpro_selector_data_literal_coalescing_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_selector_data_literal_coalescing_tests)
add_test(NAME mkpro.selector_data_literal_coalescing_compiler_and_rom
  COMMAND mkpro_selector_data_literal_coalescing_tests)

add_executable(mkpro_indirect_conditional_region_tests tests/indirect_conditional_region_test.cpp)
target_link_libraries(mkpro_indirect_conditional_region_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_indirect_conditional_region_tests)
add_test(NAME mkpro.indirect_conditional_region_compiler_and_rom COMMAND mkpro_indirect_conditional_region_tests)

add_executable(mkpro_joint_layout_search_tests tests/joint_layout_search_test.cpp)
target_link_libraries(mkpro_joint_layout_search_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_joint_layout_search_tests)
add_test(NAME mkpro.joint_layout_transaction_search COMMAND mkpro_joint_layout_search_tests)

add_executable(mkpro_finite_mode_multirole_tests tests/finite_mode_multirole_test.cpp)
target_link_libraries(mkpro_finite_mode_multirole_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_finite_mode_multirole_tests)
add_test(NAME mkpro.finite_mode_multirole_compiler_and_rom COMMAND mkpro_finite_mode_multirole_tests)

add_executable(mkpro_hardware_allocation_tests tests/hardware_allocation_test.cpp)
target_link_libraries(mkpro_hardware_allocation_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_hardware_allocation_tests)
add_test(NAME mkpro.hardware_allocation_compiler_and_rom COMMAND mkpro_hardware_allocation_tests)
add_test(NAME mkpro.hardware_allocation_pending_reduction COMMAND mkpro_hardware_allocation_tests
  "${CMAKE_CURRENT_SOURCE_DIR}/../examples/tic-tac-toe-4x4.mkpro")

add_executable(mkpro_guarded_definition_web_tests tests/guarded_definition_web_test.cpp)
target_link_libraries(mkpro_guarded_definition_web_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_guarded_definition_web_tests)
add_test(NAME mkpro.guarded_definition_webs_compiler_and_rom COMMAND mkpro_guarded_definition_web_tests)

add_executable(mkpro_layout_deadline_scheduling_tests tests/layout_deadline_scheduling_test.cpp)
target_link_libraries(mkpro_layout_deadline_scheduling_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_layout_deadline_scheduling_tests)
add_test(NAME mkpro.layout_deadline_scheduling COMMAND mkpro_layout_deadline_scheduling_tests)

add_executable(mkpro_constant_synthesis_tests tests/constant_synthesis_test.cpp)
target_link_libraries(mkpro_constant_synthesis_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_constant_synthesis_tests)
add_test(NAME mkpro.constant_synthesis_compiler_and_rom COMMAND mkpro_constant_synthesis_tests)

add_executable(mkpro_joint_constraint_search_tests tests/joint_constraint_search_test.cpp)
target_link_libraries(mkpro_joint_constraint_search_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_joint_constraint_search_tests)
add_test(NAME mkpro.joint_constraint_search_compiler_and_rom
  COMMAND mkpro_joint_constraint_search_tests)

add_executable(mkpro_joint_representation_tests tests/joint_representation_test.cpp)
target_link_libraries(mkpro_joint_representation_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_joint_representation_tests)
add_test(NAME mkpro.joint_representation_compiler_and_rom COMMAND mkpro_joint_representation_tests)
add_executable(mkpro_reduction_payload_guard_tests tests/reduction_payload_guard_test.cpp)
target_link_libraries(mkpro_reduction_payload_guard_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_reduction_payload_guard_tests)
add_test(NAME mkpro.reduction_payload_guard_compiler_and_rom COMMAND mkpro_reduction_payload_guard_tests)

add_executable(mkpro_finite_mode_transition_tests tests/finite_mode_transition_test.cpp)
target_link_libraries(mkpro_finite_mode_transition_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_finite_mode_transition_tests)
add_test(NAME mkpro.finite_mode_transitions_compiler_and_rom COMMAND mkpro_finite_mode_transition_tests)

add_executable(mkpro_raw_multirole_word_tests tests/raw_multirole_word_test.cpp)
target_link_libraries(mkpro_raw_multirole_word_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_raw_multirole_word_tests)
add_test(NAME mkpro.raw_multirole_word_compiler_and_rom COMMAND mkpro_raw_multirole_word_tests)

add_executable(mkpro_coefficient_state_carrier_tests tests/coefficient_state_carrier_test.cpp)
target_link_libraries(mkpro_coefficient_state_carrier_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_coefficient_state_carrier_tests)
add_test(NAME mkpro.coefficient_state_carrier_compiler_and_rom COMMAND mkpro_coefficient_state_carrier_tests)

add_executable(mkpro_inline_coefficient_carrier_tests tests/inline_coefficient_carrier_test.cpp)
target_link_libraries(mkpro_inline_coefficient_carrier_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_inline_coefficient_carrier_tests)
add_test(NAME mkpro.inline_coefficient_carrier_compiler_and_rom COMMAND mkpro_inline_coefficient_carrier_tests)

add_executable(mkpro_mixed_epoch_carrier_tests tests/mixed_epoch_carrier_test.cpp)
target_link_libraries(mkpro_mixed_epoch_carrier_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_mixed_epoch_carrier_tests)
add_test(NAME mkpro.mixed_epoch_carrier_compiler_and_rom COMMAND mkpro_mixed_epoch_carrier_tests)

add_executable(mkpro_numeric_entry_value_tests tests/numeric_entry_value_test.cpp)
target_link_libraries(mkpro_numeric_entry_value_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_numeric_entry_value_tests)
add_test(NAME mkpro.numeric_entry_value_compiler_and_rom COMMAND mkpro_numeric_entry_value_tests)

add_executable(mkpro_quantized_numeric_range_tests tests/quantized_numeric_range_test.cpp)
target_link_libraries(mkpro_quantized_numeric_range_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_quantized_numeric_range_tests)
add_test(NAME mkpro.quantized_numeric_range_compiler_and_rom COMMAND mkpro_quantized_numeric_range_tests)

add_executable(mkpro_progress_numeric_range_tests tests/progress_numeric_range_test.cpp)
target_link_libraries(mkpro_progress_numeric_range_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_progress_numeric_range_tests)
add_test(NAME mkpro.progress_numeric_range_compiler_and_rom COMMAND mkpro_progress_numeric_range_tests)

add_executable(mkpro_selector_counter_ranges_tests tests/selector_counter_ranges_test.cpp)
target_link_libraries(mkpro_selector_counter_ranges_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_selector_counter_ranges_tests)
add_test(NAME mkpro.selector_counter_ranges_compiler_and_rom COMMAND mkpro_selector_counter_ranges_tests)

add_executable(mkpro_guarded_numeric_range_tests tests/guarded_numeric_range_test.cpp)
target_link_libraries(mkpro_guarded_numeric_range_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_guarded_numeric_range_tests)
add_test(NAME mkpro.guarded_numeric_range_compiler_and_rom COMMAND mkpro_guarded_numeric_range_tests)

add_executable(mkpro_common_processor_factoring_tests tests/common_processor_factoring_test.cpp)
target_link_libraries(mkpro_common_processor_factoring_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_common_processor_factoring_tests)
add_test(NAME mkpro.common_processor_factoring_compiler_and_rom
  COMMAND mkpro_common_processor_factoring_tests)

add_executable(mkpro_numeric_range_transport_tests tests/numeric_range_transport_test.cpp)
target_link_libraries(mkpro_numeric_range_transport_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_numeric_range_transport_tests)
add_test(NAME mkpro.numeric_range_transport_compiler_and_rom COMMAND mkpro_numeric_range_transport_tests)

add_executable(mkpro_selector_literal_address_domains_tests
  tests/selector_literal_address_domains_test.cpp)
target_link_libraries(mkpro_selector_literal_address_domains_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_selector_literal_address_domains_tests)
add_test(NAME mkpro.selector_literal_address_domains_compiler_and_rom
  COMMAND mkpro_selector_literal_address_domains_tests)

add_executable(mkpro_typed_continuation_tests tests/typed_continuation_test.cpp)
target_link_libraries(mkpro_typed_continuation_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_typed_continuation_tests)
add_test(NAME mkpro.typed_continuation_compiler_and_rom
  COMMAND mkpro_typed_continuation_tests)

add_executable(mkpro_tail_provenance_layout_tests tests/tail_provenance_layout_test.cpp)
target_link_libraries(mkpro_tail_provenance_layout_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_tail_provenance_layout_tests)
add_test(NAME mkpro.tail_provenance_layout_compiler_and_rom
  COMMAND mkpro_tail_provenance_layout_tests)

add_executable(mkpro_joint_selector_allocation_tests tests/joint_selector_allocation_test.cpp)
target_link_libraries(mkpro_joint_selector_allocation_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_joint_selector_allocation_tests)
add_test(NAME mkpro.joint_selector_allocation_compiler_and_rom
  COMMAND mkpro_joint_selector_allocation_tests)

add_executable(mkpro_finite_mode_exit_decoder_tests tests/finite_mode_exit_decoder_test.cpp)
target_link_libraries(mkpro_finite_mode_exit_decoder_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_finite_mode_exit_decoder_tests)
add_test(NAME mkpro.finite_mode_exit_decoder_compiler_and_rom
  COMMAND mkpro_finite_mode_exit_decoder_tests)

add_executable(mkpro_typed_display_observation_tests tests/typed_display_observation_test.cpp)
target_link_libraries(mkpro_typed_display_observation_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_typed_display_observation_tests)
add_test(NAME mkpro.typed_display_observation_compiler_and_rom
  COMMAND mkpro_typed_display_observation_tests)

add_executable(mkpro_selector_entry_word_tests tests/selector_entry_word_test.cpp)
target_link_libraries(mkpro_selector_entry_word_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_selector_entry_word_tests)
add_test(NAME mkpro.selector_entry_word_compiler_and_rom
  COMMAND mkpro_selector_entry_word_tests)

add_executable(mkpro_register_recoloring_tests tests/register_recoloring_test.cpp)
target_link_libraries(mkpro_register_recoloring_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_register_recoloring_tests)
add_test(NAME mkpro.register_recoloring_compiler_and_rom
  COMMAND mkpro_register_recoloring_tests)

add_executable(mkpro_unit_argument_normalization_tests tests/unit_argument_normalization_test.cpp)
target_link_libraries(mkpro_unit_argument_normalization_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_unit_argument_normalization_tests)
add_test(NAME mkpro.unit_argument_normalization_compiler_and_rom COMMAND mkpro_unit_argument_normalization_tests)

add_executable(mkpro_packed_sign_input_proof_tests tests/packed_sign_input_proof_test.cpp)
target_link_libraries(mkpro_packed_sign_input_proof_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_packed_sign_input_proof_tests)
add_test(NAME mkpro.packed_sign_input_proof_compiler_and_rom COMMAND mkpro_packed_sign_input_proof_tests)

add_executable(mkpro_guarded_packed_sign_tests tests/guarded_packed_sign_test.cpp)
target_link_libraries(mkpro_guarded_packed_sign_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_guarded_packed_sign_tests)
add_test(NAME mkpro.guarded_packed_sign_compiler_and_rom COMMAND mkpro_guarded_packed_sign_tests)

add_executable(mkpro_constant_call_prefix_tests tests/constant_call_prefix_test.cpp)
target_link_libraries(mkpro_constant_call_prefix_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_constant_call_prefix_tests)
add_test(NAME mkpro.constant_call_prefix_compiler_and_rom COMMAND mkpro_constant_call_prefix_tests)

add_executable(mkpro_indirect_control_entry_rom_tests tests/indirect_control_entry_rom_test.cpp)
target_link_libraries(mkpro_indirect_control_entry_rom_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_indirect_control_entry_rom_tests)
add_test(NAME mkpro.indirect_control_entry_rom_compiler_and_rom COMMAND mkpro_indirect_control_entry_rom_tests)

add_executable(mkpro_finite_producer_image_tests tests/finite_producer_image_test.cpp)
target_link_libraries(mkpro_finite_producer_image_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_finite_producer_image_tests)
add_test(NAME mkpro.finite_producer_image_compiler_and_rom
  COMMAND mkpro_finite_producer_image_tests)

add_executable(mkpro_contextual_copy_layout_tests tests/contextual_copy_layout_test.cpp)
target_link_libraries(mkpro_contextual_copy_layout_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_contextual_copy_layout_tests)
add_test(NAME mkpro.contextual_copy_layout_compiler_and_rom
  COMMAND mkpro_contextual_copy_layout_tests)

add_executable(mkpro_preloaded_finite_state_tests tests/preloaded_finite_state_test.cpp)
target_link_libraries(mkpro_preloaded_finite_state_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_preloaded_finite_state_tests)
add_test(NAME mkpro.preloaded_finite_state_compiler_and_rom
  COMMAND mkpro_preloaded_finite_state_tests)

add_executable(mkpro_contextual_copy_transport_tests tests/contextual_copy_transport_test.cpp)
target_link_libraries(mkpro_contextual_copy_transport_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_contextual_copy_transport_tests)
add_test(NAME mkpro.contextual_copy_transport_compiler_and_rom
  COMMAND mkpro_contextual_copy_transport_tests)

target_compile_definitions(mkpro_contextual_copy_transport_tests PRIVATE
  MKPRO_CONTEXT_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")
if(MKPRO_ENABLE_OPTIMIZATION_GOALS)
  add_test(NAME mkpro.goal.contextual_copy_transport_pending_reduction
    COMMAND mkpro_contextual_copy_transport_tests --pending)
  set_tests_properties(mkpro.goal.contextual_copy_transport_pending_reduction
    PROPERTIES LABELS "optimization-goal")
endif()

add_executable(mkpro_edge_return_completion_tests tests/edge_return_completion_test.cpp)
target_link_libraries(mkpro_edge_return_completion_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_edge_return_completion_tests)
add_test(NAME mkpro.edge_return_completion_compiler_and_rom COMMAND mkpro_edge_return_completion_tests)

add_executable(mkpro_raw_decimal_multiplier_tests tests/raw_decimal_multiplier_test.cpp)
target_link_libraries(mkpro_raw_decimal_multiplier_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_raw_decimal_multiplier_tests)
add_test(NAME mkpro.raw_decimal_multiplier_compiler_and_rom COMMAND mkpro_raw_decimal_multiplier_tests)

add_executable(mkpro_x2_hot_path_tests tests/x2_hot_path_test.cpp)
target_link_libraries(mkpro_x2_hot_path_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_x2_hot_path_tests)
add_test(NAME mkpro.x2_hot_path_exact_equivalence COMMAND mkpro_x2_hot_path_tests)

add_executable(mkpro_redundant_literal_store_tests tests/redundant_literal_store_test.cpp)
target_link_libraries(mkpro_redundant_literal_store_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_redundant_literal_store_tests)
add_test(NAME mkpro.redundant_literal_store_compiler_and_rom COMMAND mkpro_redundant_literal_store_tests)

add_executable(mkpro_addressed_return_pooling_tests tests/addressed_return_pooling_test.cpp)
target_link_libraries(mkpro_addressed_return_pooling_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_addressed_return_pooling_tests)
add_test(NAME mkpro.addressed_return_pooling_compiler_and_rom COMMAND mkpro_addressed_return_pooling_tests)

add_executable(mkpro_finalization_direct_flow_tests tests/finalization_direct_flow_test.cpp)
target_link_libraries(mkpro_finalization_direct_flow_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_finalization_direct_flow_tests)
add_test(NAME mkpro.finalization_direct_flow_compiler_and_rom COMMAND mkpro_finalization_direct_flow_tests)

add_executable(mkpro_completed_root_continuation_tests tests/completed_root_continuation_test.cpp)
target_link_libraries(mkpro_completed_root_continuation_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_completed_root_continuation_tests)
add_test(NAME mkpro.completed_root_continuation_compiler_and_rom
  COMMAND mkpro_completed_root_continuation_tests)

add_executable(mkpro_shared_cfg_snapshot_tests tests/shared_cfg_snapshot_test.cpp)
target_link_libraries(mkpro_shared_cfg_snapshot_tests PRIVATE mkpro_core)
mkpro_configure_target(mkpro_shared_cfg_snapshot_tests)
add_test(NAME mkpro.shared_cfg_snapshot_contract COMMAND mkpro_shared_cfg_snapshot_tests)

add_executable(mkpro_finite_carrier_recovery_tests tests/finite_carrier_recovery_test.cpp)
target_link_libraries(mkpro_finite_carrier_recovery_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_finite_carrier_recovery_tests)
add_test(NAME mkpro.finite_carrier_recovery_compiler_and_rom
  COMMAND mkpro_finite_carrier_recovery_tests)

add_executable(mkpro_formal_copy_composition_tests tests/formal_copy_composition_test.cpp)
target_link_libraries(mkpro_formal_copy_composition_tests PRIVATE mkpro_debug)
target_compile_definitions(mkpro_formal_copy_composition_tests PRIVATE
  MKPRO_FORMAL_COPY_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")
mkpro_configure_target(mkpro_formal_copy_composition_tests)
add_test(NAME mkpro.formal_copy_composition_compiler_and_rom
  COMMAND mkpro_formal_copy_composition_tests)

add_executable(mkpro_unit_selector_layout_tests tests/unit_selector_layout_test.cpp)
target_link_libraries(mkpro_unit_selector_layout_tests PRIVATE mkpro_debug mkpro_core)
mkpro_configure_target(mkpro_unit_selector_layout_tests)
add_test(NAME mkpro.unit_selector_layout COMMAND mkpro_unit_selector_layout_tests)

add_executable(mkpro_nullable_callback_projection_tests tests/nullable_callback_projection_test.cpp
  tests/tic_tac_toe_4x4_reference_test.cpp)
target_link_libraries(mkpro_nullable_callback_projection_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_nullable_callback_projection_tests)
target_compile_definitions(mkpro_nullable_callback_projection_tests PRIVATE
  MKPRO_CALLBACK_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")
add_test(NAME mkpro.nullable_callback_projection_compiler_and_rom
  COMMAND mkpro_nullable_callback_projection_tests)
add_executable(mkpro_guarded_tuple_witness_tests tests/guarded_tuple_witness_test.cpp)
target_link_libraries(mkpro_guarded_tuple_witness_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_guarded_tuple_witness_tests)
target_compile_definitions(mkpro_guarded_tuple_witness_tests PRIVATE
  MKPRO_WITNESS_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")
add_test(NAME mkpro.guarded_tuple_witness_compiler_and_rom COMMAND mkpro_guarded_tuple_witness_tests)
add_test(NAME mkpro.nullable_callback_projection_achieved_4x4_size
  COMMAND mkpro_nullable_callback_projection_tests --game)
set_tests_properties(mkpro.nullable_callback_projection_achieved_4x4_size PROPERTIES
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/..")

foreach(variant IN ITEMS permutation inverted helper temporary blocks)
  add_test(NAME mkpro.retained_payload_variant_${variant}
    COMMAND mkpro_nullable_callback_projection_tests --retained-variant ${variant})
  set_tests_properties(mkpro.retained_payload_variant_${variant} PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.." RUN_SERIAL TRUE
    ENVIRONMENT "MKPRO_NATIVE_LAYOUT_JOBS=1" LABELS "compiler;emulator;slow")
endforeach()

add_executable(mkpro_toggle_numeric_transport_tests tests/toggle_numeric_transport_test.cpp)
target_link_libraries(mkpro_toggle_numeric_transport_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_toggle_numeric_transport_tests)
add_test(NAME mkpro.toggle_numeric_transport_compiler_and_rom COMMAND mkpro_toggle_numeric_transport_tests)

add_executable(mkpro_order_reduction_translation_tests tests/order_reduction_translation_test.cpp)
target_link_libraries(mkpro_order_reduction_translation_tests PRIVATE mkpro_debug)
target_compile_definitions(mkpro_order_reduction_translation_tests PRIVATE
  MKPRO_ORDER_REDUCTION_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")
mkpro_configure_target(mkpro_order_reduction_translation_tests)
add_test(NAME mkpro.order_reduction_translation_compiler_and_rom
  COMMAND mkpro_order_reduction_translation_tests)

# The numeric proof API contains fixed-width integers only. A test-local
# implementation overrides that object from the static archive, exercising
# the very same contracts with the portable 128-bit arithmetic implementation.
add_executable(mkpro_order_reduction_translation_fallback_tests
  tests/order_reduction_translation_test.cpp src/core/post_layout_numeric_ranges.cpp)
target_compile_definitions(mkpro_order_reduction_translation_fallback_tests PRIVATE
  MKPRO_FORCE_INT128_FALLBACK=1
  MKPRO_ORDER_REDUCTION_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mkpro_order_reduction_translation_fallback_tests PRIVATE mkpro_debug)
mkpro_configure_target(mkpro_order_reduction_translation_fallback_tests)
add_test(NAME mkpro.order_reduction_translation_portable_compiler_and_rom
  COMMAND mkpro_order_reduction_translation_fallback_tests)
add_test(NAME mkpro.order_reduction_translation_pending_decimal_size
  COMMAND mkpro_order_reduction_translation_tests --pending-decimal-baseline)
set_tests_properties(mkpro.order_reduction_translation_pending_decimal_size
  PROPERTIES LABELS "compiler;examples;slow" TIMEOUT 0)
