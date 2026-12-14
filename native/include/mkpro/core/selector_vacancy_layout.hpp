#pragma once

#include "mkpro/core/natural_target_component_layout.hpp"

#include <set>

namespace mkpro::core {

// An equal-width, whole-artifact alternative. The original register remains
// a selector in a data split; in a move it becomes a vacant stable selector.
struct SelectorVacancySeed {
  std::vector<MachineItem> items;
  std::vector<PreloadReport> preloads;
  std::optional<std::string> vacant;
  std::optional<std::string> data_moved_to_rf;
  bool split_data_and_selector = false;
  bool moved_temporary = false;
};

// Only after checking the entire direct/indirect register footprint. A
// scratch value with no setup owner needs a must-write proof at every root.
bool temporary_selector_entry_is_dead(
    const std::vector<MachineItem>& items, const PostLayoutControlFlowOptions& control,
    const AuthoritativePostLayoutControlFlow& flow, int reg);

struct SelectorCallLayout {
  std::vector<MachineItem> items;
  std::vector<PreloadReport> preloads;
  bool shared_return = false;
};

bool selector_setup_extension_proved(
    const SetupProgramReport& original, const SetupProgramReport& changed,
    const PreloadReport& word, const CompileOptions& options);

// Shorten a direct call or factor an exact final sum through an existing return.
// The selector word belongs to the final, one-cell-shorter geometry.
std::optional<SelectorCallLayout> pack_vacant_selector_call(
    const SelectorVacancySeed& seed, const AuthoritativePostLayoutControlFlow& flow,
    const PostLayoutControlFlowOptions& control);

// Requires a complete setup environment and a rooted, authoritative CFG.
// Only direct Rf accesses are synthesized, and only under the expanded model.
std::vector<SelectorVacancySeed> prepare_selector_vacancy_layout_seeds(
    const std::vector<MachineItem>& items, const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& flow,
    const PostLayoutControlFlowOptions& control, bool allow_rf,
    const std::set<std::string>& reserved_registers = {});

// Close the new word together with placement and all existing selector
// bindings. A size-neutral result is an intermediate, never a new winner.
NaturalTargetComponentLayoutResult close_selector_vacancy_layout(
    const SelectorVacancySeed& seed, const AuthoritativePostLayoutControlFlow& flow,
    NaturalTargetComponentLayoutOptions options);

} // namespace mkpro::core
