#include "mkpro/compiler.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/joint_representation_search.hpp"
#include "mkpro/core/passes/finite_mode_representation.hpp"
#include "mkpro/core/passes/semantic_region_folding.hpp"
#include "mkpro/core/raw_bcd_word.hpp"
#include "mkpro/core/late_bound_decimal_selector.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"
#include "mkpro/emulator/mk61.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

namespace mkpro {
CompileResult close_final_contextual_layouts_for_testing(
    const std::string&, CompileResult, const CompileOptions&, const CompileOptions&);
}
namespace {
using namespace mkpro;
using namespace mkpro::core;
using mkpro::tests::require;
constexpr const char* reset_key = "\u0412/\u041e";
constexpr const char* run_key = "\u0421/\u041f";
constexpr const char* step_key = "\u041f\u041f";
enum class Variant { Normal, Identity, Implicit, PowerLiteral, InitialStack,
                     Deep, Shadow, Alias, Write, Resume, Protocol, Raw };
struct Fixture { std::vector<MachineItem> items; std::vector<PreloadReport> preloads; };
Fixture fixture(Variant variant = Variant::Normal, bool interactive = false,
                int carrier = 8, const std::string& initial = "1") {
  MachineEmitter e;
  if (variant == Variant::InitialStack) e.emit_op(0x4a);
  if (variant == Variant::Alias) {
    e.emit_number(std::to_string(carrier)); e.emit_op(0x47); e.emit_op(0x69); e.emit_op(0xb7);
    e.items.back().indirect_memory_targets = std::vector<int>{carrier};
  }
  e.emit_label("again");
  e.emit_op(0x60 + carrier);
  if (variant == Variant::Raw) e.items.back().raw = true;
  e.emit_op(0x0b); e.emit_op(0x40 + carrier);
  if (variant == Variant::Shadow) { e.emit_op(0x0a); e.emit_op(0x4a); }
  if (variant == Variant::Write) { e.emit_number("0"); e.emit_op(0x40 + carrier); }
  for (int n = 0; n < 3; ++n) {
    if (n == 0 && variant == Variant::Implicit) {
      e.emit_number("10"); e.emit_op(0x13); e.emit_op(0x69);
    } else {
      e.emit_op(0x69); e.emit_op(0x60 + carrier);
      if (variant == Variant::PowerLiteral) { e.emit_number("2"); e.emit_op(0x15); }
      else e.emit_number("10");
      e.emit_op(0x13);
    }
    e.emit_op(0x12); e.emit_op(0x44 + n);
    if (n == 0 && variant == Variant::Deep) {
      e.emit_op(0x25); e.emit_op(0x25); e.emit_op(0x4a);
    }
  }
  if (variant == Variant::Identity) { e.emit_op(0x60 + carrier); e.emit_op(0x4a); }
  if (!interactive && variant != Variant::Resume) e.emit_jump(0x5d, "repeat", "again");
  for (const int reg : {1, 2, 3, 4}) e.emit_op(0x60 + reg);
  if (interactive) {
    e.next_op_manual_interaction = ManualInteractionAnchor{7, -1, ManualInteractionAnchorKind::PromptStop};
    e.emit_stop(StopDisposition::Resumable);
    e.next_op_manual_interaction = ManualInteractionAnchor{7, 0, ManualInteractionAnchorKind::SingleStepCommand};
    e.emit_op(0x41);
    e.next_op_manual_interaction = ManualInteractionAnchor{
        variant == Variant::Protocol ? 8 : 7, 1, ManualInteractionAnchorKind::ContinuousResume};
    e.emit_op(0x42); e.emit_jump(0x51, "next phase", "again");
  } else if (variant == Variant::Resume) {
    e.emit_stop(StopDisposition::Resumable); e.items.back().roles.clear();
    e.emit_jump(0x51, "untyped resume", "again");
  } else e.emit_stop(StopDisposition::Terminal);
  Fixture f{e.items, {}};
  for (int reg = 0; reg < 15; ++reg)
    f.preloads.push_back({.register_name = std::string(1, "0123456789abcde"[reg]),
                         .value = std::to_string(reg + 11)});
  f.preloads[0].value = "3";
  f.preloads[9].value = "100";
  f.preloads[static_cast<std::size_t>(carrier)].value = initial;
  f.preloads[static_cast<std::size_t>(carrier)].lowered_data_value = initial;
  return f;
}
int cells(const std::vector<MachineItem>& items) {
  return static_cast<int>(std::count_if(items.begin(), items.end(), [](const auto& item) {
    return item.kind != MachineItemKind::Label;
  }));
}
auto candidates(const Fixture& f) {
  CompileOptions options; options.analysis = true; options.defer_return_suffix_until_callee_hole = true;
  return preloaded_finite_state_layout_transactions({f.items, f.preloads, {}}, options);
}
std::vector<std::string> observe(const LayoutSearchArtifact& artifact, int carrier, bool interactive,
                                 bool fixed_degrees = false) {
  const auto resolved = resolve_machine_items(artifact.items);
  require(resolved.diagnostics.empty(), "fixture must resolve");
  std::vector<int> code; for (const auto& step : resolved.steps) code.push_back(step.opcode);
  emulator::MK61 calc({.angle_mode = fixed_degrees ? "deg" : "rad"});
  require(calc.command_limit() == 105 && calc.load_program(code).diagnostics.empty(), "fixture must fit stock ROM");
  for (const auto& preload : artifact.preloads) calc.set_register(preload.register_name, preload.value);
  calc.set_register("X", "17"); calc.set_register("Y", "23"); calc.set_register("Z", "31");
  calc.set_register("T", "43"); calc.set_register("X1", "53");
  calc.press_sequence({reset_key, run_key});
  const auto stop = [&] { require(calc.run_until_stable(5000, 8).stopped, "ROM execution must stop"); };
  std::vector<std::string> result;
  const auto snapshot = [&] {
    result.push_back(calc.display_text(true));
    for (const char* reg : {"X", "Y", "Z", "T", "X1"}) result.push_back(calc.read_register(reg));
    for (int reg = 0; reg < 15; ++reg) if (reg != carrier)
      result.push_back(calc.read_register(std::string(1, "0123456789abcde"[reg])));
  };
  stop(); snapshot();
  if (interactive) for (const auto& pair : std::vector<std::pair<std::string, std::string>>{
      {"1", "2"}, {"3", "5"}, {"4", "0"}}) {
    calc.input_number(pair.first, true).press(step_key); stop();
    result.push_back(calc.read_register("1"));
    calc.input_number(pair.second, true).press(run_key); stop(); snapshot();
  }
  calc.press("."); result.push_back(calc.display_text(true));
  return result;
}
void positive(Variant variant, bool interactive, int carrier, const std::string& initial) {
  const auto before = fixture(variant, interactive, carrier, initial);
  const auto alternatives = candidates(before);
  require(!alternatives.empty(), "delivered finite state must seed an encoded candidate");
  const auto& after = alternatives.front().node;
  const int saving = variant == Variant::Identity ? 8 : variant == Variant::Implicit ? 5 : 9;
  require(cells(after.items) == cells(before.items) - saving,
          "all consumer and transition decoder commands must be charged");
  const auto& owner = after.preloads.at(static_cast<std::size_t>(carrier));
  require(owner.value != initial && owner.lowered_data_value == owner.value,
          "proved initializer encoding must update delivered data provenance");
  require(std::any_of(after.optimizations.begin(), after.optimizations.end(), [&](const auto& report) {
    return report.detail.find(initial + " -> " + owner.value) != std::string::npos;
  }), "explain must report the actual delivered finite codebook");
  require(observe({before.items, before.preloads, {}}, carrier, interactive) == observe(after, carrier, interactive),
          "ROM future reads, displays, hidden slots and entry shadow must agree");
  PostLayoutControlFlowOptions flow; flow.empty_return_target = 1;
  require(build_post_layout_control_flow(after.items, flow).proved, "final return/input contexts must re-prove");
}
void negatives() {
  for (const auto variant : {Variant::InitialStack, Variant::Deep, Variant::Shadow, Variant::Alias, Variant::Write, Variant::Resume, Variant::Raw})
    require(candidates(fixture(variant)).empty(), "unknown writes, aliases and future observations must reject");
  require(candidates(fixture(Variant::Protocol, true)).empty(), "broken input protocol must reject");
  for (int kind = 0; kind < 9; ++kind) {
    auto f = fixture(); auto& owner = f.preloads[8];
    if (kind == 0) owner.setup_expression = true;
    if (kind == 1) owner.setup_target_name = "generated";
    if (kind == 2) owner.setup_expression_text = "computed()";
    if (kind == 3) owner.lowered_data_value = "2";
    if (kind == 4) owner.value = "-0";
    if (kind == 5) owner.value = "0x13";
    if (kind == 6) f.preloads.push_back(owner);
    if (kind == 7) f.preloads.push_back({.register_name = "f", .value = "1"});
    if (kind == 8) f.preloads.erase(f.preloads.begin() + 8);
    require(candidates(f).empty(), "initializer ownership and value cannot be guessed");
  }
  auto f = fixture(); f.preloads[8].setup_source_line = 42;
  require(!candidates(f).empty(), "source location is not generated setup");
  CompileOptions options; options.defer_return_suffix_until_callee_hole = true;
  require(passes::finite_mode_representation_candidates(raise_machine_to_ir(f.items), {options},
      {.runtime_preloads = &f.preloads, .encode_preloaded_state = true}).empty(),
      "IR-only clients cannot silently replace an owned initialization");
}

void phase_coefficient_and_selector_share_one_word(bool tangent = false) {
  MachineEmitter e;
  const int destination = tangent ? 29 : 12;
  const auto tangent_site = [](const MachineItem& item) {
    return std::any_of(item.roles.begin(), item.roles.end(), [](const auto& role) {
      return role.starts_with("finite-phase-tangent-copy:") || role.starts_with("finite-relocated-phase-tangent-copy:");
    });
  };
  e.emit_jump(0x51, "jump", "main");
  // The helper precedes the changing region. Its two-digit ordinal is
  // chosen by the fixture geometry, not supplied to the numeric solver.
  for (int i = 2; i < destination; ++i) e.emit_op(0x54);
  e.emit_label("leaf");
  e.emit_number("1");
  e.emit_op(0x4e);
  e.emit_op(0x52);
  e.emit_label("main");
  e.emit_op(0x68);
  e.emit_op(0x0b);
  e.emit_op(0x48);
  e.emit_op(destination / 10);
  e.items.back().roles.push_back(make_late_bound_decimal_selector_role(
      LateBoundDecimalSelectorPart::High, "leaf"));
  e.emit_op(destination % 10);
  e.items.back().roles.push_back(make_late_bound_decimal_selector_role(
      LateBoundDecimalSelectorPart::Low, "leaf"));
  e.emit_label("selector_store");
  e.emit_op(0x4a);
  for (int i = 0; i < 5; ++i) e.emit_op(0x67);
  for (int i = 0; i < 2; ++i) {
    e.emit_op(0xaa);
    e.items.back().indirect_flow_targets = std::vector<IrTarget>{std::string("leaf")};
  }
  for (int i = 0; i < 3; ++i) {
    e.emit_number(std::to_string(i + 1));
    e.emit_op(0x15);
    e.emit_op(0x68);
    e.emit_op(0x32);
    e.emit_number("10");
    e.emit_op(0x13);
    e.emit_op(0x12);
    e.emit_op(0x44 + i);
  }
  e.emit_jump(0x5d, "loop", "main");
  e.emit_op(0x67);
  e.emit_op(0x4a);
  for (int i = 0; i < 5; ++i) e.emit_op(0x67);
  e.emit_op(0x22);
  e.emit_stop(StopDisposition::Terminal);

  CompileOptions options;
  options.analysis = true;
  options.defer_return_suffix_until_callee_hole = true;
  for (const std::string phase : {"1", "-1"}) {
    const std::vector<PreloadReport> words{
        {.register_name = "0", .value = "3"},
        {.register_name = "7", .value = "2"},
        {.register_name = "8", .value = phase, .lowered_data_value = phase},
        {.register_name = "e", .value = "9"}};
    const auto candidates = [&](const auto& items) {
      auto variants = passes::deferred_finite_mode_representation_candidates(
          raise_machine_to_ir(items), {options}, {.maximum_candidates = 12,
            .allow_target_relayout = true, .runtime_preloads = &words,
            .preserve_compiler_selector_charges = true, .encode_preloaded_state = true,
            .fixed_degree_mode = tangent});
      std::erase_if(variants, [&](const auto& variant) {
        const auto image = lower_ir_to_machine(variant.transformation.ops);
        return std::any_of(image.begin(), image.end(), tangent_site) != tangent ||
            std::none_of(variant.transformation.optimizations.begin(),
            variant.transformation.optimizations.end(), [](const auto& report) {
              return report.name == "phase-coefficient-selector-copy";
            });
      });
      return variants;
    };
    const auto proved = candidates(e.items);
    require(!proved.empty(), "finite phase must synthesize and copy a combined coefficient/address");
    const auto placed = preloaded_finite_state_layout_transactions({e.items, words, {}}, options, tangent);
    require(std::any_of(placed.begin(), placed.end(), [&](const auto& candidate) {
      return std::any_of(candidate.node.items.begin(), candidate.node.items.end(), tangent_site) == tangent &&
          std::any_of(candidate.node.optimizations.begin(), candidate.node.optimizations.end(),
          [](const auto& report) { return report.name == "phase-coefficient-selector-copy"; });
    }), "a locally dearer shared word must retain an independent production layout slot");
    const auto& plan = proved.front();
    require(plan.required_target_addresses.at("leaf") == destination &&
                plan.preload_replacements.size() == 1,
            "the encoded selector must constrain the displaced command identity");
    LayoutSearchArtifact after{lower_ir_to_machine(plan.transformation.ops), words, {}};
    after.preloads[2] = plan.preload_replacements.front().after;
    require(cells(after.items) + (tangent ? 13 : 11) == cells(e.items),
            "charge the actual opcode count for address generation and all three products");
    require(!passes::phase_selector_copy_rejection(after.items, after.preloads,
                AddressSpaceModel::Standard, true, tangent),
            "publication must reprove both signs and repeated indirect calls");
    require(observe({e.items, words, {}}, 8, false, tangent) == observe(after, 8, false, tangent),
            "the ROM must preserve products, calls and observable state over all transitions");
    if (tangent) {
      // Start the leaf at 30, which no signed raw word of this scale
      // addresses. The closed one-cell island before it can move elsewhere.
      auto displaced = e.items;
      auto leaf = std::find_if(displaced.begin(), displaced.end(), [](const auto& item) {
        return item.kind == MachineItemKind::Label && item.name == "leaf";
      });
      *(leaf - 1) = MachineItem::op(0x52, "closed prefix");
      displaced.insert(leaf, {MachineItem::label("independent_island"),
                              MachineItem::op(0x52, "independent return")});
      const auto rebound = rebind_late_bound_decimal_selectors(displaced);
      require(rebound.diagnostics.empty(), "the original marked digits must charge the displaced leaf");
      displaced = rebound.items;
      const auto moved = [](const auto& image) {
        return std::any_of(image.begin(), image.end(), [](const auto& item) {
          return std::any_of(item.roles.begin(), item.roles.end(),
              [](const auto& role) { return role.starts_with("finite-relocated-phase-tangent-copy:"); });
        });
      };
      const auto placed_elsewhere = preloaded_finite_state_layout_transactions(
          {displaced, words, {}}, options, true);
      const auto moved_leaf = std::find_if(placed_elsewhere.begin(), placed_elsewhere.end(),
          [&](const auto& candidate) { return moved(candidate.node.items); });
      require(moved_leaf != placed_elsewhere.end(), "select the handler address together with the phase word");
      require(cells(moved_leaf->node.items) < cells(displaced) &&
          !passes::phase_selector_copy_rejection(moved_leaf->node.items, moved_leaf->node.preloads,
              AddressSpaceModel::Standard, true, true) &&
          observe({displaced, words, {}}, 8, false, true) == observe(moved_leaf->node, 8, false, true),
          "the shorter placed program must preserve both phase and callback behavior on stock ROM");
      auto changed_charge = moved_leaf->node;
      const auto pair = std::adjacent_find(changed_charge.items.begin(), changed_charge.items.end(),
          [](const auto& a, const auto& b) { return a.opcode == 0x67 && b.opcode == 0x67; });
      require(pair != changed_charge.items.end(), "fixture must retain the independent recalls");
      *(pair + 1) = MachineItem::op(0x4a, "stale selector definition");
      require(passes::phase_selector_copy_rejection(changed_charge.items, changed_charge.preloads,
                  AddressSpaceModel::Standard, true, true).has_value(),
              "unchanged addresses alone cannot certify a new selector writer after placement");
      // A call before the first certified write can still use the old preload.
      auto bypass = displaced;
      const auto main = std::find_if(bypass.begin(), bypass.end(), [](const auto& item) {
        return item.kind == MachineItemKind::Label && item.name == "main";
      });
      auto early = MachineItem::op(0xaa, "external preload call");
      early.indirect_flow_targets = std::vector<IrTarget>{std::string("leaf")};
      bypass.insert(main + 1, early);
      auto precharged = words;
      precharged.push_back({.register_name = "a", .value = "30"});
      const auto unsafe = preloaded_finite_state_layout_transactions({bypass, precharged, {}}, options, true);
      require(std::none_of(unsafe.begin(), unsafe.end(), [&](const auto& candidate) {
                return moved(candidate.node.items);
              }), "a surviving old selector definition must pin the leaf");
      require(passes::phase_selector_copy_rejection(after.items, after.preloads,
                  AddressSpaceModel::Standard, true).has_value(), "DEG must be contractual");
      auto changed = after;
      const auto site = std::find_if(changed.items.begin(), changed.items.end(), tangent_site);
      require(site != changed.items.end() && site + 1 != changed.items.end() &&
                  (site + 1)->opcode == 0x1e, "typed phase must feed the real tangent opcode");
      (site + 1)->opcode = 0x1d;
      require(passes::phase_selector_copy_rejection(changed.items, changed.preloads,
                  AddressSpaceModel::Standard, true, true).has_value(), "changed decoder must reject");
      auto wrong_seed = after.preloads;
      wrong_seed[2].value = "DE-2";
      wrong_seed[2].lowered_data_value = wrong_seed[2].value;
      require(passes::phase_selector_copy_rejection(after.items, wrong_seed,
                  AddressSpaceModel::Standard, true, true).has_value(),
              "the same decimal scale with a different callback address is not interchangeable");
      auto foreign = after.items;
      foreign[0].raw = true;
      require(passes::phase_selector_copy_rejection(foreign, after.preloads,
                  AddressSpaceModel::Standard, true, true).has_value(),
              "a finite raw orbit does not make arbitrary raw instructions eligible");
      const auto unpinned = preloaded_finite_state_layout_transactions({e.items, words, {}}, options);
      require(std::none_of(unpinned.begin(), unpinned.end(), [&](const auto& candidate) {
            return std::any_of(candidate.node.items.begin(), candidate.node.items.end(), tangent_site);
          }), "the production search must not generate a DEG charge without the source contract");
    }
    auto shifted = after;
    const auto label = std::find_if(shifted.items.begin(), shifted.items.end(), [](const auto& item) {
      return item.kind == MachineItemKind::Label && item.name == "leaf";
    });
    shifted.items.insert(label, MachineItem::op(0x54, "displaced destination"));
    require(passes::phase_selector_copy_rejection(shifted.items, shifted.preloads,
                AddressSpaceModel::Standard, true, tangent).has_value(),
            "a stale copied selector may not survive target motion");
    auto observed = e.items;
    observed.insert(observed.end() - 1, MachineItem::op(0x6a, "address observed as data"));
    require(candidates(observed).empty(),
            "a data read must block replacement of the original selector word");
  }
}

void copied_phase_product() {
  const auto image = [](bool alternate_writer) {
    MachineEmitter e;
    e.emit_label("again");
    e.emit_op(0x68); e.emit_op(0x0b); e.emit_op(0x48); e.emit_op(0x43);
    if (alternate_writer) {
      e.emit_op(0x62); // No R2 initializer: either path must be safe.
      e.emit_jump(0x5e, "conditional copy overwrite", "products");
      e.emit_op(0x69); e.emit_op(0x43);
      e.emit_label("products");
    }
    for (int i = 0; i < 3; ++i) {
      e.emit_number(std::to_string(i + 1)); e.emit_op(0x15); e.emit_op(0x63);
      e.emit_number("10"); e.emit_op(0x13); e.emit_op(0x12); e.emit_op(0x44 + i);
    }
    e.emit_jump(0x5d, "three transitions", "again");
    for (int i = 0; i < 5; ++i) e.emit_op(0x67);
    e.emit_op(0x22); e.emit_stop(StopDisposition::Terminal);
    return e.items;
  };
  CompileOptions options;
  options.analysis = true;
  const auto routed = [](const auto& candidate) {
    return std::any_of(candidate.node.optimizations.begin(), candidate.node.optimizations.end(),
        [](const auto& report) { return report.name == "finite-copy-recall-forwarding"; });
  };
  for (const std::string phase : {"1", "-1"}) {
    const std::vector<PreloadReport> words{{.register_name = "0", .value = "3"},
        {.register_name = "7", .value = "2"}, {.register_name = "8", .value = phase},
        {.register_name = "9", .value = "17"}};
    const LayoutSearchArtifact before{image(false), words, {}};
    const auto variants = preloaded_finite_state_layout_transactions(before, options);
    const auto after = std::find_if(variants.begin(), variants.end(), routed);
    require(after != variants.end() && cells(after->node.items) < cells(before.items),
        "a projected copy must expose a cheaper coefficient encoding after placement");
    require(observe(before, 8, false) == observe(after->node, 8, false),
        "forwarding through a phase must preserve the observable copy, products and stack on ROM");
    const auto ambiguous = preloaded_finite_state_layout_transactions({image(true), words, {}}, options);
    require(std::none_of(ambiguous.begin(), ambiguous.end(), routed),
        "one path overwriting the copied register must block the redirection");
  }
}

void raw_coefficient_alternatives(){
  for(const bool already_scaled:{false,true}){
    MachineEmitter e;
    e.emit_label("again");e.emit_op(0x68);e.emit_op(0x0b);e.emit_op(0x48);
    for(int n=0;n<3;++n){
      e.emit_number(std::to_string(n+1));e.emit_op(0x15);
      e.emit_op(0x68);
      if(!already_scaled){e.emit_number("10");e.emit_op(0x13);}
      e.emit_op(0x12);e.emit_op(0x44+n);
    }
    e.emit_jump(0x5d,"three exact sign transitions","again");
    for(int n=0;n<4;++n)e.emit_op(0x61);
    e.emit_op(0x22);e.emit_stop(StopDisposition::Terminal);
    Fixture original{e.items,{}};
    for(int r=0;r<15;++r)original.preloads.push_back({
        .register_name=std::string(1,"0123456789abcde"[r]),.value=std::to_string(r+11)});
    original.preloads[0].value="3";
    original.preloads[8].value=already_scaled?"0.1":"1";
    original.preloads[8].lowered_data_value=original.preloads[8].value;
    CompileOptions options;options.analysis=true;options.defer_return_suffix_until_callee_hole=true;
    const auto raw_candidates=[&](const std::vector<MachineItem>& items){
      auto all=passes::deferred_finite_mode_representation_candidates(
          raise_machine_to_ir(items),{options},{.maximum_growth_cells=1,.maximum_candidates=16,
          .allow_target_relayout=true,.runtime_preloads=&original.preloads,
          .preserve_compiler_selector_charges=true,.encode_preloaded_state=true});
      std::erase_if(all,[](const auto& candidate){
        return std::none_of(candidate.preload_replacements.begin(),candidate.preload_replacements.end(),
            [](const auto& replacement){return decode_raw_single_hex_word(replacement.after.value).has_value();});
      });
      return all;
    };
    const auto alternatives=raw_candidates(original.items);
    require(!alternatives.empty(),"synthesis retains raw and ordinary finite coefficient encodings");
    for(const auto& candidate:alternatives){
      LayoutSearchArtifact after{lower_ir_to_machine(candidate.transformation.ops),original.preloads,{}};
      for(const auto& replacement:candidate.preload_replacements){
        auto owner=std::find_if(after.preloads.begin(),after.preloads.end(),
            [&](const auto& p){return p.register_name==replacement.before.register_name;});
        require(owner!=after.preloads.end() && owner->value==replacement.before.value,
            "raw initializer replacement retains exact original ownership");
        *owner=replacement.after;
      }
      require(cells(after.items)<=cells(original.items),
          "raw coefficient alternatives charge every transition and consumer decoder");
      require(observe({original.items,original.preloads,{}},8,false)==observe(after,8,false),
          "ROM preserves future state and explicit hidden slots after raw multiplication");
    }
    auto unknown=original.items,opaque=original.items;
    const auto producer=std::find_if(unknown.begin(),unknown.end(),[](const auto& op){return op.kind==MachineItemKind::Op && op.opcode==0x15;});
    require(producer!=unknown.end(),"fixture has an exponentiation producer");
    producer->opcode=0x69;producer->mnemonic="recall unknown product";
    const auto opaque_producer=std::find_if(opaque.begin(),opaque.end(),[](const auto& op){return op.kind==MachineItemKind::Op && op.opcode==0x15;});
    opaque_producer->raw=true;
    require(raw_candidates(unknown).empty() && raw_candidates(opaque).empty(),
        "an opaque or unknown left operand never receives the raw arithmetic law");
    auto observed=original.items;
    const auto store=std::find_if(observed.begin(),observed.end(),[](const auto& op){return op.kind==MachineItemKind::Op && op.opcode==0x44;});
    observed.insert(store+1,{MachineItem::op(0x0f,"last-X observation"),MachineItem::op(0x4a,"retain observed last-X")});
    require(raw_candidates(observed).empty(),"observed physical last-X rejects raw coefficient substitution");
  }
}

void compiler_contract() {
  for (const bool fixed : {false, true}) {
    const std::string mode = fixed ? "expected_mode_only" : "expected_mode";
    const auto source = "program AngleContract {\n  state {\n    " + mode +
        "(\"deg\")\n    n: packed = 2\n  }\n  halt(n)\n}\n";
    const auto compiled = compile_source(source, {});
    require(compiled.implemented && compiled.expected_mode == "deg" &&
                compiled.runtime_angle_fixed == fixed,
            "a setup check must not authorize run-time angle-dependent dispatch");
  }
  const std::string source = R"MKPRO(
program AlternatingProducts {
  state {
    phase: packed = 1
    first: packed = 2
    second: packed = 3
    banks: packed[4..6] = [100, 200, 300]
  }
  loop {
    phase = -phase
    banks[4] = packed_add(banks[4], first, phase / 10)
    banks[5] = packed_add(banks[5], second, phase / 100)
    banks[6] = packed_add(banks[6], first, phase / 1000)
    preview(banks[5] + banks[6])
    pause(banks[4])
    first = entered()
    second = entered()
  }
}
)MKPRO";
  CompileOptions options; options.analysis = true; options.disable_candidate_search = true;
  options.defer_return_suffix_until_callee_hole = true; options.budget = 999;
  options.preloaded_indexed_update_prefix = true;
  options.suppress_constant_preloads = {"10", "100", "1000"};
  const auto baseline = compile_source(source, options);
  require(baseline.implemented, "high-level fixture must compile");
  for (const bool fast : {false, true}) {
    auto comparison = options; comparison.budget = 1;
    comparison.fast_candidate_search = fast;
    const auto optimized = close_final_contextual_layouts_for_testing(source, baseline, options, comparison);
    if (!optimized.implemented || optimized.steps.size() >= baseline.steps.size())
      std::cerr << "baseline=" << baseline.steps.size() << " optimized=" << optimized.steps.size()
                << "\n" << baseline.listing << "\n";
    require(optimized.implemented && optimized.steps.size() < baseline.steps.size(),
            "compiler must regenerate setup and publish a smaller artifact");
    require(std::any_of(optimized.optimizations.begin(), optimized.optimizations.end(), [](const auto& report) {
      return report.name == "preloaded-finite-state-carrier";
    }), "compiler must select the proved initializer encoding");
    const auto play = [](const CompileResult& result) {
      emulator::MK61 calc; std::vector<int> code;
      for (const auto& step : result.steps) code.push_back(step.opcode);
      require(calc.load_program(code).diagnostics.empty(), "compiler fixture must fit ROM");
      for (const auto& word : result.preloads) calc.set_register(word.register_name, word.value);
      calc.press_sequence({reset_key, run_key}); std::vector<std::string> output;
      for (int turn = 0; turn < 4; ++turn) {
        require(calc.run_until_stable(5000, 8).stopped, "compiled phase must reach typed prompt");
        output.push_back(calc.display_text(true)); output.push_back(calc.read_register("Y"));
        if (turn == 3) break;
        calc.input_number(std::to_string(1 + turn), true).press(step_key);
        require(calc.run_until_stable(5000, 8).stopped, "compiled PP phase must stop");
        calc.input_number(std::to_string(2 + turn), true).press(run_key);
      }
      return output;
    };
    require(play(baseline) == play(optimized), "compiled setup and repeated interactive results must agree");
    std::cout << "preloaded high-level cells " << baseline.steps.size() << " -> " << optimized.steps.size() << '\n';
  }
}
} // namespace
int main() {
  try {
    for (const bool interactive : {false, true}) for (const int carrier : {8, 11})
      for (const char* initial : {"1", "-1"}) {
        positive(Variant::Normal, interactive, carrier, initial);
        positive(Variant::Identity, interactive, carrier, initial);
        positive(Variant::Implicit, interactive, carrier, initial);
        positive(Variant::PowerLiteral, interactive, carrier, initial);
      }
    raw_coefficient_alternatives();
    phase_coefficient_and_selector_share_one_word();
    phase_coefficient_and_selector_share_one_word(true);
    copied_phase_product();
    negatives(); compiler_contract();
    std::cout << "preloaded finite state compiler/ROM contracts passed\n";
    return 0;
  } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

