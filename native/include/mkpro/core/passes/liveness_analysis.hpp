#pragma once

#include "mkpro/core/passes/helpers.hpp"

#include <compare>
#include <utility>
#include <vector>

namespace mkpro {
struct PreloadReport;
}

namespace mkpro::core {
struct AuthoritativePostLayoutControlFlow;
}

namespace mkpro::core::passes {

struct RegisterEffects {
  RegisterValueSet uses;
  RegisterValueSet must_defs;
  RegisterValueSet may_defs;
  bool uses_all_registers = false;
  bool may_define_any_register = false;
};

struct CallContextLifetime {
  std::size_t instruction = 0;
  RegisterValueSet live_in;
  RegisterValueSet live_out;
};

struct LivenessInfo {
  std::vector<RegisterValueSet> live_in;
  std::vector<RegisterValueSet> live_out;
  bool control_flow_targets_are_exact = true;
  std::vector<int> conservative_flow_sources;
  bool includes_physical_register_universe = true;
  // The public per-instruction sets remain conservative unions. Interference
  // must use the separate rows: unioning two invocations of a shared helper
  // before making a clique invents conflicts between unrelated callers.
  bool matched_call_contexts = false;
  std::vector<CallContextLifetime> call_context_lifetimes;
  // These pairs have equal, compiler-owned entry values (or at least one member
  // proved dead at program entry) and no feasible read of either old value after
  // a write to the other, before its next definition. Ordinary live sets
  // deliberately remain conservative unions.
  std::set<std::pair<std::string, std::string>> guarded_disjoint_pairs = {};
  // Registers whose entry values are proved unreachable before their first
  // must-definition under the closed-entry guarded proof.
  RegisterValueSet guarded_dead_at_entry = {};
};

struct LivenessOptions {
  bool unknown_indirect_flow_to_all = true;
  bool unresolved_direct_flow_to_all = true;
  // Logical-register allocation has an unbounded symbolic namespace. Adding
  // R0..Re as unrelated nodes there would consume fifteen colors before any
  // source value is considered.
  bool include_physical_register_universe = true;
  // Only explicit scalar literal classes may authorize entry-value sharing.
  // Absence keeps the ordinary liveness/interference contract unchanged.
  std::map<std::string, std::string> equal_entry_value_classes = {};
  // A complete compiler-owned program starts at instruction zero. This only
  // narrows the guarded proof's entry set; ordinary live sets still include
  // disconnected fragments. Standalone IR fragments keep arbitrary entries.
  bool closed_program_entry = false;
  // Complete-artifact clients may request independently proved signs of a
  // closed delivered toggle carrier. This is a demand, never a range hint.
  bool discover_toggle_projection_signs = false;
  // Optional complete preload environment for packed-sign demand proofs
  // (e.g. checked setup-expression initializers). When null, falls back to
  // literal entries in equal_entry_value_classes.
  const std::vector<PreloadReport>* runtime_preloads = nullptr;
};

// An old-word observation before an operation in exact execution contexts.
// Omitted context IDs quantify over every invocation of the static operation.
// The use may be a hypothetical observation (including before a store), not
// just an existing machine read. A proved exclusion removes only this edge,
// never an instruction, register, other read or control-flow alternative.
struct GuardedDefinitionUseQuery {
  std::size_t definition = 0;
  std::size_t use = 0;
  std::string register_name;
  std::optional<std::size_t> definition_state = {};
  std::optional<std::size_t> use_state = {};
  auto operator<=>(const GuardedDefinitionUseQuery&) const = default;
};

// Reuse the caller's authoritative graph of these exact ops. Unknown entries,
// effects and exhausted work budgets fail closed. This is the same demand
// proof used for guarded equal-entry lifetime sharing, applied before webs
// are irreversibly united by conservative reaching definitions.
struct GuardedDefinitionUseProof {
  std::set<GuardedDefinitionUseQuery> excluded_uses;
  std::size_t work = 0;
  bool exhausted = false;
};

// Budgeted form for consumers composing this proof with another analysis.
// Work counts predicate fixed-point transfers across all queries together.
// An exhausted result never exports a partially evaluated exclusion.
GuardedDefinitionUseProof analyze_unreachable_definition_uses(
    const std::vector<IrOp>& ops,
    const core::AuthoritativePostLayoutControlFlow& flow,
    const std::vector<GuardedDefinitionUseQuery>& queries,
    LivenessOptions options = {}, std::size_t maximum_work = 400000U);

std::set<GuardedDefinitionUseQuery> prove_unreachable_definition_uses(
    const std::vector<IrOp>& ops,
    const core::AuthoritativePostLayoutControlFlow& flow,
    const std::vector<GuardedDefinitionUseQuery>& queries,
    LivenessOptions options = {});

// Start immediately after an arbitrary instruction, not at a definition of
// the queried register. This distinguishes two dynamic occurrences of the
// same static definition across a loop. Every feasible old-word read before
// overwrite, alias, untyped escape and public terminal bank is an observation.
struct GuardedOldWordQuery {
  std::size_t after_instruction = 0;
  std::string register_name;
  std::optional<std::size_t> execution_state = {};
  auto operator<=>(const GuardedOldWordQuery&) const = default;
};
struct GuardedOldWordProof {
  std::set<GuardedOldWordQuery> dead_words;
  std::size_t work = 0;
  bool exhausted = false;
};
GuardedOldWordProof analyze_dead_old_words(
    const std::vector<IrOp>& ops,
    const core::AuthoritativePostLayoutControlFlow& flow,
    const std::vector<GuardedOldWordQuery>& queries, LivenessOptions options = {},
    std::size_t maximum_work = 400000U);

// An old-word non-observation proof over exact PC/return contexts. Every
// path must overwrite it before a read, escape, or untyped interaction.
// Read-modify-write operations are reads first; a possible write is not a
// kill. The greatest safety fixed point admits infinite paths with no read,
// not an assumption that a cycle eventually terminates.
//
// Typed entered() protocols preserve memory through validated resume edges.
// Their public display contract does not expose private data registers.
// Stack/X1/X2 and numeric-entry equality remain independent obligations.
// Exhaustion exports no partial facts.
struct PostLayoutRegisterDeadnessProof {
  bool proved = false;
  std::vector<RegisterValueSet> before_state;
  std::size_t work = 0;
  bool exhausted = false;
  std::vector<std::string> reasons;
};

PostLayoutRegisterDeadnessProof prove_post_layout_register_deadness(
    const std::vector<IrOp>& ops,
    const core::AuthoritativePostLayoutControlFlow& flow,
    std::size_t maximum_work = 100000U);

struct RegisterInterferenceGraph {
  std::map<std::string, RegisterValueSet> neighbors;

  bool interferes(const std::string& left, const std::string& right) const;
};

RegisterEffects register_effects(const IrOp& op);
LivenessInfo compute_liveness(const std::vector<IrOp>& ops, LivenessOptions options = {});
RegisterInterferenceGraph build_register_interference_graph(const std::vector<IrOp>& ops);
RegisterInterferenceGraph build_register_interference_graph(const std::vector<IrOp>& ops,
                                                            const LivenessInfo& liveness);

} // namespace mkpro::core::passes
