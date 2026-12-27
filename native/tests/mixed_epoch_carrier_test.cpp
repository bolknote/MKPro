#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/emit/lowering/proc_raw_setup.hpp"
#include "mkpro/core/joint_representation_search.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/passes/finite_mode_representation.hpp"
#include "mkpro/core/passes/liveness_analysis.hpp"
#include "mkpro/core/passes/contextual_copy_transport.hpp"
#include "mkpro/core/passes/semantic_region_folding.hpp"
#include "mkpro/core/passes/zero_underflow_constant.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"
#include "mkpro/core/post_layout_packed_sign.hpp"
#include "mkpro/core/stable_register_value_flow.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace mkpro;
using namespace mkpro::core;
using mkpro::tests::require;

void append(std::vector<MachineItem>& items, std::initializer_list<int> codes) {
  for (const int code : codes)
    items.push_back(MachineItem::op(code, "mixed epoch fixture"));
}
void target(std::vector<MachineItem>& items, int code, const std::string& label) {
  append(items, {code});
  items.push_back(MachineItem::address(label));
}
void finish(std::vector<MachineItem>& items) {
  append(items, {0x6b, 0x6c, 0x6d, 0x6e, 0x6b, 0x10, 0x50});
  items.back().stop_disposition = StopDisposition::Terminal;
}
enum class Variant { Normal, Unknown, UnknownJoin, Zero, Negative, TooSmall,
                     Overflow, Alias, LastX, LiveZ, Resume, MixedProduct,
                     PredicateValue, PredicateStack, PredicateStop, InvertedEncoding,
                     FractionalScore, MaskedScore, RawMaskedScore, LeakedMaskedScore };

std::vector<MachineItem> fixture(Variant variant = Variant::Normal,
                               int reg = 8, int seed = 1, int iterations = 2,
                               int predicate = 0) {
  std::vector<MachineItem> items;
  append(items, {0x45, seed, 0x40 + reg});
  items.push_back(MachineItem::label("products"));
  for (int product = 0; product < 3; ++product) {
    append(items, {0x6b, 0x60 + reg, 1, 0});
    if (variant == Variant::InvertedEncoding)
      append(items, {0x0b});
    append(items, {0x13, 0x12, 0x4a});
    if (product == 0 && variant == Variant::LiveZ)
      append(items, {0x25, 0x25, 0x47});
  }
  append(items, {iterations, 0x40});
  items.push_back(MachineItem::label("again"));
  if (predicate != 0) {
    append(items, {0x60 + reg});
    target(items, predicate, "predicate-taken");
    if (variant == Variant::PredicateValue)
      append(items, {0x47});
    if (variant == Variant::PredicateStack)
      append(items, {0x0e, 0x14, 0x47});
    if (variant == Variant::PredicateStop) {
      append(items, {0x50});
      items.back().stop_disposition = StopDisposition::Resumable;
    }
    append(items, {2, 0x46});
    target(items, 0x51, "predicate-joined");
    items.push_back(MachineItem::label("predicate-taken"));
    append(items, {5, 0x46});
    items.push_back(MachineItem::label("predicate-joined"));
  }
  append(items, {0x6b});
  target(items, 0x57, "high");
  append(items, {0x46, variant == Variant::UnknownJoin ? 0x6b : 3});
  target(items, 0x51, "chosen");
  items.push_back(MachineItem::label("high"));
  append(items, {0x46, 7});
  items.push_back(MachineItem::label("chosen"));
  append(items, {0x49});
  if (variant == Variant::Unknown || variant == Variant::MaskedScore ||
      variant == Variant::RawMaskedScore || variant == Variant::LeakedMaskedScore)
    append(items, {0x6b, 0x49});
  if (variant == Variant::Zero || variant == Variant::TooSmall)
    append(items, {variant == Variant::Zero ? 0 : 1, 0x49});
  if (variant == Variant::Overflow)
    append(items, {9, 0, 0, 0, 0, 0, 0, 0, 0x49});
  if (variant == Variant::Alias) {
    append(items, {0x6b, 0xb7}); // Unknown input may overwrite the bounded score.
    items.back().indirect_memory_targets = std::vector<int>{9};
  }
  if (variant == Variant::Resume) {
    append(items, {0x50});
    items.back().stop_disposition = StopDisposition::Resumable;
  }
  target(items, 0x53, "score");
  if (variant == Variant::Negative)
    append(items, {0x0b});
  items.push_back(MachineItem::label("boundary"));
  append(items, {0x60 + reg, 0x36, 0x40 + reg});
  if (variant == Variant::LastX)
    append(items, {0x0f, 0x47});
  target(items, 0x5d, variant == Variant::MixedProduct ? "products" : "again");
  append(items, {0x60 + reg, 0x44});
  finish(items);
  items.push_back(MachineItem::label("score"));
  if (variant == Variant::MaskedScore || variant == Variant::RawMaskedScore ||
      variant == Variant::LeakedMaskedScore) {
    if (variant == Variant::LeakedMaskedScore) append(items, {9, 8});
    append(items, {0x69, 0x6e,
                   variant == Variant::RawMaskedScore ? 0x38 : 0x37, 0x35, 0x22});
    // K AND keeps Y. Only a fresh literal after the square makes it the
    // addend; the negative fixture intentionally leaks the unbounded input.
    if (variant != Variant::LeakedMaskedScore) append(items, {9, 8});
    append(items, {0x10, 0x52});
    return items;
  }
  if (variant == Variant::FractionalScore) {
    // A positive reduction assembled from a loop counter, a fractional
    // runtime preload and nested decimal arithmetic, not an integer literal.
    append(items, {9, 8, 0x69, 0x60, 0x15, 0x13, 0x35, 0x6e,
                   0x11, 0x22, 0x10, 0x52});
    return items;
  }
  target(items, 0x53, "square");
  append(items, {0x52});
  items.push_back(MachineItem::label("square"));
  append(items, {0x69, 0x22, 0x52});
  return items;
}

int cells(const std::vector<MachineItem>& items) {
  return static_cast<int>(std::count_if(items.begin(), items.end(),
      [](const auto& item) { return item.kind != MachineItemKind::Label; }));
}
std::vector<passes::PassResult> candidates(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>* preloads = nullptr, bool sign_cuts = false) {
  CompileOptions options;
  options.defer_return_suffix_until_callee_hole = true;
  return passes::finite_mode_representation_candidates(
      raise_machine_to_ir(items), {options},
      {.maximum_candidates = 32, .runtime_preloads = preloads, .nonnegative_max_cuts = sign_cuts});
}
bool mixed(const passes::PassResult& result) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
      [](const auto& report) { return report.name == "mixed-epoch-coefficient-state-carrier"; });
}
std::vector<std::string> observe(const std::vector<MachineItem>& items,
                                 const std::string& input,
                                 const std::vector<PreloadReport>* preloads = nullptr,
                                 bool resume = false) {
  const auto resolved = resolve_machine_items(items);
  require(resolved.diagnostics.empty(), "mixed fixture must resolve");
  std::vector<int> codes;
  for (const auto& step : resolved.steps)
    codes.push_back(step.opcode);
  emulator::MK61 calc;
  require(calc.load_program(codes).diagnostics.empty(), "mixed fixture must fit ROM memory");
  constexpr std::array<const char*, 15> names{
      "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "a", "b", "c", "d", "e"};
  for (std::size_t i = 0; i < names.size(); ++i)
    calc.set_register(names[i], std::to_string(i + 2U));
  calc.set_register("b", input);
  if (preloads)
    for (const auto& preload : *preloads)
      calc.set_register(preload.register_name, preload.value);
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(15000, 8).stopped, "mixed fixture must stop");
  if (resume) {
    calc.press("\u0421/\u041f");
    require(calc.run_until_stable(15000, 8).stopped, "restored carrier must resume safely");
  }
  std::vector<std::string> values{calc.display_text(true)};
  calc.press(".");
  values.push_back(calc.display_text(true));
  for (const char* name : {"X", "Y", "Z", "T", "X1"})
    values.push_back(calc.read_register(name));
  for (const char* name : names)
    values.push_back(calc.read_register(name));
  return values;
}

void positive_compiler_rom_and_sizes() {
  for (const int reg : {2, 8})
    for (const int seed : {1, 4})
      for (const int iterations : {1, 2}) {
        const auto source = fixture(Variant::Normal, reg, seed, iterations);
        const auto results = candidates(source);
        const auto found = std::find_if(results.begin(), results.end(), mixed);
        require(found != results.end(), "max must separate finite and dynamic carrier epochs");
        const auto after = lower_ir_to_machine(found->ops);
        require(cells(source) == 58 && cells(after) == 51,
                "mixed-epoch baseline must shrink 58 to 51 without a new register: " +
                    std::to_string(cells(source)) + " -> " + std::to_string(cells(after)));
        require(found->preloads.empty(), "mixed ordinary carrier needs no new setup");
        require(build_post_layout_control_flow(after).proved, "final mixed CFG must prove");
        for (const std::string input : {"-7", "0", "13"})
          require(observe(source, input) == observe(after, input),
                  "mixed epochs must preserve all registers, stack, X1 and decimal-entry state");
      }
}

void negative_contracts() {
  for (const auto variant : {Variant::Unknown, Variant::UnknownJoin, Variant::Zero,
                            Variant::Negative, Variant::TooSmall, Variant::Overflow,
                            Variant::Alias, Variant::LastX, Variant::LiveZ,
                            Variant::Resume, Variant::MixedProduct}) {
    const auto results = candidates(fixture(variant));
    require(std::none_of(results.begin(), results.end(), mixed),
            "unsafe mixed boundary must reject: " + std::to_string(static_cast<int>(variant)));
  }
}

void predicate_epoch_contracts() {
  // Keep the indirect destination outside the resized region. The pass has
  // no right to retune the selector just because the data codec got smaller.
  const auto indirect_fixture = [](int direct, int indirect, Variant variant) {
    auto body = fixture(variant, 8, 1, 2, direct);
    std::vector<MachineItem> code;
    target(code, 0x51, "entry");
    code.push_back(MachineItem::label("stub"));
    target(code, 0x51, "predicate-taken");
    code.push_back(MachineItem::label("entry"));
    for (std::size_t i = 0; i < body.size(); ++i) {
      if (i + 1U < body.size() && body[i].kind == MachineItemKind::Op &&
          body[i].opcode == direct && body[i+1U].kind == MachineItemKind::Address &&
          body[i+1U].target == IrTarget{std::string("predicate-taken")}) {
        append(code, {indirect});
        code.back().indirect_flow_targets = std::vector<IrTarget>{"stub"};
        ++i;
      } else code.push_back(body[i]);
    }
    return code;
  };
  const std::vector<PreloadReport> selector{{.register_name="7", .value="2"}};
  for (const auto [direct, indirect] : std::array<std::pair<int,int>,4>{{
      {0x57,0x77}, {0x59,0x97}, {0x5c,0xc7}, {0x5e,0xe7}}}) {
    const auto source = indirect_fixture(direct, indirect, Variant::Normal);
    const auto results = candidates(source, &selector);
    const auto found = std::find_if(results.begin(), results.end(), mixed);
    require(found != results.end(), "independent stable predicate must not end the finite web");
    const auto after = lower_ir_to_machine(found->ops);
    require(cells(after) == cells(source)-7, "indirect predicate must retain the seven-cell saving");
    for (const auto* input : {"-7","0","13"})
      require(observe(source,input,&selector)==observe(after,input,&selector),
              "indirect predicate must preserve the ROM continuation, registers and stack");
  }
  for (int indirect : {0x98,0x93}) {
    const auto results = candidates(indirect_fixture(0x59,indirect,Variant::Normal), &selector);
    require(std::none_of(results.begin(),results.end(),mixed),
            "a self-addressed or mutating predicate is not a separate stable observation");
  }
  const auto exposed = candidates(indirect_fixture(0x59,0x97,Variant::PredicateValue), &selector);
  require(std::none_of(exposed.begin(),exposed.end(),mixed),
          "a stable selector does not hide an observed encoded X");
  for (const int reg : {2, 8})
    for (const int predicate : {0x57, 0x59, 0x5c, 0x5e})
      for (const int seed : {1, 4}) {
        const auto source = fixture(Variant::Normal, reg, seed, 2, predicate);
        const auto results = candidates(source);
        const auto found = std::find_if(results.begin(), results.end(), mixed);
        require(found != results.end(), "predicate join must not merge finite and dynamic codecs");
        const auto after = lower_ir_to_machine(found->ops);
        require(cells(after) == cells(source) - 7,
                "predicate observations retain the seven-cell mixed-epoch saving");
        require(std::any_of(found->optimizations.begin(), found->optimizations.end(),
            [](const auto& report) {
              return report.detail.find("predicate-only observations") != std::string::npos;
            }), "explain must identify the independently proved predicate observation");
        for (const char* input : {"-7", "0", "13"})
          require(observe(source, input) == observe(after, input),
                  "mixed predicate continuations must preserve all registers and hidden stack state");
      }
  for (const auto variant : {Variant::PredicateValue, Variant::PredicateStack,
                            Variant::PredicateStop, Variant::InvertedEncoding}) {
    // Make the observation reachable in both finite and dynamic epochs.
    // An impossible arm is not a valid negative contract.
    const int predicate = variant == Variant::InvertedEncoding ? 0x5c : 0x59;
    const auto results = candidates(fixture(variant, 8, 1, 2, predicate));
    require(std::none_of(results.begin(), results.end(), mixed),
            "equal predicate outcomes alone do not prove numerical or hidden-state observations: " +
                std::to_string(static_cast<int>(variant)));
  }
  // Equality/non-equality ignores the sign, unlike the two ordering tests.
  const auto source = fixture(Variant::InvertedEncoding, 8, 1, 2, 0x57);
  const auto results = candidates(source);
  const auto found = std::find_if(results.begin(), results.end(), mixed);
  require(found != results.end(), "predicate certificate must use its actual truth table");
  for (const char* input : {"-7", "0", "13"})
    require(observe(source, input) == observe(lower_ir_to_machine(found->ops), input),
            "inverted nonzero encoding must preserve both mixed continuations");
}

std::size_t boundary_item(const std::vector<MachineItem>& items) {
  const auto found = std::find_if(items.begin(), items.end(),
      [](const auto& item) { return item.kind == MachineItemKind::Label && item.name == "boundary"; });
  require(found != items.end(), "range fixture boundary must exist");
  return static_cast<std::size_t>(found - items.begin()) + 1U;
}

void range_contracts() {
  require(bound_ordinary_decimal("-0.1") == OrdinaryNumericRange{-1, 0, false} &&
              bound_ordinary_decimal("0.1") == OrdinaryNumericRange{0, 1, false} &&
              bound_ordinary_decimal("17") == OrdinaryNumericRange{17, 17, true},
          "ordinary decimal enclosure is exact and does not turn fractional endpoints integral");
  for (const char* word : {"A-2", "1e200", "-0", "100000000", ""})
    require(!bound_ordinary_decimal(word), "raw/oversized/unsupported words have no ordinary proof");
  const auto source = fixture();
  const auto flow = build_post_layout_control_flow(source);
  const auto entry = analyze_post_layout_automatic_entry_lift(source, flow, 100000);
  require(entry.has_value(), "range fixture entry facts");
  const auto requested = boundary_item(source);
  const auto proof = prove_post_layout_numeric_ranges(source, flow, *entry, {requested});
  require(!proof.exhausted && proof.x_before.at(requested) == OrdinaryNumericRange{9, 49, true},
          "bounds must join unknown branches and follow both nested returns");
  const auto limited = prove_post_layout_numeric_ranges(source, flow, *entry, {requested}, nullptr, 1);
  require(limited.exhausted && limited.x_before.empty(), "budget exhaustion must not export partial facts");
  const auto again = prove_post_layout_numeric_ranges(source, flow, *entry, {requested});
  require(proof.x_before == again.x_before && proof.work == again.work,
          "range proof work and results must be deterministic");

  // There is no definition of R9 after the main entry. A main-only preload
  // proves it, but a resume entry must invalidate the same fact.
  for (const bool resume : {false, true}) {
    std::vector<MachineItem> items;
    append(items, {0x45});
    if (resume) {
      append(items, {0x50});
      items.back().stop_disposition = StopDisposition::Resumable;
    }
    append(items, {0x69});
    items.push_back(MachineItem::label("boundary"));
    finish(items);
    const auto graph = build_post_layout_control_flow(items);
    const auto lift = analyze_post_layout_automatic_entry_lift(items, graph, 100000);
    require(lift.has_value(), "preload fixture entry facts");
    const std::vector<PreloadReport> preloads{{.register_name = "9", .value = "7"}};
    const auto at = boundary_item(items);
    const auto facts = prove_post_layout_numeric_ranges(items, graph, *lift, {at}, &preloads);
    require(facts.x_before.contains(at) != resume, "preload facts apply only to the main entry");
  }
}

void iterative_range_contracts() {
  for (const int distance : {0, 600})
    for (const bool growing : {false, true}) {
      std::vector<MachineItem> items;
      append(items, {0x45, 7, 0x49, 2, 0x40});
      items.push_back(MachineItem::label("range-loop"));
      for (int i = 0; i < distance; ++i)
        append(items, {0x54});
      if (growing)
        append(items, {0x69, 1, 0x10, 0x49});
      append(items, {0x69});
      items.push_back(MachineItem::label("boundary"));
      target(items, 0x5d, "range-loop");
      finish(items);
      const auto flow = build_post_layout_control_flow(items);
      require(flow.proved, "iterative range fixture must have a proved logical CFG");
      const auto entry = analyze_post_layout_automatic_entry_lift(items, flow, 100000);
      require(entry.has_value(), "iterative range fixture entry facts");
      const auto requested = boundary_item(items);
      const auto result = prove_post_layout_numeric_ranges(items, flow, *entry, {requested});
      require(!result.exhausted, "transport distance must not exhaust a recursion-depth limit");
      if (growing)
        require(result.x_before.empty(), "expanding recurrence must widen, not freeze a partial range");
      else
        require(result.x_before.at(requested) == OrdinaryNumericRange{7, 7, true},
                "grounded loop invariant must survive arbitrarily many transparent transports");
      const auto limited = prove_post_layout_numeric_ranges(items, flow, *entry, {requested}, nullptr, 1);
      require(limited.exhausted && limited.x_before.empty(),
              "an interrupted fixed point must never publish partial bounds");
    }
}

void fractional_score_composition() {
  const std::vector<PreloadReport> preloads{
      {.register_name = "e", .value = "4.1200076E-1"}};
  const auto source = fixture(Variant::FractionalScore);
  const auto results = candidates(source, &preloads);
  const auto found = std::find_if(results.begin(), results.end(), mixed);
  require(found != results.end(),
          "FL and fractional range proofs must compose with finite carrier encoding");
  const auto after = lower_ir_to_machine(found->ops);
  require(cells(after) == cells(source) - 7,
          "composed range/carrier transformation must retain its seven-cell saving");
  for (const char* input : {"-7", "0", "13"})
    require(observe(source, input, &preloads) == observe(after, input, &preloads),
            "fractional reduction composition must preserve registers and hidden stack state");
  auto unknown = preloads;
  unknown.front().value = "A-2";
  const auto rejected = candidates(source, &unknown);
  require(std::none_of(rejected.begin(), rejected.end(), mixed),
          "an opaque runtime coefficient must not gain an ordinary range");
}


void masked_score_composition() {
  const std::vector<PreloadReport> preloads{
      {.register_name = "e", .value = "77777777"}};
  const auto source = fixture(Variant::MaskedScore);
  const auto results = candidates(source, &preloads);
  const auto found = std::find_if(results.begin(), results.end(), mixed);
  require(found != results.end(),
          "a sanitizing mask must prove the dynamic reduction without restricting the input");
  const auto after = lower_ir_to_machine(found->ops);
  require(cells(after) == cells(source) - 7,
          "digit-set, numeric-range and mixed-epoch proofs must compose to save seven cells");
  require(build_post_layout_control_flow(after).proved, "masked score final CFG must prove");
  for (const char* input : {"-7", "0", "13", "99999999", "1e99", "-1e99"})
    require(observe(source, input, &preloads) == observe(after, input, &preloads),
            "masked score recoding must preserve data, X1, decimal-entry and return behavior");
  for (const auto variant : {Variant::RawMaskedScore, Variant::LeakedMaskedScore}) {
    const auto rejected = candidates(fixture(variant), &preloads);
    require(std::none_of(rejected.begin(), rejected.end(), mixed),
            "a raw result or leaked unbounded Y cannot prove an ordinary positive score");
  }

  const LayoutSearchArtifact root{.items = source, .preloads = preloads};
  const auto incomplete = expand_joint_representation_transactions(root, {}, false);
  require(std::none_of(incomplete.begin(), incomplete.end(), [](const auto& edge) {
            return std::any_of(edge.node.optimizations.begin(), edge.node.optimizations.end(),
                [](const auto& report) {
                  return report.name == "mixed-epoch-coefficient-state-carrier";
                });
          }), "an incomplete preload environment must not borrow the mask's setup value");
  const auto edges = expand_joint_representation_transactions(root, {}, true);
  require(std::any_of(edges.begin(), edges.end(), [&](const auto& edge) {
            return cells(edge.node.items) < cells(source) &&
                std::any_of(edge.node.optimizations.begin(), edge.node.optimizations.end(),
                    [](const auto& report) {
                      return report.name == "mixed-epoch-coefficient-state-carrier";
                    });
          }), "the digit/range certificate must reach the production joint search");
}

void production_frontier() {
  const LayoutSearchArtifact root{.items = fixture()};
  const auto first = expand_joint_representation_transactions(root, {}, false);
  const auto second = expand_joint_representation_transactions(root, {}, false);
  require(first.size() == second.size(), "mixed frontier is deterministic");
  bool found = false;
  for (std::size_t i = 0; i < first.size(); ++i) {
    require(same_layout_search_artifact(first[i].node, second[i].node),
            "mixed production alternatives must repeat byte for byte");
    for (const auto& report : first[i].node.optimizations)
      if (report.name == "mixed-epoch-coefficient-state-carrier") {
        require(cells(first[i].node.items) < cells(root.items), "production alternative actually shrinks");
        found = true;
      }
  }
  require(found, "normalizing max must be part of the production representation search");
}

void laid_out_production_frontier() {
  std::vector<MachineItem> items;
  target(items, 0x51, "boot");
  items.push_back(MachineItem::label("callback"));
  append(items, {0x52}); // A fixed companion target at physical 02.
  items.push_back(MachineItem::label("boot"));
  append(items, {0x45, 0, 2, 0x4c, 0xac});
  items[items.size() - 4U].mnemonic = "0";
  items[items.size() - 3U].mnemonic = "2";
  items[items.size() - 4U].roles = {
      make_late_bound_decimal_selector_role(LateBoundDecimalSelectorPart::High, "callback"),
      "late-decimal-selector-register:c"};
  items[items.size() - 3U].roles = {
      make_late_bound_decimal_selector_role(LateBoundDecimalSelectorPart::Low, "callback"),
      "late-decimal-selector-register:c"};
  items.back().roles = {"late-decimal-selector-consumer", "late-decimal-selector-register:c"};
  items.back().indirect_flow_targets = std::vector<IrTarget>{2};
  const auto body = fixture();
  items.insert(items.end(), body.begin(), body.end());
  int address = 0;
  for (auto& item : items)
    if (item.kind != MachineItemKind::Label)
      item.roles.push_back("finalization-cell-origin:" + std::to_string(address++));
  const LayoutSearchArtifact root{.items = items};
  const auto edges = expand_joint_representation_transactions(root, {});
  const auto found = std::find_if(edges.begin(), edges.end(), [](const auto& edge) {
    return std::any_of(edge.node.optimizations.begin(), edge.node.optimizations.end(),
        [](const auto& report) { return report.name == "mixed-epoch-coefficient-state-carrier"; });
  });
  require(found != edges.end(),
          "closed late selectors and stale cell-number provenance must not freeze arithmetic optimization");
  require(cells(found->node.items) == cells(items) - 7,
          "laid-out mixed-epoch baseline must retain the seven-cell arithmetic saving");
  const auto rebound = rebind_late_bound_decimal_selectors(
      found->node.items, {.minimum_target_address = 0});
  require(rebound.diagnostics.empty() && rebound.proofs.size() == 1U &&
              rebound.proofs.front().target_address == 2,
          "the existing companion charge must retain both its target identity and physical address");
  require(build_post_layout_control_flow(found->node.items).proved,
          "the final symbolic-to-physical artifact must have an authoritative CFG");
  for (const char* input : {"-7", "0", "13"})
    require(observe(items, input) == observe(found->node.items, input),
            "late arithmetic composition must preserve registers, stack, X1, X2 and return behavior");
  auto stale = root;
  const auto high = std::find_if(stale.items.begin(), stale.items.end(), [](const auto& item) {
    return std::any_of(item.roles.begin(), item.roles.end(),
                       [](const auto& role) { return role.starts_with("late-decimal-selector-high:"); });
  });
  require(high != stale.items.end(), "fixture needs a selector high digit");
  high->opcode = 9;
  high->mnemonic = "9";
  const auto rejected = expand_joint_representation_transactions(stale, {});
  require(std::none_of(rejected.begin(), rejected.end(), [](const auto& edge) {
    return std::any_of(edge.node.optimizations.begin(), edge.node.optimizations.end(),
        [](const auto& report) { return report.name == "mixed-epoch-coefficient-state-carrier"; });
  }), "typed roles must not silently repair a stale executable selector");
}

bool recovered(const passes::PassResult& result) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
      [](const auto& report) { return report.name == "finite-mode-exit-recovery"; });
}
enum class ExitVariant { Normal, Taken, SharedDynamic, Shadow, FurtherProjection,
                         SideEntry, Resume, RawPredicate, Unprofitable, UnaliasedStore, AliasedStore };

std::vector<MachineItem> exit_fixture(ExitVariant variant = ExitVariant::Normal,
                                     int reg = 8, int seed = 1, int shift = 1) {
  std::vector<MachineItem> items;
  append(items, {0x45, seed});
  if (variant != ExitVariant::SharedDynamic)
    append(items, {0x0b});
  append(items, {0x40 + reg});
  if (variant == ExitVariant::UnaliasedStore || variant == ExitVariant::AliasedStore) {
    const int destination = variant == ExitVariant::AliasedStore ? reg : 9;
    append(items, {destination, 0x47, 0x6b, 0xb7});
    items.back().indirect_memory_targets = std::vector<int>{destination};
  }
  const auto product = [&] {
    append(items, {0x6b, 0x60 + reg, 1});
    for (int i = 0; i < shift; ++i) append(items, {0});
    append(items, {0x13, 0x12, 0x4a});
  };
  for (int i = 0; i < (variant == ExitVariant::Unprofitable ? 1 : 3); ++i)
    product();
  append(items, {0x6b, 0x6c, 0x6d, 0x6e, 0x6b, 0x10, 0x46});
  if (variant == ExitVariant::SideEntry) {
    append(items, {0x6b});
    target(items, 0x59, "exit");
  }
  append(items, {0x6b});
  target(items, 0x59, "check"); // Negative input bypasses the positive reduction.
  append(items, {7, 0x22, 0x60 + reg, 0x36, 0x40 + reg});
  items.push_back(MachineItem::label("check"));
  append(items, {0x60 + reg});
  const auto predicate = items.size();
  target(items, variant == ExitVariant::Taken || variant == ExitVariant::SharedDynamic
                    ? 0x59 : 0x5c,
         variant == ExitVariant::Taken ? "exit" : "normalized");
  if (variant == ExitVariant::RawPredicate)
    items[predicate].raw = true;
  if (variant == ExitVariant::Taken)
    finish(items);
  items.push_back(MachineItem::label("exit"));
  if (variant == ExitVariant::FurtherProjection) {
    append(items, {0, 0x14, 0x47});
    product();
    finish(items);
  } else {
    append(items, {variant == ExitVariant::Shadow ? 0x0a : 0, 0x50});
    items.back().stop_disposition = variant == ExitVariant::Resume
        ? StopDisposition::Resumable : StopDisposition::Terminal;
  }
  if (variant != ExitVariant::Taken) {
    items.push_back(MachineItem::label("normalized"));
    finish(items);
  }
  return items;
}

void finite_exit_compiler_rom_and_sizes() {
  for (const auto variant : {ExitVariant::Normal, ExitVariant::UnaliasedStore})
  for (const int reg : {2, 8})
    for (const int seed : {1, 4})
      for (const int shift : {1, 2}) {
        const auto source = exit_fixture(variant, reg, seed, shift);
        const int transport = variant == ExitVariant::UnaliasedStore ? 4 : 0;
        const auto results = candidates(source);
        const auto found = std::find_if(results.begin(), results.end(), recovered);
        require(found != results.end(), "finite exit needs a real, stack-preserving recovery");
        const auto after = lower_ir_to_machine(found->ops);
        require(cells(source) == 52 + 3 * (shift - 1) + transport &&
                    cells(after) == 48 + (shift - 1) + transport,
                "recovered-exit size baseline includes every recovery cell: " +
                    std::to_string(cells(source)) + " -> " + std::to_string(cells(after)));
        require(found->preloads.empty(), "exit repair must not borrow an unproved register");
        require(build_post_layout_control_flow(after).proved, "recovered final CFG must prove");
        for (const char* input : {"-7", "0", "13"})
          require(observe(source, input) == observe(after, input),
                  "finite and dynamic exits must preserve all registers, stack, X1 and X2");
      }
  for (const auto variant : {ExitVariant::Taken, ExitVariant::SharedDynamic,
                            ExitVariant::Shadow, ExitVariant::FurtherProjection,
                            ExitVariant::SideEntry,
                            ExitVariant::RawPredicate, ExitVariant::Unprofitable, ExitVariant::AliasedStore}) {
    const auto rejected = candidates(exit_fixture(variant));
    require(std::none_of(rejected.begin(), rejected.end(), mixed),
            "unsafe or unprofitable recovery must reject: " +
                std::to_string(static_cast<int>(variant)));
  }
  const auto resumable = exit_fixture(ExitVariant::Resume);
  const auto resumed_candidates = candidates(resumable);
  const auto resumed = std::find_if(resumed_candidates.begin(), resumed_candidates.end(), recovered);
  require(resumed != resumed_candidates.end(), "restoring the carrier permits a resumable exit");
  for (const bool resume : {false, true})
    require(observe(resumable, "-7", nullptr, resume) ==
                observe(lower_ir_to_machine(resumed->ops), "-7", nullptr, resume),
            "a restored epoch preserves the first stop and the resumed continuation");

  const auto impossible = fixture(Variant::PredicateValue, 8, 1, 2, 0x5c);
  const auto accepted = candidates(impossible);
  const auto found = std::find_if(accepted.begin(), accepted.end(), recovered);
  require(found != accepted.end(), "a proved impossible numerical observation is not live");
  for (const char* input : {"-7", "0", "13"})
    require(observe(impossible, input) == observe(lower_ir_to_machine(found->ops), input),
            "finite truth-table pruning must preserve actual branch decisions");

  const LayoutSearchArtifact root{.items = exit_fixture()};
  const auto first = expand_joint_representation_transactions(root, {}, false);
  const auto second = expand_joint_representation_transactions(root, {}, false);
  require(first.size() == second.size(), "exit-recovery frontier size is deterministic");
  bool smaller = false;
  for (std::size_t i = 0; i < first.size(); ++i) {
    require(same_layout_search_artifact(first[i].node, second[i].node),
            "exit-recovery frontier repeats byte for byte");
    if (cells(first[i].node.items) <= cells(root.items) - 4 &&
        std::any_of(first[i].node.optimizations.begin(), first[i].node.optimizations.end(),
            [](const auto& report) { return report.name == "finite-mode-exit-recovery"; }))
      smaller = true;
  }
  require(smaller, "complete exit recovery must participate in the production joint search");
}

std::vector<std::string> exponent_recovery_observation(
    const std::string& word, int predicate, int shift, bool repair, int context,
    bool raw_word = false) {
  std::vector<int> code;
  if (context == 1) code = {3, 0x0c, 2};
  if (context == 2) code = {0x0e};
  if (context == 3) code = {0x0d};
  code.push_back(0x68);
  const int next = static_cast<int>(code.size()) + 2;
  code.insert(code.end(), {predicate, (next / 10) * 16 + next % 10});
  if (repair) code.insert(code.end(), {0x0c, shift, 0x48});
  code.insert(code.end(), {0, 0x50});
  emulator::MK61 calc;
  require(calc.load_program(code).diagnostics.empty(), "exponent recovery ROM load");
  calc.set_register("X", "101").set_register("Y", "103")
      .set_register("Z", "107").set_register("T", "109")
      .set_register("X1", "113");
  if (raw_word)
    calc.set_register_word("8", word);
  else
    calc.set_register("8", word);
  calc.press_sequence({"\u0412/\u041e", "\u0421/\u041f"});
  require(calc.run_until_stable(5000, 8).stopped, "exponent recovery ROM stop");
  std::vector<std::string> result;
  for (const char* name : {"X", "Y", "Z", "T", "X1", "8"})
    result.push_back(calc.read_register(name));
  calc.press(".");
  result.push_back(calc.display_text(true));
  return result;
}

void exponent_recovery_rom_facts() {
  struct Row { std::string original, encoded; int shift; };
  for (const auto& row : std::vector<Row>{
           {"1", "0.1", 1}, {"7", "0.7", 1}, {"-4", "-0.4", 1},
           {"9", "0.09", 2}, {"42", "0.42", 2}, {"-42", "-0.42", 2},
           {"37", "3.7", 1}, {"1200", "12", 2},
           {"1234567", "123456.7", 1}, {"1", "0.000001", 6}}) {
    const bool negative = row.original.front() == '-';
    for (const int predicate : {0x57, negative ? 0x5c : 0x59})
      for (int context = 0; context < 4; ++context)
        require(exponent_recovery_observation(row.original, predicate, row.shift, false, context) ==
                    exponent_recovery_observation(row.encoded, predicate, row.shift, true, context),
                "true predicate exponent/store repair preserves stack, register, X1 and X2: " +
                    row.original + " / " + row.encoded + " context " + std::to_string(context));
  }
  require(exponent_recovery_observation("1", 0x5c, 1, false, 0) !=
              exponent_recovery_observation("0.1", 0x5c, 1, true, 0, true),
          "taken-branch entry shadow is a real ROM counterexample, not an arbitrary restriction");
  for (const int predicate : {0x57, 0x59, 0x5c, 0x5e})
    for (const int value : {-1, 0, 1}) {
      emulator::MK61 calc;
      require(calc.load_program({0x68, predicate, 0x05, 2, 0x50, 3, 0x50})
                  .diagnostics.empty(), "predicate direction ROM load");
      calc.set_register("8", std::to_string(value));
      calc.press_sequence({"\u0412/\u041e", "\u0421/\u041f"});
      require(calc.run_until_stable(3000, 8).stopped, "predicate direction ROM stop");
      const bool truth = predicate == 0x57 ? value != 0 : predicate == 0x59 ? value >= 0 :
                         predicate == 0x5c ? value < 0 : value == 0;
      require(calc.read_register("X") == (truth ? "2," : "3,"),
              "all four direct predicates fall through on true and branch on false");
    }
}


enum class ManualEpochVariant {
  Direct, BothArms, Callee, FirstPhaseKill, OneArmRead, AliasRecall,
  DefiniteIndirectStore, PossibleIndirectStore, Selector, Counter, NoWrite,
  CycleBeforeWrite, CycleWithRead, RepeatedPrompt, Untyped, Raw, BrokenPhase, DisplayedCarrier,
  DisplayedCarrierLastX
};

std::vector<MachineItem> manual_epoch_fixture(ManualEpochVariant variant, int reg = 8) {
  std::vector<MachineItem> items;
  append(items, {0x45, 1, 0x40 + reg});
  for (int product = 0; product < 3; ++product)
    append(items, {0x6b, 0x60 + reg, 1, 0, 0x13, 0x12, 0x4a});
  items.push_back(MachineItem::label("manual-prompt-setup"));
  append(items, {0x6b, 0x6c, 0x6d, 0x6e, 0x6b, 0x10});
  if (variant == ManualEpochVariant::DisplayedCarrier ||
      variant == ManualEpochVariant::DisplayedCarrierLastX)
    append(items, {0x60 + reg});
  append(items, {0x50});
  items.back().stop_disposition = StopDisposition::Resumable;
  items.back().manual_interaction =
      ManualInteractionAnchor{41, -1, ManualInteractionAnchorKind::PromptStop};
  if (variant != ManualEpochVariant::Untyped)
    items.back().roles.push_back(kTypedDisplayObservationRole);
  items.back().raw = variant == ManualEpochVariant::Raw;
  append(items, {variant == ManualEpochVariant::FirstPhaseKill ? 0x40 + reg : 0x44});
  items.back().manual_interaction = ManualInteractionAnchor{
      41, variant == ManualEpochVariant::BrokenPhase ? 7 : 0,
      ManualInteractionAnchorKind::SingleStepCommand};
  append(items, {0x45});
  items.back().manual_interaction =
      ManualInteractionAnchor{41, 1, ManualInteractionAnchorKind::ContinuousResume};
  if (variant == ManualEpochVariant::DisplayedCarrierLastX)
    append(items, {0x0f, 0x46});

  if (variant == ManualEpochVariant::BothArms || variant == ManualEpochVariant::OneArmRead) {
    append(items, {0x65});
    target(items, 0x59, "manual-negative");
    append(items, {7, 0x40 + reg});
    target(items, 0x51, "manual-joined");
    items.push_back(MachineItem::label("manual-negative"));
    if (variant == ManualEpochVariant::OneArmRead)
      append(items, {0x60 + reg, 0x46});
    append(items, {2, 0x40 + reg});
    items.push_back(MachineItem::label("manual-joined"));
  } else if (variant == ManualEpochVariant::Callee) {
    target(items, 0x53, "manual-overwrite");
  } else if (variant != ManualEpochVariant::FirstPhaseKill &&
             variant != ManualEpochVariant::NoWrite) {
    if (variant == ManualEpochVariant::AliasRecall) {
      append(items, {0xd7});
      items.back().indirect_memory_targets = std::vector<int>{reg};
    }
    if (variant == ManualEpochVariant::Selector) {
      append(items, {0x80 + reg});
      items.back().indirect_flow_targets = std::vector<IrTarget>{std::string("manual-write")};
      items.push_back(MachineItem::label("manual-write"));
    }
    if (variant == ManualEpochVariant::Counter) {
      constexpr std::array<int, 4> counters{0x5d, 0x5b, 0x58, 0x5a};
      target(items, counters.at(static_cast<std::size_t>(reg)), "manual-write");
      items.push_back(MachineItem::label("manual-write"));
    }
    if (variant == ManualEpochVariant::CycleBeforeWrite ||
        variant == ManualEpochVariant::CycleWithRead) {
      items.push_back(MachineItem::label("manual-spin"));
      append(items, {0x65});
      target(items, 0x59, "manual-spin");
      if (variant == ManualEpochVariant::CycleWithRead)
        append(items, {0x60 + reg, 0x46});
    }
    if (variant == ManualEpochVariant::RepeatedPrompt) {
      append(items, {0x65});
      target(items, 0x57, "manual-prompt-setup");
    }
    append(items, {9});
    if (variant == ManualEpochVariant::DefiniteIndirectStore ||
        variant == ManualEpochVariant::PossibleIndirectStore) {
      append(items, {0xb7});
      items.back().indirect_memory_targets =
          variant == ManualEpochVariant::DefiniteIndirectStore
              ? std::vector<int>{reg} : std::vector<int>{reg, 9};
      append(items, {0x60 + reg, 0x46});
    } else {
      append(items, {0x40 + reg});
    }
  }
  if (variant == ManualEpochVariant::DisplayedCarrierLastX)
    append(items, {0x66});
  finish(items);
  if (variant == ManualEpochVariant::Callee) {
    items.push_back(MachineItem::label("manual-overwrite"));
    append(items, {9, 0x40 + reg, 0x52});
  }
  return items;
}

bool retired_input(const passes::PassResult& result) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
      [](const auto& report) { return report.name == "finite-mode-dead-input-epoch"; });
}

bool prompt_overwrite_proves(const std::vector<MachineItem>& items, int reg) {
  const auto flow = build_post_layout_control_flow(items);
  const auto proof = passes::prove_post_layout_register_deadness(raise_machine_to_ir(items), flow);
  if (!proof.proved)
    return false;
  bool reached = false;
  for (std::size_t i = 0; i < flow.execution_states.size(); ++i) {
    const auto& item = items[flow.execution_states[i].item_index];
    if (item.manual_interaction &&
        item.manual_interaction->kind == ManualInteractionAnchorKind::PromptStop) {
      reached = true;
      const std::string name = reg < 10 ? std::to_string(reg) :
          std::string(1, static_cast<char>('a' + reg - 10));
      if (!proof.before_state[i].contains(name))
        return false;
    }
  }
  return reached;
}

struct ManualEpochObservation {
  std::vector<std::string> values;
  std::string private_carrier_at_prompt;
};

ManualEpochObservation observe_manual_epoch(const std::vector<MachineItem>& items, int reg,
    const std::string& first, const std::string& second, int probe_phase, bool repeat,
    const std::vector<PreloadReport>* preloads = nullptr, bool typed_projection = false) {
  const auto resolved = resolve_machine_items(items);
  require(resolved.diagnostics.empty(), "manual epoch fixture must resolve");
  std::vector<int> code;
  for (const auto& step : resolved.steps) code.push_back(step.opcode);
  emulator::MK61 calc;
  require(calc.load_program(code).diagnostics.empty(), "manual epoch fixture must fit stock ROM");
  constexpr std::array<const char*, 15> names{
      "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "a", "b", "c", "d", "e"};
  for (std::size_t i = 0; i < names.size(); ++i)
    calc.set_register(names[i], std::to_string(i + 2U));
  if (preloads)
    for (const auto& preload : *preloads)
      calc.set_register(preload.register_name, preload.value);
  calc.press_sequence({"\u0412/\u041e", "\u0421/\u041f"});
  require(calc.run_until_stable(15000, 8).stopped, "manual epoch must reach its prompt");
  ManualEpochObservation result;
  result.private_carrier_at_prompt = calc.read_register(names[static_cast<std::size_t>(reg)]);
  const auto snapshot = [&](bool after_overwrite) {
    result.values.push_back(calc.display_text(true));
    for (const char* name : {"X", "Y", "Z", "T", "X1"})
      if (!typed_projection || after_overwrite || std::string_view(name) == "X" ||
          std::string_view(name) == "Y")
        result.values.push_back(calc.read_register(name));
    // Only this proved dead private word is outside the source-typed UI.
    for (std::size_t i = 0; i < names.size(); ++i)
      if (after_overwrite || static_cast<int>(i) != reg)
        result.values.push_back(calc.read_register(names[i]));
  };
  snapshot(false);
  if (probe_phase == 0) {
    calc.press(".");
    result.values.push_back(calc.display_text(true));
    return result;
  }
  calc.input_number(first).press("\u041f\u041f");
  snapshot(false);
  if (probe_phase == 1) {
    calc.press(".");
    result.values.push_back(calc.display_text(true));
    return result;
  }
  if (repeat) {
    calc.input_number("0").press("\u0421/\u041f");
    require(calc.run_until_stable(15000, 8).stopped, "zero input must repeat the typed prompt");
    snapshot(false);
    if (probe_phase == 3) {
      calc.press(".");
      result.values.push_back(calc.display_text(true));
      return result;
    }
    calc.input_number("4.5").press("\u041f\u041f");
    snapshot(false);
    if (probe_phase == 4) {
      calc.press(".");
      result.values.push_back(calc.display_text(true));
      return result;
    }
  }
  calc.input_number(second).press("\u0421/\u041f");
  require(calc.run_until_stable(15000, 8).stopped, "manual epoch must finish after SP input");
  snapshot(true);
  calc.press(".");
  result.values.push_back(calc.display_text(true));
  return result;
}

void manual_epoch_lifetime_contracts() {
  for (const int reg : {2, 8}) {
    for (const auto variant : {ManualEpochVariant::Direct, ManualEpochVariant::BothArms,
                              ManualEpochVariant::Callee, ManualEpochVariant::FirstPhaseKill,
                              ManualEpochVariant::DefiniteIndirectStore,
                              ManualEpochVariant::CycleBeforeWrite, ManualEpochVariant::RepeatedPrompt})
      require(prompt_overwrite_proves(manual_epoch_fixture(variant, reg), reg),
              "all-path definite overwrite must cross a validated manual protocol: R" +
                  std::to_string(reg) + " variant=" + std::to_string(static_cast<int>(variant)));

    for (const auto variant : {ManualEpochVariant::OneArmRead, ManualEpochVariant::AliasRecall,
                              ManualEpochVariant::PossibleIndirectStore, ManualEpochVariant::Selector,
                              ManualEpochVariant::NoWrite, ManualEpochVariant::CycleWithRead,
                              ManualEpochVariant::Untyped, ManualEpochVariant::Raw,
                              ManualEpochVariant::BrokenPhase}) {
      const auto source = manual_epoch_fixture(variant, reg);
      require(!prompt_overwrite_proves(source, reg),
              "unsafe/unknown lifetime must reject before a typed prompt: " +
                  std::to_string(static_cast<int>(variant)));
      if (variant != ManualEpochVariant::BrokenPhase) {
        const auto results = candidates(source);
        require(std::none_of(results.begin(), results.end(), retired_input),
                "carrier optimization must not bypass a negative lifetime contract");
      }
    }
    const auto displayed_source = manual_epoch_fixture(ManualEpochVariant::DisplayedCarrier, reg);
    const auto displayed = candidates(displayed_source);
    for (const auto& proposal : displayed) {
      if (!retired_input(proposal)) continue;
      const auto decoded = lower_ir_to_machine(proposal.ops);
      require(cells(decoded) < cells(displayed_source), "a visible decoder must pay its code cost");
      for (const int phase : {0, 1, 2})
        require(observe_manual_epoch(displayed_source, reg, "3.25", "-2", phase, false,
                                      nullptr, true).values ==
                    observe_manual_epoch(decoded, reg, "3.25", "-2", phase, false,
                                         nullptr, true).values,
                "a displayed carrier must be decoded before observing X/Y");
    }
  }
  require(!prompt_overwrite_proves(manual_epoch_fixture(ManualEpochVariant::Counter, 2), 2),
          "FL is a read before its destructive counter update");
  const auto source = manual_epoch_fixture(ManualEpochVariant::Direct);
  const auto exhausted = passes::prove_post_layout_register_deadness(
      raise_machine_to_ir(source), build_post_layout_control_flow(source), 1);
  require(exhausted.exhausted && !exhausted.proved && exhausted.before_state.empty(),
          "budget exhaustion must export no partial death facts");
}

void manual_epoch_compiler_rom_and_sizes() {
  for (const int reg : {2, 8})
    for (const auto variant : {ManualEpochVariant::Direct, ManualEpochVariant::BothArms,
                              ManualEpochVariant::Callee, ManualEpochVariant::FirstPhaseKill,
                              ManualEpochVariant::RepeatedPrompt}) {
      const auto source = manual_epoch_fixture(variant, reg);
      const auto results = candidates(source);
      const auto found = std::find_if(results.begin(), results.end(), retired_input);
      require(found != results.end(), "dead private epoch must close without recovery code: " +
          std::to_string(static_cast<int>(variant)));
      const auto after = lower_ir_to_machine(found->ops);
      require(cells(after) == cells(source) - 7,
              "manual epoch must retain the full seven-cell representation saving");
      if (variant == ManualEpochVariant::Direct)
        require(cells(source) == 42 && cells(after) == 35, "manual epoch baseline: 42 -> 35");
      require(found->preloads.empty(), "dead epoch retirement needs no extra register or preload");
      const auto old_flow = build_post_layout_control_flow(source);
      const auto new_flow = build_post_layout_control_flow(after);
      require(new_flow.proved &&
                  old_flow.maximum_observed_return_depth == new_flow.maximum_observed_return_depth,
              "manual phases and exact call/return contexts must survive final layout");
      const bool repeat = variant == ManualEpochVariant::RepeatedPrompt;
      for (const char* second : {"-2", "1.5"})
        for (const int probe : {0, 1, 2, 3, 4}) {
          if (!repeat && probe > 2) continue;
          const auto old_run = observe_manual_epoch(source, reg, "3.25", second, probe, repeat);
          const auto new_run = observe_manual_epoch(after, reg, "3.25", second, probe, repeat);
          require(old_run.private_carrier_at_prompt != new_run.private_carrier_at_prompt,
                  "fixture must exercise an actually encoded private word at the prompt");
          require(old_run.values == new_run.values,
                  "PP/SP must preserve every observed register, stack, X1 and entry shadow");
        }
    }
}

void typed_input_seed_preload_contracts() {
  const auto fixture_with_signs = [](ManualEpochVariant variant) {
    auto source = manual_epoch_fixture(variant);
    std::vector<MachineItem> prefix;
    append(prefix, {0x45, 0x6b});
    target(prefix, 0x59, "negative-seed");
    append(prefix, {1, 0x48});
    target(prefix, 0x51, "seed-products");
    prefix.push_back(MachineItem::label("negative-seed"));
    append(prefix, {1, 0x0b, 0x48});
    prefix.push_back(MachineItem::label("seed-products"));
    prefix.insert(prefix.end(), source.begin() + 3, source.end());
    return prefix;
  };
  const std::vector<PreloadReport> complete_preloads;
  const auto source = fixture_with_signs(ManualEpochVariant::Direct);
  const auto results = candidates(source, &complete_preloads);
  const auto found = std::find_if(results.begin(), results.end(), [](const auto& result) {
    return retired_input(result) && result.preloads.size() == 1U;
  });
  require(found != results.end(),
          "a validated input protocol must permit an otherwise unused coefficient seed");
  const auto after = lower_ir_to_machine(found->ops);
  require(cells(source) == 50 && cells(after) == 41,
          "typed input, coefficient pooling and epoch retirement must compose: 50 -> 41");
  require(build_post_layout_control_flow(after).proved &&
              prove_post_layout_input_boundaries(after, build_post_layout_control_flow(after)).proved,
          "seed pooling must retain the exact final PP/SP protocol");
  for (const char* sign : {"-7", "13"}) {
    auto setup = found->preloads;
    setup.push_back({.register_name = "b", .value = sign});
    for (const int phase : {0, 1, 2})
      require(observe_manual_epoch(source, 8, "3.25", "-2", phase, false, &setup).values ==
                  observe_manual_epoch(after, 8, "3.25", "-2", phase, false, &setup).values,
              "pooled signed seeds must preserve UI, registers, stack, X1 and entry shadow");
  }
  const auto without_environment = candidates(source);
  require(std::none_of(without_environment.begin(), without_environment.end(), [](const auto& result) {
    return !result.preloads.empty();
  }), "an incomplete setup environment must not authorize a new seed register");
  for (const auto variant : {ManualEpochVariant::Raw, ManualEpochVariant::BrokenPhase,
                            ManualEpochVariant::DisplayedCarrierLastX}) {
    const auto rejected = candidates(fixture_with_signs(variant), &complete_preloads);
    require(std::none_of(rejected.begin(), rejected.end(), [](const auto& result) {
      return !result.preloads.empty();
    }), "raw/broken input or a subsequent last-X read must reject pooled encoding");
  }
  // A decoded display is observable; its overwritten hidden last-X is not.
  const auto displayed_source = fixture_with_signs(ManualEpochVariant::DisplayedCarrier);
  const auto displayed_proposals = candidates(displayed_source, &complete_preloads);
  const auto decoded = std::find_if(displayed_proposals.begin(), displayed_proposals.end(),
      [](const auto& proposal) { return retired_input(proposal) && proposal.preloads.size() == 1U; });
  require(decoded != displayed_proposals.end(), "a visible carrier permits a proved decoder");
  const auto decoded_items = lower_ir_to_machine(decoded->ops);
  require(cells(displayed_source) == 51 && cells(decoded_items) == 43,
          "decoded typed-display baseline must shrink 51 to 43, including the decoder");
  auto observed_counterexample = decoded_items;
  const auto resumed = std::find_if(observed_counterexample.begin(), observed_counterexample.end(),
      [](const auto& item) { return item.manual_interaction && item.manual_interaction->kind ==
          ManualInteractionAnchorKind::ContinuousResume; });
  require(resumed != observed_counterexample.end(), "decoded fixture keeps its resume phase");
  observed_counterexample.insert(resumed + 1,
      {MachineItem::op(0x0f, "last-X read"), MachineItem::op(0x46, "remember last-X")});
  const auto terminal = std::find_if(observed_counterexample.begin(), observed_counterexample.end(),
      [](const auto& item) { return item.stop_disposition == StopDisposition::Terminal; });
  require(terminal != observed_counterexample.end(), "decoded fixture keeps its final display");
  observed_counterexample.insert(terminal, MachineItem::op(0x66, "observe remembered last-X"));
  for (const char* sign : {"-7", "13"}) {
    auto setup = decoded->preloads;
    setup.push_back({.register_name = "b", .value = sign});
    for (const int phase : {0, 1, 2})
      require(observe_manual_epoch(displayed_source, 8, "3.25", "-2", phase, false, &setup, true).values ==
                  observe_manual_epoch(decoded_items, 8, "3.25", "-2", phase, false, &setup, true).values,
              "decoded X/Y and every subsequent observation must match ROM");
    require(observe_manual_epoch(fixture_with_signs(ManualEpochVariant::DisplayedCarrierLastX),
                8, "3.25", "-2", 2, false, &setup, true).values !=
                observe_manual_epoch(observed_counterexample, 8, "3.25", "-2", 2, false,
                                     &setup, true).values,
            "ROM must expose a live last-X counterexample instead of erasing its observation");
  }
  // Leave only R0 unreserved, then make the PP command write it. The input
  // certificate is not permission to borrow a register used by that protocol.
  auto occupied = source;
  for (auto& item : occupied)
    if (item.manual_interaction && item.manual_interaction->kind ==
            ManualInteractionAnchorKind::SingleStepCommand) {
      item.opcode = 0x40;
      item.mnemonic = "X->P 0";
    }
  std::vector<PreloadReport> reserved;
  for (const char reg : std::string("123456789abcde"))
    reserved.push_back({.register_name = std::string(1, reg), .value = "3"});
  const auto no_spare = candidates(occupied, &reserved);
  require(std::none_of(no_spare.begin(), no_spare.end(), [](const auto& result) {
    return !result.preloads.empty();
  }), "manual stores and existing setup owners must exclude seed allocation");
}

bool literal_recovered(const passes::PassResult& result) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
      [](const auto& report) { return report.name == "finite-mode-boundary-rematerialization"; });
}


bool nonnegative_cut(const passes::PassResult& result) {
  return std::any_of(result.optimizations.begin(), result.optimizations.end(),
      [](const auto& report) { return report.name == "nonnegative-max-coefficient-state-carrier"; });
}

void nonnegative_max_cut_contracts() {
  for (const int reg : {2, 8}) {
    auto source = fixture(Variant::Unknown, reg);
    source.insert(source.begin() + 2, MachineItem::op(0x0b, "negative initial mode"));
    const auto graph = build_post_layout_control_flow(source);
    const auto entry = analyze_post_layout_automatic_entry_lift(source, graph, 100000);
    require(entry.has_value(), "sign-cut entry contexts prove");
    const auto at = boundary_item(source);
    const auto facts = prove_post_layout_numeric_ranges(source, graph, *entry, {at});
    require(!facts.exhausted && !facts.x_before.contains(at) &&
                facts.nonnegative_words_before.contains(at),
            "an unbounded square gets only a sign-byte fact, not an ordinary interval");
    const auto limited = prove_post_layout_numeric_ranges(source, graph, *entry, {at}, nullptr, 1);
    require(limited.exhausted && limited.nonnegative_words_before.empty() &&
                limited.nonnegative_words_before_state.empty(), "partial sign facts never escape exhaustion");
    const auto results = candidates(source, nullptr, true);
    const auto found = std::find_if(results.begin(), results.end(), nonnegative_cut);
    require(found != results.end(), "negative finite modes must be absorbed by a nonnegative square");
    const auto after = lower_ir_to_machine(found->ops);
    require(cells(after) == cells(source) - 7, "a row-qualified sign cut retains all seven saved cells");
    require(build_post_layout_control_flow(after).proved, "sign-cut final return contexts prove");
    for (const char* input : {"-7", "0", "0.125", "13", "9999"})
      require(observe(source, input) == observe(after, input),
              "zero, fractional and large scores preserve registers, full stack, last-X and decimal shadow");
    auto zero = fixture(Variant::Zero, reg);
    zero.insert(zero.begin() + 2, MachineItem::op(0x0b, "negative initial mode"));
    const auto zero_results = candidates(zero, nullptr, true);
    const auto zero_cut = std::find_if(zero_results.begin(), zero_results.end(), nonnegative_cut);
    require(zero_cut != zero_results.end(), "zero also absorbs a strictly negative finite row");
    require(observe(zero, "13") == observe(lower_ir_to_machine(zero_cut->ops), "13"),
            "the zero case retains complete ROM observations");
  }
  for (const auto variant : {Variant::Unknown, Variant::Negative,
                             Variant::LastX, Variant::LiveZ, Variant::MixedProduct}) {
    auto source = fixture(variant);
    if (variant != Variant::Unknown)
      source.insert(source.begin() + 2, MachineItem::op(0x0b, "negative initial mode"));
    const auto results = candidates(source, nullptr, true);
    require(std::none_of(results.begin(), results.end(), nonnegative_cut),
            "unknown/negative operands, positive modes and observable state forbid sign-cut admission");
  }
}

// A small executable core followed by unreachable analysis-space cells. This
// separates formal hardware entries from the compiler's parallel logical tail;
// ROM loads below include only its proved reachable official window.
std::vector<MachineItem> formal_epoch_fixture(bool product_frame = false) {
  auto core = fixture(Variant::Unknown, 8);
  core.insert(core.begin() + 2, MachineItem::op(0x0b, "negative initial mode"));
  std::vector<MachineItem> body;
  std::string entry;
  if (product_frame) {
    entry = "formal-product";
    auto begin = std::find_if(core.begin(), core.end(), [](const auto& item) {
      return item.kind == MachineItemKind::Label && item.name == "products";
    });
    require(begin != core.end(), "formal fixture has its product region");
    const auto first = static_cast<std::size_t>(begin - core.begin()) + 1U;
    body.assign(core.begin() + static_cast<std::ptrdiff_t>(first),
                core.begin() + static_cast<std::ptrdiff_t>(first + 7U));
    body.push_back(MachineItem::op(0x52, "formal product return"));
    core.erase(core.begin() + static_cast<std::ptrdiff_t>(first),
               core.begin() + static_cast<std::ptrdiff_t>(first + 7U));
    core.insert(core.begin() + static_cast<std::ptrdiff_t>(first),
        {MachineItem::op(0x53, "formal product call"), MachineItem::address(entry)});
  } else {
    entry = "square";
    auto begin = std::find_if(core.begin(), core.end(), [](const auto& item) {
      return item.kind == MachineItemKind::Label && item.name == "square";
    });
    require(begin != core.end(), "formal fixture has its square region");
    body.assign(begin + 1, core.end());
    core.erase(begin, core.end());
  }
  std::vector<MachineItem> source;
  target(source, 0x51, "formal-main");
  source.push_back(MachineItem::label(entry));
  source.insert(source.end(), body.begin(), body.end());
  source.push_back(MachineItem::label("formal-main"));
  source.insert(source.end(), core.begin(), core.end());
  for (auto& item : source)
    if (item.kind == MachineItemKind::Address &&
        std::get_if<std::string>(&item.target) && std::get<std::string>(item.target) == entry)
      item.formal_opcode = 0x02;
  source.push_back(MachineItem::label("layout-alpha"));
  append(source, {0x52});
  source.push_back(MachineItem::label("layout-beta"));
  append(source, {0x54, 0x52});
  while (cells(source) < 130) append(source, {0x54});
  return source;
}

std::vector<std::string> observe_official_reachable_window(
    const std::vector<MachineItem>& items, const std::string& input) {
  PostLayoutControlFlowOptions control; control.empty_return_target = 1;
  const auto flow = build_post_layout_control_flow(items, control);
  require(flow.proved && std::all_of(flow.execution_states.begin(), flow.execution_states.end(),
      [](const auto& state) { return state.address >= 0 && state.address <= 104; }),
      "the truncated ROM fixture must have no reachable logical tail");
  const auto program = resolve_machine_items(items);
  require(program.diagnostics.empty(), "formal epoch fixture resolves");
  std::vector<int> bytes;
  for (const auto& step : program.steps) if (bytes.size() < 105U) bytes.push_back(step.opcode);
  emulator::MK61 calc;
  require(calc.load_program(bytes).diagnostics.empty(), "proved official window fits stock ROM");
  for (int reg = 0; reg < 15; ++reg)
    calc.set_register(std::string(1, "0123456789abcde"[reg]), std::to_string(reg + 2));
  calc.set_register("b", input);
  calc.press_sequence({"В/О", "С/П"});
  require(calc.run_until_stable(15000, 8).stopped, "formal epoch fixture stops");
  std::vector<std::string> values{calc.display_text(true)};
  for (const char* reg : {"X", "Y", "Z", "T", "X1"}) values.push_back(calc.read_register(reg));
  for (int reg = 0; reg < 15; ++reg)
    values.push_back(calc.read_register(std::string(1, "0123456789abcde"[reg])));
  calc.press("."); values.push_back(calc.display_text(true));
  return values;
}

std::vector<MachineItem> underflow_return_fixture() {
  std::vector<MachineItem> source;
  append(source,{0x52});source.push_back(MachineItem::label("underflow-prompt"));
  append(source,{0x62,0x63,0x50});
  source.back().stop_disposition=StopDisposition::Resumable;
  source.back().roles.push_back(kTypedDisplayObservationRole);
  source.back().manual_interaction=ManualInteractionAnchor{71,-1,ManualInteractionAnchorKind::PromptStop};
  append(source,{0x46});source.back().manual_interaction=ManualInteractionAnchor{71,0,ManualInteractionAnchorKind::SingleStepCommand};
  append(source,{0x42});source.back().manual_interaction=ManualInteractionAnchor{71,1,ManualInteractionAnchorKind::ContinuousResume};
  append(source,{0x66,0x6b,0x11});target(source,0x57,"underflow-retry");
  append(source,{7,0x50});source.back().stop_disposition=StopDisposition::Terminal;
  source.back().roles.push_back(kTypedDisplayObservationRole);
  while(cells(source)<97)append(source,{0x54});
  source.push_back(MachineItem::label("underflow-retry"));
  append(source,{0x43,0xd3});source.back().indirect_memory_targets=std::vector<int>{3};
  append(source,{0x52,0x54,0x52});
  require(cells(source)==102,"conditional underflow source baseline");return source;
}
std::vector<std::string> play_underflow_return(const LayoutSearchArtifact& artifact,
                                              const std::string& x) {
  const auto program=resolve_machine_items(artifact.items);
  require(program.diagnostics.empty(),"conditional underflow fixture resolves");
  std::vector<int> bytes;for(const auto& step:program.steps)bytes.push_back(step.opcode);
  emulator::MK61 calc;require(calc.load_program(bytes).diagnostics.empty(),"conditional underflow fixture fits stock ROM");
  for(const auto& word:artifact.preloads)calc.set_register(word.register_name,word.value);
  calc.press_sequence({"В/О","С/П"});require(calc.run_until_stable(5000,8).stopped,"initial typed prompt");
  calc.input_number(x,true);calc.press("ПП");require(calc.run_until_stable(5000,8).stopped,"single-step input");
  calc.input_number("2",true);calc.press("С/П");require(calc.run_until_stable(5000,8).stopped,"conditional return reaches its typed observation");
  std::vector<std::string> values{calc.display_text(true)};
  for(const char* reg:{"X","Y","X1","2","6"})values.push_back(calc.read_register(reg));
  if(x=="0")values.push_back(calc.read_register("3"));
  calc.press(".");values.push_back(calc.display_text(true));
  return values;
}
void underflow_conditional_return_contracts() {
  const auto source=underflow_return_fixture();
  LayoutSearchArtifact before{.items=source,.preloads={{.register_name="2",.value="0"},
      {.register_name="3",.value="0"},{.register_name="b",.value="0"}}};
  CompileOptions options;options.analysis=true;
  const auto results=zero_underflow_conditional_return_layout_transactions(before,options);
  require(!results.empty(),"conditional branch, materialization and absolute return placement compose");
  const auto& after=results.front().node;
  require(cells(after.items)==100,"conditional underflow final baseline: 102 -> 100");
  PostLayoutControlFlowOptions control;control.empty_return_target=1;
  const auto graph=build_post_layout_control_flow(after.items,control);
  require(graph.proved && graph.maximum_observed_return_depth==0,"final empty-return contexts prove");
  bool found=false;
  for(const auto& [at,targets]:graph.indirect_flow_targets)
    if(after.items[at].opcode==0x73){found=true;require(targets.size()==1U && targets.front().address==99,
        "zero underflow must address the actual final return at physical 99");}
  require(found,"one-cell conditional underflow command is emitted");
  for(const char* x:{"0","-7","13"})require(play_underflow_return(before,x)==play_underflow_return(after,x),
      "typed X:Y, retry sentinel, last-X, future inputs and decimal shadow agree in ROM");
  auto live=before;
  int pc=0;for(auto& item:live.items)if(item.kind!=MachineItemKind::Label){if(pc==11)item=MachineItem::op(0x63,"observe old R3");++pc;}
  require(zero_underflow_conditional_return_layout_transactions(live,options).empty(),
      "an observed old R3 on the normal branch forbids the hoisted store");
  auto shadow=before;pc=0;
  for(auto& item:shadow.items)if(item.kind!=MachineItemKind::Label){if(pc==11)item=MachineItem::op(0x0a,"observe entry shadow");++pc;}
  require(zero_underflow_conditional_return_layout_transactions(shadow,options).empty(),
      "both branch continuations must prove the hidden conditional effects unobserved");
  auto opaque=before;
  for(auto& item:opaque.items)if(item.manual_interaction && item.manual_interaction->kind==ManualInteractionAnchorKind::PromptStop)item.roles.clear();
  require(zero_underflow_conditional_return_layout_transactions(opaque,options).empty(),
      "opaque stops cannot hide changed stack values");
}

void contextual_formal_frame_contracts() {
  const auto make=[](bool copy_before_frame){
    std::vector<MachineItem> v;append(v,{0x52,0x6b});target(v,0x53,"formal-copy-helper");
    v.back().formal_opcode=0xf1;
    const auto copy=[&]{append(v,{0x61,0x42,0x62,0x44,0x0d,0x42});finish(v);};
    if(copy_before_frame)copy();else target(v,0x51,"formal-copy-main");
    while(cells(v)<39)append(v,{0x54});
    v.push_back(MachineItem::label("formal-copy-helper"));append(v,{0x22});
    while(cells(v)<48)append(v,{0x54});append(v,{0x52,0x54});
    if(!copy_before_frame){v.push_back(MachineItem::label("formal-copy-main"));copy();}
    while(cells(v)<130)append(v,{0x54});return v;
  };
  const auto source=make(false);const auto ops=raise_machine_to_ir(source);
  const auto origins=[&](const auto& items){std::map<std::string,int> out;int pc=0;
    for(const auto& item:items)if(item.kind==MachineItemKind::Label)out.emplace(item.name,pc);else ++pc;
    return out;};
  const auto labels=origins(source);PostLayoutControlFlowOptions control;control.empty_return_target=1;
  const std::vector<PreloadReport> words;CompileOptions options;options.defer_return_suffix_until_callee_hole=true;
  passes::ContextualCopyTransportOptions limits{.maximum_candidates=8,.control=&control,
      .encoded_target_origins=&labels,.runtime_preloads=&words};
  require(passes::contextual_copy_transport_candidates(ops,{options},limits).empty(),
      "ordinary contextual clients still reject a formal entry without opt-in");
  limits.preserve_formal_execution_frames=true;
  const auto candidates=passes::contextual_copy_transport_candidates(ops,{options},limits);
  const auto smaller=std::find_if(candidates.begin(),candidates.end(),[&](const auto& p){
    return cells(lower_ir_to_machine(p.transformation.ops))<cells(source);});
  require(smaller!=candidates.end(),"a disjoint copy may shrink under exact formal return-context transport");
  const auto after=lower_ir_to_machine(smaller->transformation.ops);
  require(cells(source)==130 && cells(after)==129,"disjoint formal copy baseline: 130 -> 129");
  for(const char* input:{"-7","0","0.125","13"})
    require(observe_official_reachable_window(source,input)==observe_official_reachable_window(after,input),
        "the real F1 window, wraparound V/O, full stack/registers and decimal shadow agree in ROM");
  const auto joint=search_joint_representation_constraints({.items=source},options,{},
      {.maximum_expansions=2,.maximum_candidates=8,.maximum_depth=2,.maximum_growth_cells=4});
  require(joint.incumbent && cells(joint.incumbent->items)<=129,
      "the independent production frontier must retain the formal copy saving");
  const auto again=search_joint_representation_constraints({.items=source},options,{},
      {.maximum_expansions=2,.maximum_candidates=8,.maximum_depth=2,.maximum_growth_cells=4});
  require(again.incumbent && same_layout_search_artifact(*joint.incumbent,*again.incumbent),
      "independent formal composition is deterministic");
  const auto before_frame=make(true);const auto before_labels=origins(before_frame);
  limits.encoded_target_origins=&before_labels;
  const auto blocked=passes::contextual_copy_transport_candidates(raise_machine_to_ir(before_frame),{options},limits);
  require(std::none_of(blocked.begin(),blocked.end(),[&](const auto& p){
      return cells(lower_ir_to_machine(p.transformation.ops))<cells(before_frame);}),
      "erasing a prefix cannot silently move the fixed hardware F1 window");
  limits.encoded_target_origins=nullptr;
  require(passes::contextual_copy_transport_candidates(ops,{options},limits).empty(),
      "formal-context opt-in requires a complete encoded-origin environment");
}

void preloaded_control_observer_contracts() {
  std::vector<MachineItem> source;source.push_back(MachineItem::label("control-return-zero"));
  append(source,{0x52,0x6b,0x6b,0x6b,0x6b,0x10,0x45,0x6c,0x0b,0x4c});
  for(int i=0;i<3;++i)append(source,{0x6b,0x6c,1,0,0x13,0x12,0x4a});
  append(source,{0xac});source.back().indirect_flow_targets=std::vector<IrTarget>{"control-return-zero"};
  finish(source);
  const std::vector<PreloadReport> words{{.register_name="c",.value="0.1"},
      {.register_name="b",.value="10"}};
  const std::map<std::string,int> origins{{"control-return-zero",0}};
  CompileOptions options;options.defer_return_suffix_until_callee_hole=true;
  const auto discover=[&](const auto& items){return passes::deferred_finite_mode_representation_candidates(
      raise_machine_to_ir(items),{options},{.maximum_growth_cells=4,.maximum_candidates=32,
          .runtime_preloads=&words,.preserve_compiler_selector_charges=true,
          .assumed_target_addresses=&origins,.encode_preloaded_state=true,.precise_entry_facts=true});};
  const auto proposals=discover(source);
  require(!proposals.empty(),"a normalized finite carrier may preserve existing control observations");
  const auto& proposal=proposals.front();const auto after=lower_ir_to_machine(proposal.transformation.ops);
  require(cells(source)==39 && cells(after)==33,"combined arithmetic/control baseline: 39 -> 33");
  require(proposal.required_target_addresses.at("control-return-zero")==0,
      "the unchanged runtime entry is still an explicit final-layout equation");
  auto delivered=words;
  for(const auto& replacement:proposal.preload_replacements)
    for(auto& word:delivered)if(word.register_name==replacement.before.register_name)word=replacement.after;
  require(delivered.front().value=="0.01","the finite table actually changes the arithmetic representation");
  for(const char* input:{"-7","0","13"}){
    auto old=observe(source,input,&words),now=observe(after,input,&delivered);
    emulator::MK61 expected;expected.set_register("c","-1E-1");
    require(old[7U+12U]==expected.read_register("c"),"the reference orbit is canonical after its update");
    expected.set_register("c","-1E-2");
    require(now[7U+12U]==expected.read_register("c"),"the encoded private word is exactly the certified orbit");
    // C is private encoded storage, not a physical-register equality claim.
    // Its later source recall is decoded in finish(): Z/T, every other
    // register, the displayed value, X1 and decimal shadow must still agree.
    old.erase(old.begin()+19);now.erase(now.begin()+19);
    require(old==now,"all future source reads and remaining full ROM observations agree");
  }
  auto memory_observed=source;
  const auto call_at=std::find_if(memory_observed.begin(),memory_observed.end(),[](const auto& item){return item.opcode==0xac;});
  auto read=MachineItem::op(0xdc,"independent memory-index observation");read.indirect_memory_targets=std::vector<int>{0};
  memory_observed.insert(call_at,read);
  require(discover(memory_observed).empty(),"a joint control flag cannot authorize an uncertified memory selector");
  auto changed_target=source;
  for(auto& item:changed_target)if(item.kind==MachineItemKind::Op && item.opcode==0x13)item.opcode=0x12;
  require(discover(changed_target).empty(),"an arithmetic codebook that changes a flow target is rejected");
  auto before_normalization=source;
  auto call=std::find_if(before_normalization.begin(),before_normalization.end(),[](const auto& item){return item.opcode==0xac;});
  const auto early=*call;before_normalization.erase(call);
  before_normalization.insert(before_normalization.begin()+2,early);
  require(discover(before_normalization).empty(),"an initial decimal spelling is not a normalized memory word");
  auto setup_observed=source;setup_observed.erase(setup_observed.begin()+2,setup_observed.begin()+7);
  require(discover(setup_observed).empty(),"changed setup X cannot be hidden by a control certificate");
  require(normalized_finite_ordinary_word("-0.0012300")==std::optional<std::string>{"-1.2300000e-3"} &&
      !normalized_finite_ordinary_word("0") && !normalized_finite_ordinary_word("123456789") &&
      !normalized_finite_ordinary_word("1E100"),"normalization is exact, bounded and never a rounding assumption");
}

void guarded_reference_epoch_contracts() {
  const auto make_fixture=[](bool live_old_word) {
    const auto prefix=underflow_return_fixture();
    std::vector<MachineItem> items(prefix.begin(),prefix.begin()+7);
    append(items,{0x69,1,0x38,0x49,0x11});
    target(items,0x57,"guarded-retry");
    append(items,{0x32});items.back().roles.push_back(std::string(kUnitProjectionDemandRole));
    if(live_old_word)append(items,{0x0b});
    append(items,{0x48,2});if(live_old_word)append(items,{0x0b});
    append(items,{0x68,0x36,0x48,0x11});
    target(items,0x5e,"guarded-keep");
    append(items,{9,0x43});
    items.push_back(MachineItem::label("guarded-keep"));append(items,{0x68});
    target(items,0x5c,"guarded-old-read");
    append(items,{0,0x50});items.back().stop_disposition=StopDisposition::Terminal;
    items.back().roles.push_back(kTypedDisplayObservationRole);
    // The successful path returns to the typed prompt; the strict OR
    // progress certificate is an invariant of this actual game loop.
    items.push_back(MachineItem::label("guarded-old-read"));append(items,{0x63,0x52});
    while(cells(items)<97)append(items,{0x54});
    items.push_back(MachineItem::label("guarded-retry"));append(items,{0x43,0xd3});
    items.back().indirect_memory_targets=std::vector<int>{3};append(items,{0x52,0x54,0x52});
    return items;
  };
  LayoutSearchArtifact before{.items=make_fixture(false),.preloads={
      {.register_name="2",.value="0",.setup_source_line=11},
      {.register_name="3",.value="0",.setup_source_line=12},
      {.register_name="9",.value="0",.setup_source_line=13}}};
  CompileOptions options;options.analysis=true;
  const auto results=zero_underflow_conditional_return_layout_transactions(before,options);
  require(!results.empty(),"source-owned entry facts and pre-divergence sign proofs compose");
  require(cells(results.front().node.items)==100,"guarded materialization baseline: 102 -> 100");
  for(const char* input:{"0","-7","13"})
    require(play_underflow_return(before,input)==play_underflow_return(results.front().node,input),
        "guarded entry transport preserves typed display, last-X and decimal shadow in ROM");
  auto live=before;live.items=make_fixture(true);
  require(zero_underflow_conditional_return_layout_transactions(live,options).empty(),
      "a retained positive guard must not borrow a later global fact to hide a real old-word read");
  auto ungrounded=before;ungrounded.preloads.pop_back();
  require(zero_underflow_conditional_return_layout_transactions(ungrounded,options).empty(),
      "an ungrounded progress carrier cannot supply a sign certificate");
}

void permuted_pooled_materialization_contracts() {
  std::vector<MachineItem> source;
  append(source, {0x68, 0x42, 4, 0x43, 0x6b, 0xb7});
  source.back().indirect_memory_targets=std::vector<int>{4};
  append(source, {0x0d,0x6c,0x48,0x63,2,0x10,0x40});
  finish(source); source.back().roles.push_back(kTypedDisplayObservationRole);
  const std::vector<PreloadReport> words{{.register_name="7",.value="4"},
      {.register_name="8",.value="5"},{.register_name="c",.value="-99999999"}};
  PostLayoutControlFlowOptions control;
  const auto result=passes::permuted_zero_underflow_constant(raise_machine_to_ir(source),words,control);
  require(result.applied==1 && !result.preloads.empty() && result.preloads.front().register_name=="3",
      "a direct-only permutation delivers the old initialized word in its new home");
  const auto after=lower_ir_to_machine(result.ops);
  require(cells(after)==cells(source), "home permutation plus D3 is a neutral enabling edge");
  auto delivered=words;delivered.insert(delivered.end(),result.preloads.begin(),result.preloads.end());
  for(const char* input:{"-7","0","13"}) {
    auto old=observe(source,input,&words);auto now=observe(after,input,&delivered);
    // observe emits display, decimal shadow, five stack values, then R0..Re.
    std::swap(now[7U+3U],now[7U+8U]);
    require(old==now,"a physical-home bijection preserves logical registers, full stack, X1 and entry shadow in ROM");
  }
  auto public_bank=source;public_bank.back().roles.clear();
  require(passes::permuted_zero_underflow_constant(raise_machine_to_ir(public_bank),words,control).applied==0,
      "untyped/public register-bank observations forbid home permutation");
  auto alias=source;alias[5].indirect_memory_targets=std::vector<int>{3};
  require(passes::permuted_zero_underflow_constant(raise_machine_to_ir(alias),words,control).applied==0,
      "indirect memory aliases do not follow a direct-only home permutation");
  auto reserved=words;reserved.push_back({.register_name="3",.value="0"});
  require(passes::permuted_zero_underflow_constant(raise_machine_to_ir(source),reserved,control).applied==0,
      "a reserved initializer cannot be silently taken over");

  auto runtime_words = words;
  runtime_words[1] = {.register_name="8", .value="stack.X", .setup_target_name="mode",
                      .setup_input_values={2,7}};
  runtime_words.push_back({.register_name="3", .value="2 * mode", .setup_target_name="twice",
                           .setup_expression=true, .setup_expression_text="2 * mode"});
  const auto moved = passes::permuted_zero_underflow_constant(
      raise_machine_to_ir(source), runtime_words, control, 400000U, true);
  require(moved.applied == 1 && moved.preloads.empty() && moved.transposed_preloads &&
          moved.transposed_preloads->size() == runtime_words.size(),
          "a source-owned transposition moves both initializers rather than cloning either word");
  const auto& delivered_words = *moved.transposed_preloads;
  require(delivered_words[1].register_name == "3" && delivered_words[1].transposed_setup_home == "8" &&
          delivered_words[1].setup_input_values == std::vector<int>{2,7} &&
          delivered_words.back().register_name == "8" && delivered_words.back().transposed_setup_home == "3" &&
          delivered_words.back().setup_expression_text == "2 * mode",
          "both source owners, checked domains and dependencies follow the bijection");
  const auto run = [&](const std::vector<MachineItem>& main, const std::vector<PreloadReport>& environment,
                       const std::string& home, const std::string& other, int choice) {
    emulator::MK61 calc;
    const auto installer = emit::lowering::compile_setup_program_with_preloads(
        {}, {{"mode", home}, {"twice", other}}, environment, {});
    const auto load = [&](const std::vector<ResolvedStep>& steps) {
      std::vector<int> code;
      for (const auto& step : steps) code.push_back(step.opcode);
      require(calc.load_program(code).diagnostics.empty(), "both ROM fixture programs must fit");
    };
    load(installer.steps);
    calc.press_sequence({std::to_string(choice), "В/О", "С/П"});
    require(calc.run_until_stable(12000, 8).stopped, "transposed installer must stop");
    std::vector<std::string> observed{calc.read_register(home), calc.read_register(other)};
    require(observed[0] != observed[1], "two distinct words are live at setup handoff");
    for (const char* reg : {"X","Y","Z","T","X1"}) observed.push_back(calc.read_register(reg));
    load(resolve_machine_items(main).steps);
    calc.press_sequence({"В/О","С/П"});
    require(calc.run_until_stable(12000, 8).stopped, "transposed main must stop");
    for (const auto& reg : std::vector<std::string>{"X","Y","Z","T","X1","0","2",home,other})
      observed.push_back(calc.read_register(reg));
    return observed;
  };
  for (int choice : {2,7})
    require(run(source,runtime_words,"8","3",choice) ==
                run(lower_ir_to_machine(moved.ops),delivered_words,"3","8",choice),
            "original and transposed installers and mains must agree for each actual ROM input");
  require(!passes::permuted_zero_underflow_constant(
              raise_machine_to_ir(alias), runtime_words, control, 400000U, true).transposed_preloads,
          "source ownership does not excuse indirect aliases of either moved physical word");
}

void pooled_materialization_contracts() {
  for (const int destination : {3, 8}) {
    std::vector<MachineItem> source;
    append(source, {0x6b, 0xb7}); source.back().indirect_memory_targets = std::vector<int>{4};
    append(source, {0x0d, 0x6c, 0x40 + destination});
    if (destination != 3) append(source, {0x0d, 0x43});
    finish(source);
    const std::vector<PreloadReport> words{{.register_name="7",.value="4"},
        {.register_name="c",.value="-99999999"}};
    const auto ops = raise_machine_to_ir(source);
    const auto flow = build_post_layout_control_flow(source);
    const auto result = passes::rematerialize_zero_underflow_constant(
        ops, {{"c", "-99999999"}}, AddressSpaceModel::Standard, &flow);
    require(result.applied == 1, "precise unrelated indirect stores must not pin a pooled constant");
    const auto after = lower_ir_to_machine(result.ops);
    require(cells(after) == cells(source) + (destination == 3 ? 0 : 1),
        "neutral materialization and borrowed-scratch growth are charged exactly");
    for (const char* input : {"-7", "0", "13"})
      require(observe(source, input, &words) == observe(after, input, &words),
          "pooled materialization retains every register, stack/X1/X2 and entry shadow in ROM");
    auto alias = source;
    alias[1].indirect_memory_targets = std::vector<int>{12};
    const auto alias_flow = build_post_layout_control_flow(alias);
    require(passes::rematerialize_zero_underflow_constant(raise_machine_to_ir(alias),
                {{"c", "-99999999"}}, AddressSpaceModel::Standard,
                &alias_flow).applied == 0,
        "an actual indirect write to the pooled home prevents rematerialization");
  }
}

void epoch_qualified_selector_contracts() {
  auto source = fixture(Variant::Unknown, 3);
  source.insert(source.begin() + 2, MachineItem::op(0x0b, "negative initial mode"));
  std::vector<MachineItem> prefix;
  append(prefix, {0x0d, 0x43, 0xd3});
  prefix.back().indirect_memory_targets = std::vector<int>{3};
  source.insert(source.begin(), prefix.begin(), prefix.end());
  CompileOptions options; options.defer_return_suffix_until_callee_hole = true;
  const std::vector<PreloadReport> preloads;
  auto limits = passes::FiniteModeCandidateOptions{
      .maximum_candidates = 32, .runtime_preloads = &preloads,
      .precise_entry_facts = true, .nonnegative_max_cuts = true};
  const auto results = passes::deferred_finite_mode_representation_candidates(
      raise_machine_to_ir(source), {options}, limits);
  require(!results.empty(), "an equal scratch-selector epoch before the finite seed may coexist");
  const auto after = lower_ir_to_machine(results.front().transformation.ops);
  require(cells(after) == cells(source) - 7, "disjoint selector epochs preserve all seven saved cells");
  for (const char* input : {"-7", "0", "0.125", "13"})
    require(observe(source, input) == observe(after, input),
        "the hardware scratch write, stack/X1/X2 and later encoded epoch agree in ROM");
  auto live = fixture(Variant::Unknown, 3, 4);
  auto product = std::find_if(live.begin(), live.end(), [](const auto& item) {
    return item.kind == MachineItemKind::Label && item.name == "products";
  });
  require(product != live.end(), "live selector fixture has products");
  const auto at = static_cast<std::size_t>(product - live.begin()) + 1U;
  auto destructive = MachineItem::op(0xd3, "live self-decrementing mode");
  destructive.indirect_memory_targets = std::vector<int>{3};
  live.insert(live.begin() + static_cast<std::ptrdiff_t>(at), destructive);
  require(passes::deferred_finite_mode_representation_candidates(
              raise_machine_to_ir(live), {options}, limits).empty(),
      "a destructive selector cannot read or overwrite a live encoded version");
  auto alias = source;
  auto products = std::find_if(alias.begin(), alias.end(), [](const auto& item) {
    return item.kind == MachineItemKind::Label && item.name == "products";
  });
  auto indirect = MachineItem::op(0xd7, "observe a live mode through an independent selector");
  indirect.indirect_memory_targets = std::vector<int>{3};
  alias.insert(products + 1, {indirect, MachineItem::op(0x4a, "observe raw carrier")});
  require(passes::deferred_finite_mode_representation_candidates(
              raise_machine_to_ir(alias), {options}, limits).empty(),
      "an indirect memory read still observes a live encoded version");
}

void preserved_formal_epoch_contracts() {
  const auto source = formal_epoch_fixture();
  const auto ops = raise_machine_to_ir(source);
  CompileOptions options; options.defer_return_suffix_until_callee_hole = true;
  auto limits = passes::FiniteModeCandidateOptions{
      .maximum_candidates = 32, .preserve_compiler_selector_charges = true,
      .nonnegative_max_cuts = true};
  require(passes::deferred_finite_mode_representation_candidates(ops, {options}, limits).empty(),
      "legacy IR clients still refuse unowned formal geometry");
  limits.preserve_formal_execution_frames = true;
  const auto candidates = passes::deferred_finite_mode_representation_candidates(ops, {options}, limits);
  require(!candidates.empty(), "a frozen unrelated formal callee must not block finite encoding");
  const auto after = lower_ir_to_machine(candidates.front().transformation.ops);
  require(cells(after) == cells(source) - 7, "disjoint formal-frame baseline saves seven cells");
  for (const char* input : {"-7", "0", "0.125", "13"})
    require(observe_official_reachable_window(source, input) ==
                observe_official_reachable_window(after, input),
        "formal frames preserve full ROM state and future entry shadow");
  const auto origins = [&] {
    std::map<std::string, int> result; int pc = 0;
    for (const auto& item : source) if (item.kind == MachineItemKind::Label)
      result.emplace(item.name, pc); else ++pc;
    return result;
  }();
  PostLayoutControlFlowOptions control; control.empty_return_target = 1;
  const auto flow = build_post_layout_control_flow(source, control);
  const auto product = build_deferred_selector_consistent_execution_graph(source, flow, origins, 20000, true);
  require(product.execution.proved, "direct formal counters retain their exact product contexts");
  passes::SymbolicRegionProjection projection;
  for (const auto& op : ops) projection.cell_widths.push_back(passes::cells_per_op(op));
  projection.preserve_formal_execution_frames = true;
  const auto layout = passes::layout_symbolic_regions(ops,
      {{"layout-alpha", origins.at("layout-alpha") + 2}}, {options}, 20000, &control, true, &projection);
  require(layout && layout->changed, "unrelated components may move around an unchanged formal callee");
  for (const char* input : {"-7", "13"})
    require(observe_official_reachable_window(source, input) ==
                observe_official_reachable_window(lower_ir_to_machine(layout->ops), input),
        "component movement must preserve exact formal returns and full ROM state");
  require(!passes::layout_symbolic_regions(ops, {{"square", 3}}, {options},
              20000, &control, true, &projection),
      "the same layout cannot move the formal callee away from its hardware address");
  auto projected = projection;
  for (std::size_t at = 0; at < ops.size(); ++at)
    if (ops[at].kind == IrKind::Plain && ops[at].opcode == 0x22) projected.cell_widths[at] = 0;
  require(!passes::layout_symbolic_regions(ops, {}, {options}, 20000, &control, true, &projected),
      "a pending width rewrite inside a formal component fails closed");
  const auto live_frame = formal_epoch_fixture(true);
  require(passes::deferred_finite_mode_representation_candidates(
              raise_machine_to_ir(live_frame), {options}, limits).empty(),
      "a codec cannot rewrite a projected product fetched under a formal counter");
}

void literal_boundary_recovery_contracts() {
  for (const auto variant : {Variant::Unknown, Variant::UnknownJoin, Variant::Zero,
                             Variant::Negative, Variant::TooSmall, Variant::Overflow}) {
    for (const int reg : {2, 8}) {
      const auto source = fixture(variant, reg);
      const auto proposals = candidates(source);
      const auto found = std::find_if(proposals.begin(), proposals.end(), literal_recovered);
      require(found != proposals.end(),
              "opaque arithmetic boundary needs an explicitly restored finite epoch: " +
              std::to_string(static_cast<int>(variant)));
      const auto after = lower_ir_to_machine(found->ops);
      require(cells(after) == cells(source) - 5,
              "literal restoration must include its two cells in the five-cell net saving");
      if (variant == Variant::Unknown)
        require(cells(source) == 60 && cells(after) == 55,
                "opaque-boundary size baseline: 60 -> 55");
      require(found->preloads.empty(), "boundary restoration needs no spare register");
      const auto old_flow = build_post_layout_control_flow(source);
      const auto new_flow = build_post_layout_control_flow(after);
      require(new_flow.proved && old_flow.maximum_observed_return_depth ==
                  new_flow.maximum_observed_return_depth,
              "literal recovery must preserve final branch and return contexts");
      for (const char* input : {"-7", "0", "0.125", "13", "9999"})
        require(observe(source, input) == observe(after, input),
                "literal restoration changed a register, stack, X1 or decimal entry: " +
                std::to_string(static_cast<int>(variant)) + " input=" + input);
    }
  }

  // A live deep-stack value or a later dynamic coefficient cannot be repaired
  // merely by restoring the register. Retain the full continuation proof.
  for (const auto variant : {Variant::LiveZ, Variant::MixedProduct}) {
    const auto rejected = candidates(fixture(variant));
    require(rejected.empty(), "literal recovery must not bypass live stack or dynamic consumers");
  }
  auto unprofitable = fixture(Variant::Unknown);
  const auto products = std::find_if(unprofitable.begin(), unprofitable.end(), [](const auto& item) {
    return item.kind == MachineItemKind::Label && item.name == "products";
  });
  require(products != unprofitable.end(), "fixture product block must exist");
  // Retain one of the three seven-cell products. Three removed coefficient
  // cells cannot pay for the longer seed and the two-cell restoration.
  unprofitable.erase(products + 8, products + 22);
  require(candidates(unprofitable).empty(), "every rematerialization cell must be charged");

  const auto source = fixture(Variant::Unknown);
  const auto first = candidates(source);
  const auto second = candidates(source);
  require(first.size() == second.size(), "literal recovery search must be deterministic");
  for (std::size_t i = 0; i < first.size(); ++i)
    require(same_layout_search_artifact(
                {.items = lower_ir_to_machine(first[i].ops), .preloads = first[i].preloads},
                {.items = lower_ir_to_machine(second[i].ops), .preloads = second[i].preloads}),
            "literal recovery alternatives must repeat byte for byte");
  const auto edges = expand_joint_representation_transactions({.items = source}, {}, false);
  require(std::any_of(edges.begin(), edges.end(), [&](const auto& edge) {
    return cells(edge.node.items) == cells(source) - 5 &&
        std::any_of(edge.node.optimizations.begin(), edge.node.optimizations.end(),
            [](const auto& report) { return report.name == "finite-mode-boundary-rematerialization"; });
  }), "restoration, representation and final layout must compose in production search");
}

} // namespace

int main() {
  try {
    underflow_conditional_return_contracts();
    guarded_reference_epoch_contracts();
    preloaded_control_observer_contracts();
    contextual_formal_frame_contracts();
    permuted_pooled_materialization_contracts();
    pooled_materialization_contracts();
    epoch_qualified_selector_contracts();
    preserved_formal_epoch_contracts();
    nonnegative_max_cut_contracts();
    literal_boundary_recovery_contracts();
    typed_input_seed_preload_contracts();
    manual_epoch_lifetime_contracts();
    manual_epoch_compiler_rom_and_sizes();
    exponent_recovery_rom_facts();
    finite_exit_compiler_rom_and_sizes();
    range_contracts();
    iterative_range_contracts();
    positive_compiler_rom_and_sizes();
    negative_contracts();
    predicate_epoch_contracts();
    production_frontier();
    fractional_score_composition();
    masked_score_composition();
    laid_out_production_frontier();
    std::cout << "mixed finite/dynamic carrier compiler and ROM contracts passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
