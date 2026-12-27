#pragma once

#include "mkpro/core/post_layout_control_flow.hpp"
#include "mkpro/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mkpro::core {

// Inclusive integer bounds around ordinary decimal values, not raw BCD words.
// integral means every represented value is integral; it is not inferred from
// integral endpoints. Unknown values have no range.
struct OrdinaryNumericRange {
  std::int64_t lower = 0;
  std::int64_t upper = 0;
  bool integral = false;

  bool operator==(const OrdinaryNumericRange&) const = default;
};

std::optional<OrdinaryNumericRange> bound_ordinary_decimal(std::string_view value);

// Evaluates exact finite ordinary-decimal initial values for preloads whose
// setup values are bounded by checked setup input domains (either direct
// setup_input_values or pure arithmetic setup_expression combinations over
// checked setup inputs and literal targets). Registers with duplicate preloads
// or unproved/non-exact expressions are omitted.
std::map<int, std::vector<std::string>> evaluate_exact_finite_setup_preload_values(
    const std::vector<PreloadReport>& preloads);

// Proof environments only. Each row fixes one valuation of every checked
// startup slot; fields reading the same slot are correlated. Unknown setup
// expressions stay opaque. An empty result means no exhaustive partition.
std::vector<std::vector<PreloadReport>> finite_setup_proof_environments(
    const std::vector<PreloadReport>& preloads);

// Outward fixed-point enclosure. This is NOT a lattice or an integrality proof.
// Every endpoint is measured in millionths; values outside the supported
// magnitude domain are unknown, never saturated into a smaller interval.
struct OrdinaryDecimalEnclosure {
  static constexpr std::int64_t scale = 1000000;
  std::int64_t lower = 0, upper = 0;
  bool operator==(const OrdinaryDecimalEnclosure&) const = default;
};

struct OrdinaryStackValue {
  std::optional<OrdinaryNumericRange> range;
  // A numeric-value certificate on normal completion, not canonical BCD
  // memory, a magnitude bound, or permission to change a selector word.
  bool ordinary = false;
  std::optional<OrdinaryDecimalEnclosure> enclosure = std::nullopt;
  // The exact decimal lattice excludes the ROM's exceptional words just
  // below |x| = 1. This does not certify the exponent's magnitude.
  bool excludes_pow10_faults = false;
};

struct PostLayoutMemorySelectorFact {
  std::optional<OrdinaryNumericRange> range;
  bool integer_selector_word = false;
  bool normalized_or_payload = false;
};

struct PostLayoutNumericRangeProof {
  // X immediately before an item, joined over every matched call context.
  // Absence means unknown, including unreachable or externally entered values.
  std::map<std::size_t, OrdinaryNumericRange> x_before;
  // Same original execution-state IDs as the supplied authoritative graph.
  // Keep distinct caller domains even when their physical item joins unknown.
  // Optional expanded progress graphs never export their private state IDs.
  std::map<std::size_t, OrdinaryNumericRange> x_before_state;
  // Stronger word-shape fact, not inferred from integer interval endpoints.
  std::set<std::size_t> canonical_small_integer_states;
  // At these original direct-recall states the source MEMORY word itself
  // is canonical, before recall normalization. Never inferred from X alone.
  std::set<std::size_t> canonical_memory_load_states;
  // Complete guarded definition/use proofs may exclude an execution state.
  // This is distinct from an absent/unknown numeric value; no CFG is edited.
  std::set<std::size_t> unreachable_states;
  // Independent ROM sign-byte certificate (positive sign, including zero).
  // Raw mantissas need not denote ordinary decimals; never manufacture a range.
  std::set<std::size_t> nonnegative_words_before;
  std::set<std::size_t> nonnegative_words_before_state;
  // Opt-in complete stack queries; IDs belong to this exact input graph.
  std::map<std::size_t, std::array<OrdinaryStackValue, 4>> stack_before_state;
  // Opt-in full-stack queries also retain the selector MEMORY class at
  // indirect memory operations. Numeric endpoints alone cannot create it.
  std::map<std::size_t, PostLayoutMemorySelectorFact> memory_selector_before_state;
  std::size_t work = 0;
  bool exhausted = false;
};

struct PostLayoutRegisterNumericProof {
  // Exact original execution states and stock memory homes. An ordinary-value
  // fact is not a canonical stored-word, selector or interval certificate.
  std::map<std::size_t, std::map<int, OrdinaryStackValue>> values;
  std::size_t work = 0;
  bool exhausted = false;
};

enum class NumericRangeInputPolicy {
  Forget,
  // Preserve predecessor registers, never input X or setup-state assumptions.
  // Requires exact typed input/resume edges including their return contexts.
  ValidatedRegisterTransport,
  // Explicit caller contract, not inference from packed state or entered().
  // Only fresh X at a validated typed input boundary is an ordinary decimal.
  // Its magnitude/sign/integrality remain unknown; BCD words are excluded.
  ValidatedOrdinaryDecimalInput,
};

// Demand-driven fixed point on the authoritative return-context graph, without
// a recursive call-depth cutoff. Bottom and unknown are distinct: inductive
// constants may survive loops, but ungrounded cycles never prove a value.
// Ordinary arithmetic uses outward integer enclosures, including fractions.
// Ordinary 10^x uses exact integer-power endpoints for -99 <= x <= 7;
// integral exponents additionally preserve an eight-digit decimal lattice
// when representable. Fractional exponents never imply a rational result.
// Recall-established fresh-literal lift survives proved direct BP chains and
// joins; ungrounded cycles, unsupported paths and external entries reject.
// Positive integral FL counters use their labelled branch/exit semantics.
// Input register transport is opt-in and requires the shared protocol proof.
// Unknown branches
// join both alternatives; expanding ranges widen to unknown after eight changes.
// A separate finite digit-set component keeps word shape through copies/joins.
// Logical operations may certify ordinary 8.x results even for unknown inputs;
// hexadecimal alternatives remain nonnumeric. Widening an interval does not
// erase the independent digit invariant or assume an input range.
// Ordinary-value closure is also independent of interval widening and of
// whether X alone or the entire stack was requested. K frac can recover the
// enclosure [-1, 1] from a proved ordinary value of unknown magnitude. This
// does not certify raw memory shape, arithmetic totality or an unknown input.
// Preload facts apply only to Main, never to resume/manual entries. No host
// floating point. Budget exhaustion discards all facts, never a partial iterate.
PostLayoutNumericRangeProof prove_post_layout_numeric_ranges(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift,
    const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>* preloads = nullptr,
    std::size_t maximum_work = 100000,
    NumericRangeInputPolicy input_policy = NumericRangeInputPolicy::Forget);

// Independent demand for every X/Y/Z/T slot. Existing scalar-range clients
// retain their original lattice and candidate enumeration. Unknown external
// input never gains an ordinary-value assumption; exhaustion exports nothing.
PostLayoutNumericRangeProof prove_post_layout_stack_numeric_values(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift,
    const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>* preloads = nullptr,
    std::size_t maximum_work = 100000,
    NumericRangeInputPolicy input_policy = NumericRangeInputPolicy::Forget);

// Direct, demand-driven reduction proof on a selector-consistent graph.
// Check stored words, memory aliases and packed sign producers without
// unrolling input loops. State IDs belong only to the supplied graph.
PostLayoutNumericRangeProof prove_post_layout_bank_stack_numeric_values(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift, const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>& preloads, std::size_t maximum_work,
    NumericRangeInputPolicy input_policy);

// Resource-bounded full-stack proof. The finite resource and its original
// state map are certified independently; product-state IDs never escape.
PostLayoutNumericRangeProof prove_post_layout_bounded_stack_numeric_values(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift,
    const std::vector<std::size_t>& requested_items,
    const std::vector<PreloadReport>& preloads,
    std::size_t maximum_work = 2000000,
    NumericRangeInputPolicy input_policy = NumericRangeInputPolicy::ValidatedRegisterTransport);

std::optional<OrdinaryNumericRange> bound_ordinary_unary(
    int opcode, const OrdinaryNumericRange& input, bool excludes_pow10_faults = false);
std::optional<OrdinaryNumericRange> bound_ordinary_binary(
    int opcode, const OrdinaryNumericRange& y, const OrdinaryNumericRange& x);

// Demand the existing memory lattice at named items without inserting fake
// recalls or modifying the CFG. Queries are joined only over actual matched
// caller contexts. Unknown typed input and exhaustion export no assumptions.
PostLayoutRegisterNumericProof prove_post_layout_register_numeric_values(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<bool>& automatic_entry_lift,
    const std::map<std::size_t, std::vector<int>>& requested_registers,
    const std::vector<PreloadReport>* preloads = nullptr,
    std::size_t maximum_work = 100000,
    NumericRangeInputPolicy input_policy = NumericRangeInputPolicy::Forget);

} // namespace mkpro::core
