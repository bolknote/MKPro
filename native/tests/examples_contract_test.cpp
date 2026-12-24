#include "mkpro/compiler.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace mkpro::tests {

namespace {

std::string read_text(const std::filesystem::path& path) {
  std::ifstream input(path);
  if (!input)
    throw std::runtime_error("cannot read fixture: " + path.string());
  std::ostringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

std::string trim_newlines(std::string value) {
  while (!value.empty() && (value.back() == '\n' || value.back() == '\r')) {
    value.pop_back();
  }
  return value;
}

bool has_optimization(const CompileResult& result, const std::string& name) {
  for (const auto& item : result.optimizations) {
    if (item.name == name)
      return true;
  }
  return false;
}

bool has_proof(const CompileResult& result, const std::string& id) {
  return std::any_of(result.proofs.begin(), result.proofs.end(), [&](const ProofReport& proof) {
    return proof.id == id;
  });
}

bool has_machine_feature(const CompileResult& result, const std::string& id) {
  return std::any_of(result.machine_features_used.begin(), result.machine_features_used.end(),
                     [&](const MachineFeatureUseReport& feature) { return feature.id == id; });
}

bool has_capability(const CompileResult& result, const std::string& id) {
  return std::any_of(result.optimizer.capabilities.begin(), result.optimizer.capabilities.end(),
                     [&](const OptimizerCapabilityReport& capability) {
                       return capability.id == id;
                     });
}

std::string capability_status(const CompileResult& result, const std::string& id) {
  const auto it =
      std::find_if(result.optimizer.capabilities.begin(), result.optimizer.capabilities.end(),
                   [&](const OptimizerCapabilityReport& capability) {
                     return capability.id == id;
                   });
  return it == result.optimizer.capabilities.end() ? "" : it->status;
}

const CandidateReport* find_candidate(const std::vector<CandidateReport>& candidates,
                                      const std::string& variant) {
  const auto it = std::find_if(candidates.begin(), candidates.end(),
                               [&](const CandidateReport& candidate) {
                                 return candidate.variant == variant;
                               });
  return it == candidates.end() ? nullptr : &*it;
}

const SizeSelectedOptimizationReport* find_size_selected_optimization(
    const CompileResult& result, const std::string& variant) {
  const auto it = std::find_if(
      result.size_attribution.selected_optimizations.begin(),
      result.size_attribution.selected_optimizations.end(),
      [&](const SizeSelectedOptimizationReport& selected) {
        return selected.variant == variant;
      });
  return it == result.size_attribution.selected_optimizations.end() ? nullptr : &*it;
}

const SizeOpportunityReport* find_size_opportunity(const CompileResult& result,
                                                   const std::string& variant) {
  const auto it =
      std::find_if(result.size_attribution.opportunities.begin(),
                   result.size_attribution.opportunities.end(),
                   [&](const SizeOpportunityReport& opportunity) {
                     return opportunity.variant == variant;
                   });
  return it == result.size_attribution.opportunities.end() ? nullptr : &*it;
}

bool warnings_contain(const CompileResult& result, const std::string& text) {
  return std::any_of(result.warnings.begin(), result.warnings.end(),
                     [&](const std::string& warning) {
                       return warning.find(text) != std::string::npos;
                     });
}

std::string replace_reference_line(std::string source, const std::string& replacement) {
  const std::regex reference_line(R"(^\s*reference\s+\S+.*$)", std::regex_constants::multiline);
  return std::regex_replace(source, reference_line, replacement,
                            std::regex_constants::format_first_only);
}

std::string remove_reference_line(std::string source) {
  const std::regex reference_line(R"(^\s*reference\s+\S+.*\n?)",
                                  std::regex_constants::multiline);
  return std::regex_replace(source, reference_line, "", std::regex_constants::format_first_only);
}

} // namespace

void compiler_examples_match_typescript_contract() {
  // Traceability:
  // - tests/compiler.test.ts
  // - tests/compiler/examples.test.ts
  const std::filesystem::path root = std::filesystem::current_path();

  CompileOptions baseline_options;
  baseline_options.analysis = true;

  {
    const CompileResult result =
        compile_source(read_text(root / "examples" / "basic.mkpro"), baseline_options);
    require(result.implemented, "compiler examples contract should compile basic.mkpro");
    require(result.diagnostics.empty(), "basic.mkpro compile should be warning-free");
    require(result.ir.v2, "basic.mkpro should report the V2 surface");
    require(result.ir.lowered, "basic.mkpro should report lowered IR");
    require(result.optimizer.automatic, "basic.mkpro should report automatic optimizer rules");
    require(has_proof(result, "value-ranges"), "basic.mkpro should report value-range proofs");
    require(has_optimization(result, "intent-read-lowering"),
            "basic.mkpro should report intent-read-lowering");
    require(result.listing.find("read x") != std::string::npos,
            "basic.mkpro should use the read field path in listing");
    const std::string expected_hex = trim_newlines(
        read_text(root / "native" / "oracles" / "examples" / "basic" / "hex.txt"));
    require(result.hex == expected_hex, "basic.mkpro hex should match the committed native oracle");
  }

  {
    for (const std::string name :
         {"tiny-game", "lunar", "99-bottles", "clock", "cave-sketch", "dungeon"}) {
      const auto source = read_text(root / "examples" / (name + ".mkpro"));
      const auto renamed = std::regex_replace(
          source, std::regex(R"((\bprogram\s+)\w+(\s*\{))"), "$1UnrelatedProgram$2",
          std::regex_constants::format_first_only);
      require(renamed != source, "expected a program declaration in " + name);
      const auto original = compile_source(source);
      const auto alternate = compile_source(renamed);
      require(original.implemented && alternate.implemented && !original.hex.empty() &&
                  original.diagnostics.empty() && alternate.diagnostics.empty() &&
                  alternate.hex == original.hex && alternate.registers == original.registers,
              "program name must not select code or register bindings for " + name);
      require(std::equal(original.preloads.begin(), original.preloads.end(),
                         alternate.preloads.begin(), alternate.preloads.end(),
                         [](const auto& a, const auto& b) {
                           return a.register_name == b.register_name && a.value == b.value;
                         }),
              "program name must not select preloaded words for " + name);
      if (name == "dungeon") {
        const auto bytes = [](const auto& steps) {
          std::vector<int> codes;
          for (const auto& step : steps)
            codes.push_back(step.opcode);
          return codes;
        };
        const auto run = [&](const CompileResult& program, const std::string& up,
                             const std::string& down) {
          require(program.implemented && program.diagnostics.empty() &&
                      program.setup_program && program.steps.size() <= 75,
                  "corridor rules must fit the original port");
          emulator::MK61 calc({.extended = true, .angle_mode = "grad"});
          const auto start = [&] {
            calc.reset();
            require(calc.load_program(bytes(program.setup_program->steps)).diagnostics.empty(),
                    "corridor setup load");
            calc.press_sequence({"В/О", "С/П"});
            require(calc.run_until_stable(3000, 6).stopped, "corridor setup");
            require(calc.load_program(bytes(program.steps)).diagnostics.empty(), "corridor load");
            calc.press("В/О");
          };
          const auto screen = [&](const std::string& expected) {
            calc.press("С/П");
            require(calc.run_until_stable(2000, 6).stopped && calc.display_text() == expected,
                    "expected " + expected + " at corridor stop");
          };
          const auto turn = [&](const std::string& key, const std::string& position,
                                const std::string& plan = "42134124,") {
            if (!key.empty())
              calc.input_number(key, true);
            screen(position);
            screen(plan);
          };
          start();
          turn("", "12,");
          turn(down, "11,");
          turn(down, "11,");
          turn(down, "11,");
          calc.input_number(down, true);
          screen("ЕГГ0Г");

          start();
          turn("", "12,");
          turn("6", "12,"); // room 2 has a wall at height 2
          turn("4", "12,"); // the left edge costs just one life
          turn(up, "13,");
          calc.input_number("5", true);
          screen("ЕГГ0Г");

          start();
          turn("", "12,");
          turn(up, "13,");
          turn("6", "23,");
          turn("6", "33,");
          turn(down, "32,");
          turn("6", "42,");
          turn("6", "52,");
          turn("6", "62,");
          turn(up, "63,");
          turn("6", "13,", "24144421,");
          for (int position = 2; position <= 6; ++position)
            turn("6", std::to_string(position) + "3,", "24144421,");
          turn("6", "13,", "21144411,");
        };
        run(original, "8", "2");
        auto changed = source;
        const std::string moves = "[-0.5, -0.1, -1, 1, 0.1]";
        changed.replace(changed.find(moves), moves.size(), "[-0.5, 0.1, -1, 1, -0.1]");
        const auto remapped = compile_source(changed);
        require(remapped.setup_listing != original.setup_listing,
                "changing direction keys must change the move table");
        run(remapped, "2", "8");
      }
      if (name == "tiny-game") {
        auto changed = source;
        changed.replace(changed.find("halt(6)"), 7, "halt(7)");
        const auto modified = compile_source(changed);
        require(modified.implemented && modified.diagnostics.empty() &&
                    modified.hex != original.hex,
                "dispatch must lower the body of the invoked rule, not its name");
      }
    }
  }

  {
    CompileOptions tiny_options;
    tiny_options.analysis = true;
    tiny_options.budget = 999;
    // This block asserts the mid-level dispatch candidate reporting; pin off the
    // default-on aggressive post-layout rescue so the candidate shape is stable.
    tiny_options.disable_aggressive_post_layout = true;
    const CompileResult result =
        compile_source(read_text(root / "examples" / "tiny-game.mkpro"), tiny_options);
    require(result.implemented, "compiler examples contract should compile tiny-game.mkpro");
    require(result.diagnostics.empty(), "tiny-game compile should be warning-free");
    require(has_optimization(result, "ephemeral-input-dispatch"),
            "tiny-game should use ephemeral input dispatch");
    require(result.steps.size() <= 105, "tiny-game should stay within the TS step budget");
    require(!result.hex.empty(), "tiny-game should emit non-empty hex");
    const CandidateReport* selected_dispatch =
        find_candidate(result.candidates, "fallthrough-compare-chain");
    require(selected_dispatch != nullptr && selected_dispatch->selected,
            "tiny-game should report the selected fallthrough dispatch candidate");
    require(selected_dispatch->reason.find("key-based dispatch") != std::string::npos,
            "tiny-game dispatch candidate should explain the key-based selection");
    const CandidateReport* rejected_indirect =
        find_candidate(result.rejected_candidates, "indirect-register-flow");
    require(rejected_indirect != nullptr,
            "tiny-game should report rejected indirect-register dispatch");
    require(rejected_indirect->reason.find("key-valued, not address-valued") !=
                std::string::npos,
            "tiny-game rejected dispatch should report the TS reason");
    require(result.optimizer.active > 0, "tiny-game optimizer report should have active entries");
    for (const OptimizerCapabilityReport& capability : result.optimizer.capabilities) {
      require(capability.status != "planned" || !capability.detail.empty(),
              "planned optimizer capability should carry detail");
      require(capability.detail.find("unsafe") == std::string::npos,
              "optimizer capability details should not expose unsafe fields");
    }
  }

  {
    CompileOptions lunar_options;
    lunar_options.analysis = true;
    lunar_options.budget = 999;
    lunar_options.disable_aggressive_post_layout = true;
    const CompileResult result = compile_source(read_text(root / "examples" / "lunar.mkpro"), lunar_options);
    require(result.implemented, "compiler examples contract should compile lunar.mkpro");
    require(result.diagnostics.empty(), "lunar.mkpro compile should be warning-free");
    require(result.listing.find("show __inline_show_") != std::string::npos,
            "lunar.mkpro should use inline show strategies");
    require(result.steps.size() <= 105, "lunar.mkpro should stay within the TS step budget");
    require(has_optimization(result, "stack-current-x-scheduling"),
            "lunar.mkpro should report stack-current-x-scheduling");
    require(capability_status(result, "stack-current-x-scheduling") == "active",
            "stack-current-x-scheduling capability should become active");
  }

  {
    const std::string source = read_text(root / "examples" / "e-94-digits.mkpro");
    const std::regex forbidden{R"((raw|listing|machine|decimal|e_digits))", std::regex_constants::icase};
    require(!std::regex_search(source, forbidden), "e-94-digits should not include forbidden TS directives");
    CompileOptions e94_options;
    e94_options.analysis = true;
    e94_options.budget = 999;
    const CompileResult result = compile_source(source, e94_options);
    require(result.implemented, "compiler examples contract should compile e-94-digits.mkpro");
    require(result.diagnostics.empty(), "e-94-digits compile should be warning-free");
    require(has_optimization(result, "decimal-series-lowering"),
            "e-94-digits should use decimal series lowering");
    const std::string expected_hex =
        trim_newlines(read_text(root / "native" / "oracles" / "examples" / "e-94-digits" / "hex.txt"));
    require(result.hex == expected_hex,
            "e-94-digits hex should match the committed native oracle");
  }

  {
    const std::string source = read_text(root / "examples" / "human.mkpro");
    // This block asserts the rich mid-level optimizer/dispatch reporting for the
    // base lowering (step count, dispatch candidates, capabilities). The default
    // compile now applies the aggressive post-layout indirect-flow rescue
    // (human shrinks 27 -> 23, covered by the golden_listing oracle and the
    // indirect-flow equivalence test), so pin it off here to keep targeting the
    // base lowering structure.
    CompileOptions human_options = baseline_options;
    human_options.disable_aggressive_post_layout = true;
    const CompileResult result = compile_source(source, human_options);
    require(result.implemented, "compiler examples contract should compile human.mkpro");
    require(result.ir.v2, "human.mkpro should report V2 IR");
    require(result.ir.lowered, "human.mkpro should report lowered IR");
    require(result.steps.size() == 27, "human.mkpro should keep the TS step count");
    require(has_optimization(result, "ephemeral-input-dispatch"),
            "human.mkpro should report ephemeral input dispatch");
    require(has_optimization(result, "indirect-incdec-counter"),
            "human.mkpro should report indirect increment/decrement counter lowering");
    require(has_optimization(result, "terminal-loop-screen-elision"),
            "human.mkpro should report terminal loop screen elision");
    require(has_capability(result, "x2-display-register"),
            "human.mkpro should report the x2-display-register optimizer capability");
    require(has_capability(result, "r0-alias-indirect"),
            "human.mkpro should report the r0-alias-indirect optimizer capability");
    require(has_capability(result, "super-dark-dispatch"),
            "human.mkpro should report the super-dark-dispatch optimizer capability");
    require(has_machine_feature(result, "code-data-overlay"),
            "human.mkpro should report code-data-overlay machine feature use");
    require(has_proof(result, "value-ranges"), "human.mkpro should report value-range proofs");
    require(has_proof(result, "code-data-overlay"),
            "human.mkpro should report code-data-overlay final-artifact proof");
    const SizeSelectedOptimizationReport* selected_overlay =
        find_size_selected_optimization(result, "address-code-overlay");
    require(selected_overlay != nullptr && selected_overlay->site == "layout" &&
                selected_overlay->current_steps == static_cast<int>(result.steps.size()) &&
                selected_overlay->baseline_steps == static_cast<int>(result.steps.size()) + 1 &&
                selected_overlay->savings == 1 &&
                selected_overlay->details.contains("estimateKind") &&
                selected_overlay->details.at("estimateKind") ==
                    "exact-selected-address-code-overlay-cells" &&
                selected_overlay->details.contains("overlayCount") &&
                selected_overlay->details.at("overlayCount") == "1" &&
                selected_overlay->details.contains("proofStatus") &&
                selected_overlay->details.at("proofStatus") ==
                    "final-artifact-code-data-overlay-proof" &&
                selected_overlay->details.contains("layoutAction") &&
                selected_overlay->details.at("layoutAction") == "address-code-overlay",
            "human.mkpro size attribution should expose selected address/code overlay savings");
    // The TS oracle surfaces, for human.mkpro, a "numeric-dispatch-residual-chain" optimization
    // label plus "dark-indirect-table" / "super-dark-dispatch" considered-but-rejected dispatch
    // candidates (mirroring selectDispatchCandidate). These are report-only entries; the emitted
    // code stays byte-identical (the golden_listing gate is byte-exact).
    require(has_optimization(result, "numeric-dispatch-residual-chain"),
            "human.mkpro should report the numeric-dispatch-residual-chain dispatch lowering");
    const CandidateReport* rejected_dark_table =
        find_candidate(result.rejected_candidates, "dark-indirect-table");
    require(rejected_dark_table != nullptr,
            "human.mkpro should report the rejected dark-indirect-table dispatch candidate");
    require(rejected_dark_table->reason.find(
                "layout proof did not establish a conflict-free address/data table") !=
                std::string::npos,
            "human.mkpro dark-indirect-table rejection should report the TS layout-proof reason");
    const SizeOpportunityReport* dark_table_opportunity =
        find_size_opportunity(result, "dark-indirect-table");
    require(dark_table_opportunity != nullptr &&
                dark_table_opportunity->details.contains("proofFamily") &&
                dark_table_opportunity->details.at("proofFamily") == "code-data-overlay" &&
                dark_table_opportunity->details.contains("proofFailure") &&
                dark_table_opportunity->details.at("proofFailure") ==
                    "conflict-free-address-data-table-not-proved" &&
                dark_table_opportunity->details.contains("proofDisposition") &&
                dark_table_opportunity->details.at("proofDisposition") ==
                    "needs-code-data-overlay-conflict-proof" &&
                dark_table_opportunity->details.contains("layoutProofScope") &&
                dark_table_opportunity->details.at("layoutProofScope") ==
                    "numeric-dispatch-address-data-table" &&
                dark_table_opportunity->details.contains("layoutProofStatus") &&
                dark_table_opportunity->details.at("layoutProofStatus") ==
                    "missing-conflict-free-table-artifact" &&
                dark_table_opportunity->details.contains("layoutProofRequirement") &&
                dark_table_opportunity->details.at("layoutProofRequirement") ==
                    "address-data-table-conflict-check" &&
                dark_table_opportunity->details.contains("layoutProofRequiredArtifact") &&
                dark_table_opportunity->details.at("layoutProofRequiredArtifact") ==
                    "post-layout-address-data-conflict-map" &&
                dark_table_opportunity->details.contains("layoutProofConflictModel") &&
                dark_table_opportunity->details.at("layoutProofConflictModel") ==
                    "flow-address-cells-vs-case-data-cells" &&
                dark_table_opportunity->details.contains("layoutProofNextAction") &&
                dark_table_opportunity->details.at("layoutProofNextAction") ==
                    "emit-address-data-table-candidate-and-conflict-map" &&
                dark_table_opportunity->details.contains("requiredAction") &&
                dark_table_opportunity->details.at("requiredAction") ==
                    "prove-conflict-free-address-data-table-layout",
            "human.mkpro dark-indirect-table size opportunity should point at the missing "
            "code/data overlay proof instead of a generic inspection action");
    const CandidateReport* rejected_super_dark =
        find_candidate(result.rejected_candidates, "super-dark-dispatch");
    require(rejected_super_dark != nullptr,
            "human.mkpro should report the rejected super-dark-dispatch dispatch candidate");
    require(rejected_super_dark->reason.find(
                "did not place one-command cases at 48..53 with tails at 01..06") !=
                std::string::npos,
            "human.mkpro super-dark-dispatch rejection should report the TS layout-proof reason");
    const SizeOpportunityReport* super_dark_opportunity =
        find_size_opportunity(result, "super-dark-dispatch");
    require(super_dark_opportunity != nullptr &&
                super_dark_opportunity->details.contains("proofFamily") &&
                super_dark_opportunity->details.at("proofFamily") == "super-dark-dispatch" &&
                super_dark_opportunity->details.contains("proofFailure") &&
                super_dark_opportunity->details.at("proofFailure") ==
                    "fa-ff-one-command-case-layout-not-proved" &&
                super_dark_opportunity->details.contains("layoutProofRequirement") &&
                super_dark_opportunity->details.at("layoutProofRequirement") ==
                    "cases-at-48-53-and-tails-at-01-06" &&
                super_dark_opportunity->details.contains("requiredAction") &&
                super_dark_opportunity->details.at("requiredAction") ==
                    "prove-super-dark-fa-ff-case-layout",
            "human.mkpro super-dark-dispatch size opportunity should point at the missing "
            "FA..FF layout proof instead of a generic inspection action");
  }

  {
    const std::string source = read_text(root / "examples" / "99-bottles.mkpro");
    const CompileResult original = compile_source(source, baseline_options);
    const CompileResult renamed =
        compile_source(replace_reference_line(source, "reference renamed_metadata_only"),
                       baseline_options);
    const CompileResult anonymous = compile_source(remove_reference_line(source), baseline_options);

    require(original.implemented && renamed.implemented && anonymous.implemented,
            "reference metadata variants should compile");
    require(original.hex == renamed.hex,
            "renaming reference metadata must not affect emitted bytecode");
    require(original.hex == anonymous.hex,
            "removing reference metadata must not affect emitted bytecode");
    require(original.reference.has_value(), "99-bottles should report reference metadata");
    require(original.reference->name == "bolknote_99_bottles",
            "99-bottles reference name should match TS contract");
    require(original.reference->reference_span == 53,
            "99-bottles reference span should match TS contract");
    require(original.reference->parity != "larger",
            "99-bottles should remain no larger than its reference");
    require(renamed.reference.has_value() &&
                renamed.reference->name == "renamed_metadata_only",
            "renamed reference should be report-only metadata");
    require(warnings_contain(renamed, "was not found under games"),
            "renamed reference should warn about missing source reference");
    require(!anonymous.reference.has_value(), "anonymous source should omit reference report");
  }

  {
    CompileOptions fast_wumpus_options;
    fast_wumpus_options.fast_candidate_search = true;
    const CompileResult result =
        compile_source(read_text(root / "examples" / "wumpus.mkpro"), fast_wumpus_options);
    require(result.implemented, "fast wumpus compile should implement the program");
    require(result.steps.size() <= 105, "fast wumpus compile should fit the MK-61 budget");
    require(has_proof(result, "indirect-flow-targets"),
            "fast wumpus compile should keep indirect-flow proof reporting");
    require(has_optimization(result, "fast-candidate-search"),
            "fast wumpus compile should report fast candidate search");
  }

  {
    const std::string source = read_text(root / "examples" / "labyrinth777.mkpro");
    CompileOptions fast_labyrinth_options;
    fast_labyrinth_options.fast_candidate_search = true;
    const CompileResult result = compile_source(source, fast_labyrinth_options);
    require(result.implemented, "fast labyrinth777 compile should implement the program");
    require(result.diagnostics.empty(), "fast labyrinth777 compile should have no diagnostics");
    require(result.steps.size() <= 105,
            "fast labyrinth777 compile should fit the MK-61 budget");

    // A better primary lowering must not fail this contract merely because it
    // no longer needs the cheap layout rescue. Keep requiring that rescue when
    // the primary really is oversized, and never accept a larger fast result.
    CompileOptions primary_options;
    primary_options.disable_candidate_search = true;
    primary_options.analysis = true;
    primary_options.budget = 999999;
    const CompileResult primary = compile_source(source, primary_options);
    require(primary.implemented && primary.diagnostics.empty(),
            "labyrinth777 primary lowering should be available for the rescue contract");
    require(result.steps.size() <= primary.steps.size(),
            "fast labyrinth777 search should not increase the primary size");
    require(primary.steps.size() <= 105 ||
                has_optimization(result, "call-count-proc-layout") ||
                has_optimization(result, "size-desc-proc-layout") ||
                has_optimization(result, "reverse-proc-layout"),
            "oversized labyrinth777 primary should use a cheap proc-layout rescue");
    require(has_optimization(result, "fast-candidate-search"),
            "fast labyrinth777 compile should report fast candidate search");
  }

  {
    const std::string source = read_text(root / "examples" / "dangerous-loading.mkpro");
    const CompileResult result = compile_source(source, baseline_options);
    require(result.implemented, "dangerous-loading.mkpro should compile");
    require(result.steps.size() == 84,
            "dangerous-loading step count should match the frame-safe native baseline: " +
                std::to_string(result.steps.size()));
    require(result.reference.has_value(), "dangerous-loading should report reference metadata");
    require(result.reference->reference_span == 103,
            "dangerous-loading reference span should match TS contract");
    require(has_optimization(result, "dispatch-default-merge"),
            "dangerous-loading should report dispatch-default-merge");
    require(has_optimization(result, "tail-call-lowering"),
            "dangerous-loading should report tail-call-lowering");
    const CandidateReport* default_merge =
        find_candidate(result.candidates, "dispatch-default-merge");
    require(default_merge != nullptr && default_merge->selected,
            "dispatch-default-merge should be visible as a selected report candidate");
  }

  {
    const std::string compiler_source = read_text(root / "native" / "src" / "core" /
                                                  "compiler.cpp");
    require(compiler_source.find("is_named_example_shape") == std::string::npos,
            "native compiler must not contain named-example bytecode shortcuts");
    require(compiler_source.find("CaveHighlevelBaseline") == std::string::npos,
            "native compiler must not special-case cave-highlevel-baseline bytecode");
    require(compiler_source.find("cave_treasure") == std::string::npos,
            "native compiler must not contain cave_treasure-specific codegen");
  }
}

} // namespace mkpro::tests
