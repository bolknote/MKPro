#include "mkpro/core/natural_target_component_layout.hpp"

#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/detail/cell_provenance.hpp"
#include "mkpro/core/detail/layout_jobs.hpp"
#include "mkpro/core/detail/natural_target_flow_proof_scope.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/indirect_read_observability.hpp"
#include "mkpro/core/late_bound_decimal_selector.hpp"
#include "mkpro/core/layout_gap_capacity_bound.hpp"
#include "mkpro/core/layout_search_artifact.hpp"
#include "mkpro/core/layout_deadline_packing.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/passes/helpers.hpp"
#include "mkpro/core/post_layout_indirect_flow.hpp"
#include "mkpro/core/selector_vacancy_layout.hpp"
#include "mkpro/core/stable_register_value_flow.hpp"
#include "mkpro/core/selector_writeback.hpp"
#include "passes/shared_x2_transfer.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <compare>
#include <deque>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace mkpro::core {

struct NaturalTargetFlowProofCache {
  struct Layout {
    std::size_t signature;
    LayoutSearchArtifact input;
    AuthoritativePostLayoutControlFlow flow;
    NaturalTargetComponentLayoutOptions options;
    NaturalTargetComponentLayoutResult result;
  };
  std::deque<std::shared_ptr<const Layout>> layouts;
  std::mutex mutex;
  std::deque<std::shared_ptr<const void>> completed;
  NaturalTargetFlowProofCacheStats stats;
};

std::shared_ptr<NaturalTargetFlowProofCache> make_natural_target_flow_proof_cache(
    std::size_t capacity) {
  auto result = std::make_shared<NaturalTargetFlowProofCache>();
  result->stats.capacity = capacity;
  return result;
}

NaturalTargetFlowProofCacheStats natural_target_flow_proof_cache_stats(
    const std::shared_ptr<NaturalTargetFlowProofCache>& cache) {
  if (!cache) return {};
  const std::lock_guard lock(cache->mutex);
  auto stats = cache->stats;
  stats.resident_entries = cache->completed.size();
  return stats;
}

namespace {

constexpr int kStopOpcode = 0x50;
constexpr int kErrorStopOpcode = 0x29;
constexpr int kJumpOpcode = 0x51;
constexpr int kReturnOpcode = 0x52;
constexpr int kCallOpcode = 0x53;
constexpr int kFractionalPartOpcode = 0x35;

bool is_number_entry_opcode(int opcode) {
  return opcode >= 0x00 && opcode <= 0x0c;
}

constexpr std::array<std::string_view, 15> kRegisterNames = {
    "0", "1", "2", "3", "4", "5", "6", "7",
    "8", "9", "a", "b", "c", "d", "e",
};

struct ArtifactIndex {
  std::vector<int> item_addresses;
  std::map<int, std::size_t> cell_items;
  std::map<std::string, int> label_addresses;
  int cells = 0;
};

struct BoundedTarget {
  std::size_t origin = 0;
  int maximum_address = 99;
};

// Layout branches copy geometry frequently, but command payloads (including
// proof metadata) do not change when a segment is split or reordered. Keep
// those payloads immutable and shared. A command rewrite replaces this value
// with a newly owned payload; it cannot mutate a sibling search branch.
class SharedLayoutItem {
public:
  SharedLayoutItem() : SharedLayoutItem(MachineItem{}) {}
  SharedLayoutItem(MachineItem item)
      : item_(std::make_shared<const MachineItem>(std::move(item))) {}

  operator const MachineItem&() const { return *item_; }
  const MachineItem* operator->() const { return item_.get(); }

private:
  std::shared_ptr<const MachineItem> item_;
};

struct OwnedItem {
  SharedLayoutItem item;
  std::size_t origin = 0;
};

struct Cell {
  std::vector<OwnedItem> labels;
  OwnedItem value;
};

struct Segment {
  std::size_t ordinal = 0;
  std::vector<Cell> cells;
};

struct DirectReference {
  std::size_t command = 0;
  std::size_t operand = 0;
  std::size_t target = 0;
  std::optional<int> preserved_formal_opcode;
};

struct DirectFlowSite {
  std::size_t command = 0;
  std::size_t operand = 0;
  std::size_t target = 0;
  int direct_opcode = -1;
};

struct SelectorCandidate {
  int register_index = -1;
  std::string register_name;
  NaturalTargetSelectorOrigin origin = NaturalTargetSelectorOrigin::ExistingPreload;
  std::optional<std::string> value;
  int fixed_target = -1;
  bool rebindable_address = false;
  bool rebindable_fractional_projection = false;
  std::optional<std::string> rebindable_natural_fractional_prefix;
  bool rebindable_late_bound_decimal_charge = false;
  int displaced_flow_uses = 0;
};

bool selector_is_flexible(const SelectorCandidate& selector) {
  return selector.rebindable_address ||
         selector.rebindable_fractional_projection ||
         selector.rebindable_natural_fractional_prefix.has_value() ||
         selector.rebindable_late_bound_decimal_charge;
}

struct NaturalTargetAnchorCandidate {
  SelectorCandidate selector;
  std::size_t target_origin = 0;
  int flow_sites = 0;
  int displaced_flow_uses = 0;
  bool via_trampoline = false;
  int split_prefix_cells = 0;
  std::optional<std::string> runtime_target_label;
};

constexpr std::string_view kLateSelectorStoreRole =
    "late-decimal-selector-store";
constexpr std::string_view kLateSelectorRegisterRolePrefix =
    "late-decimal-selector-register:";
constexpr std::string_view kLateSelectorHighRolePrefix =
    "late-decimal-selector-high:";
constexpr std::string_view kLateSelectorLowRolePrefix =
    "late-decimal-selector-low:";

bool role_starts_with(std::string_view value, std::string_view prefix) {
  return value.size() >= prefix.size() &&
         value.substr(0, prefix.size()) == prefix;
}

bool has_role(const MachineItem& item, std::string_view wanted) {
  return std::any_of(item.roles.begin(), item.roles.end(),
                     [&](const std::string& role) { return role == wanted; });
}

std::string late_selector_register_role(std::string_view register_name_value) {
  return std::string(kLateSelectorRegisterRolePrefix) +
         std::string(register_name_value);
}

bool has_late_selector_register_role(const MachineItem& item,
                                     std::string_view register_name_value) {
  return has_role(item, late_selector_register_role(register_name_value));
}

struct TransparentTrampoline {
  int selector_register = -1;
  std::size_t command_origin = 0;
  std::size_t operand_origin = 0;
  std::size_t target_origin = 0;
};

struct TransparentSplitBridge {
  std::size_t command_origin = 0;
  std::optional<std::size_t> operand_origin;
  std::size_t target_origin = 0;
  int selector_register = -1;
  bool reuses_existing_command = false;
};

struct TransparentFallthroughJumpFold {
  std::size_t command_origin = 0;
  std::optional<std::size_t> operand_origin;
  std::size_t target_origin = 0;
};

int fallthrough_jump_fold_removed_cells(
    const TransparentFallthroughJumpFold& fold) {
  return fold.operand_origin.has_value() ? 2 : 1;
}

struct SplitBridgeDonor {
  std::size_t command_origin = 0;
  std::size_t target_origin = 0;
  int selector_register = -1;
};

struct NaturalTargetPlacement {
  std::size_t target_segment = 0;
  int target_offset = 0;
  int natural_target = -1;
  int selector_register = -1;
  int maximum_address = std::numeric_limits<int>::max();
};

struct NaturalTargetLayoutOrder {
  std::vector<std::size_t> segments;
  std::map<std::size_t, int> padding_before_segment;
  int padding_cells = 0;
};

struct DisplacedIndirectFlowRewrite {
  std::size_t command_origin = 0;
  std::size_t operand_origin = 0;
  std::size_t target_origin = 0;
  int direct_opcode = -1;
};

struct CandidateArtifact {
  std::vector<MachineItem> items;
  std::vector<PreloadReport> preloads;
  std::map<std::size_t, std::size_t> new_item_by_origin;
  NaturalTargetComponentLayoutPlan plan;
};

std::optional<std::pair<std::size_t, int>> locate_origin(
    const std::vector<Segment>& segments, std::size_t origin);

std::optional<std::size_t> physical_target_origin(
    const NaturalTargetAnchorCandidate& anchor,
    const std::vector<TransparentTrampoline>& trampolines) {
  if (!anchor.via_trampoline)
    return anchor.target_origin;
  const auto trampoline = std::find_if(
      trampolines.begin(), trampolines.end(), [&](const TransparentTrampoline& candidate) {
        return candidate.selector_register == anchor.selector.register_index &&
               candidate.target_origin == anchor.target_origin;
      });
  return trampoline == trampolines.end()
             ? std::nullopt
             : std::optional<std::size_t>(trampoline->command_origin);
}

enum class TraceEdgeKind {
  Next,
  Taken,
  Fallthrough,
  Call,
  Resume,
};

struct TraceState {
  std::size_t command = 0;
  detail::InlineProofRow<std::size_t, 5> returns;
  // Logical and official linear PCs share one class; side counters and
  // return frames retain their distinct hardware successor domains.
  int counter_domain = 0;
  detail::InlineProofRow<int, 5> return_domains;
  auto operator<=>(const TraceState&) const = default;
};

struct TraceEdge {
  TraceEdgeKind kind = TraceEdgeKind::Next;
  TraceState target;
  auto operator<=>(const TraceEdge&) const = default;
};

using TraceGraph = std::map<TraceState, std::vector<TraceEdge>>;

void add_reason(NaturalTargetComponentLayoutPlan& plan, std::string reason) {
  if (std::find(plan.reasons.begin(), plan.reasons.end(), reason) == plan.reasons.end())
    plan.reasons.push_back(std::move(reason));
}

bool is_indirect_flow(int opcode) {
  const int family = opcode & 0xf0;
  return family == 0x70 || family == 0x80 || family == 0x90 || family == 0xa0 ||
         family == 0xc0 || family == 0xe0;
}

bool is_indirect_call(int opcode) {
  return (opcode & 0xf0) == 0xa0;
}

bool is_indirect_conditional(int opcode) {
  const int family = opcode & 0xf0;
  return family == 0x70 || family == 0x90 || family == 0xc0 || family == 0xe0;
}

bool is_indirect_memory(int opcode) {
  const int family = opcode & 0xf0;
  return family == 0xb0 || family == 0xd0;
}

bool is_direct_conditional(int opcode) {
  return opcode >= 0x57 && opcode <= 0x5e;
}

std::optional<int> direct_opcode_for_indirect_flow(int opcode) {
  switch (opcode & 0xf0) {
  case 0x70:
    return 0x57;
  case 0x80:
    return kJumpOpcode;
  case 0x90:
    return 0x59;
  case 0xa0:
    return kCallOpcode;
  case 0xc0:
    return 0x5c;
  case 0xe0:
    return 0x5e;
  default:
    return std::nullopt;
  }
}

std::optional<int> indirect_family_for_direct_flow(int opcode) {
  switch (opcode) {
  case 0x57:
    return 0x70;
  case kJumpOpcode:
    return 0x80;
  case 0x59:
    return 0x90;
  case kCallOpcode:
    return 0xa0;
  case 0x5c:
    return 0xc0;
  case 0x5e:
    return 0xe0;
  default:
    return std::nullopt;
  }
}

bool takes_address(const MachineItem& item) {
  return item.kind == MachineItemKind::Op && item.opcode >= 0 && item.opcode <= 0xff &&
         opcode_by_code(item.opcode).takes_address;
}

int encoded_register(int opcode) {
  const int low = opcode & 0x0f;
  return low == 0x0f ? 0 : low;
}

std::string register_name(int index) {
  if (index < 0 || index >= static_cast<int>(kRegisterNames.size()))
    return {};
  return std::string(kRegisterNames.at(static_cast<std::size_t>(index)));
}

ArtifactIndex index_artifact(const std::vector<MachineItem>& items) {
  ArtifactIndex index;
  index.item_addresses.resize(items.size(), 0);
  int address = 0;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    index.item_addresses.at(item_index) = address;
    if (item.kind == MachineItemKind::Label) {
      index.label_addresses.emplace(item.name, address);
      continue;
    }
    index.cell_items.emplace(address, item_index);
    ++address;
  }
  index.cells = address;
  return index;
}

std::optional<std::size_t> next_cell_item(const std::vector<MachineItem>& items,
                                          std::size_t after) {
  for (++after; after < items.size(); ++after) {
    if (items.at(after).kind != MachineItemKind::Label)
      return after;
  }
  return std::nullopt;
}

std::optional<std::size_t> command_at_address(const std::vector<MachineItem>& items,
                                              const ArtifactIndex& index, int address) {
  const auto found = index.cell_items.find(address);
  if (found == index.cell_items.end() || items.at(found->second).kind != MachineItemKind::Op)
    return std::nullopt;
  return found->second;
}

std::optional<int> direct_target_address(const MachineItem& operand,
                                         const ArtifactIndex& index,
                                         AddressSpaceModel model) {
  if (operand.kind != MachineItemKind::Address)
    return std::nullopt;
  const std::string* label = std::get_if<std::string>(&operand.target);
  if (label != nullptr) {
    // A resolved over-window label carries a wrapped formal opcode for listing
    // purposes. The label is the authoritative command identity; the wrapped
    // byte cannot denote its current physical address. Still fail closed when
    // that byte carries a genuine multi-command/extra formal contract.
    if (operand.formal_opcode.has_value()) {
      try {
        const FormalAddressInfo formal = formal_address_info(*operand.formal_opcode, model);
        if (formal.kind == FormalAddressKind::SuperDark || formal.one_command ||
            formal.extra.has_value()) {
          return std::nullopt;
        }
      } catch (const std::exception&) {
        return std::nullopt;
      }
    }
    const auto found = index.label_addresses.find(*label);
    return found == index.label_addresses.end() ? std::nullopt
                                                 : std::optional<int>(found->second);
  }
  if (operand.formal_opcode.has_value()) {
    try {
      const FormalAddressInfo formal = formal_address_info(*operand.formal_opcode, model);
      if (formal.kind == FormalAddressKind::SuperDark || formal.one_command ||
          formal.extra.has_value()) {
        return std::nullopt;
      }
      return formal.actual;
    } catch (const std::exception&) {
      return std::nullopt;
    }
  }
  if (const int* target = std::get_if<int>(&operand.target))
    return *target;
  return std::nullopt;
}

struct OverflowTargetNormalization {
  std::vector<MachineItem> items;
  bool changed = false;
};

std::optional<OverflowTargetNormalization> normalize_overflow_formals(
    const std::vector<MachineItem>& items, AddressSpaceModel model) {
  OverflowTargetNormalization normalized{.items = items};
  const ArtifactIndex index = index_artifact(items);
  const int official_last = official_program_last_address(model);
  for (MachineItem& item : normalized.items) {
    if (item.kind != MachineItemKind::Address || !item.formal_opcode.has_value())
      continue;
    std::optional<int> intended_target;
    if (const std::string* label = std::get_if<std::string>(&item.target)) {
      const auto target = index.label_addresses.find(*label);
      if (target == index.label_addresses.end())
        return std::nullopt;
      intended_target = target->second;
    } else if (const int* target = std::get_if<int>(&item.target)) {
      intended_target = *target;
    }
    if (!intended_target.has_value())
      continue;
    if (*intended_target <= official_last) {
      if (std::holds_alternative<int>(item.target) && !item.raw && item.roles.empty()) {
        // An explicit numeric operand keeps its exact hardware byte. Its
        // numeric presentation can predate a helper rewrite; do not turn
        // that obsolete number into a different symbolic command identity.
        // Over-window logical targets are handled separately below.
        try {
          const auto physical = formal_address_info(*item.formal_opcode, model).actual;
          if (physical != *intended_target) {
            item.target = physical;
            normalized.changed = true;
          }
        } catch (const std::exception&) {
          return std::nullopt;
        }
      }
      // An ordinary encoded operand is only a cache when its target is a
      // symbolic command identity. A preceding erasure or block move may have
      // changed the label's address. Keeping the old byte would silently turn
      // it into a different command (and freeze that wrong target in layout).
      // Explicit numeric operands, raw/dual-use cells and side-space aliases
      // retain their separate physical-address contract.
      if (std::holds_alternative<std::string>(item.target) && !item.raw &&
          item.roles.empty()) {
        try {
          if (formal_address_info(*item.formal_opcode, model).kind ==
              FormalAddressKind::Official) {
            item.formal_opcode.reset();
            normalized.changed = true;
          }
        } catch (const std::exception&) {
          return std::nullopt;
        }
      }
      continue;
    }
    if (item.raw || !item.roles.empty())
      return std::nullopt;
    try {
      const FormalAddressInfo formal = formal_address_info(*item.formal_opcode, model);
      if (formal.kind == FormalAddressKind::SuperDark || formal.one_command ||
          formal.extra.has_value()) {
        return std::nullopt;
      }
      // A real side counter retains its own fetch/return contract even when
      // its symbolic label is temporarily outside the physical window. Only
      // an ordinary address byte is a discardable resolver cache.
      if (formal.kind != FormalAddressKind::Official) continue;
    } catch (const std::exception&) {
      return std::nullopt;
    }
    // The byte is only the resolver's wrapped representation of an invalid
    // over-window address. Preserve the authoritative label identity for the
    // size-rescue proof; every surviving address is rebound after layout.
    item.formal_opcode.reset();
    normalized.changed = true;
  }
  return normalized;
}

std::optional<std::vector<DirectReference>> collect_direct_references(
    const std::vector<MachineItem>& items, const ArtifactIndex& index,
    AddressSpaceModel model, bool allow_descriptive_origins = false) {
  std::vector<DirectReference> result;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    if (!takes_address(items.at(item_index)))
      continue;
    const std::optional<std::size_t> operand = next_cell_item(items, item_index);
    if (!operand.has_value() || items.at(*operand).kind != MachineItemKind::Address)
      return std::nullopt;
    // Raw/role-bearing operands have an opaque secondary contract. Ordinary
    // formal operands are still admissible: direct_target_address below
    // decodes them and rejects super-dark, one-command, and extra-semantics
    // forms before this pass reasons about command identity. This matters for
    // over-window helpers that can become official only after component layout.
    const auto& roles = items.at(*operand).roles;
    if (items.at(*operand).raw || (!roles.empty() && (!allow_descriptive_origins ||
        !std::all_of(roles.begin(), roles.end(), detail::is_cell_origin_provenance)))) {
      return std::nullopt;
    }
    const std::optional<int> address = direct_target_address(items.at(*operand), index, model);
    if (!address.has_value())
      return std::nullopt;
    const std::optional<std::size_t> target = command_at_address(items, index, *address);
    if (!target.has_value())
      return std::nullopt;
    std::optional<int> preserved;
    if (items[*operand].formal_opcode) {
      const auto formal = formal_address_info(*items[*operand].formal_opcode, model);
      if (formal.kind != FormalAddressKind::Official) {
        if (formal.actual != *address) return std::nullopt;
        preserved = items[*operand].formal_opcode;
      }
    }
    result.push_back(DirectReference{
        .command = item_index,
        .operand = *operand,
        .target = *target,
        .preserved_formal_opcode = preserved,
    });
  }
  return result;
}

std::vector<DirectFlowSite> shortenable_direct_flows(
    const std::vector<DirectReference>& references,
    const std::vector<MachineItem>& items) {
  std::vector<DirectFlowSite> result;
  for (const DirectReference& reference : references) {
    const int opcode = items.at(reference.command).opcode;
    if (reference.preserved_formal_opcode ||
        !indirect_family_for_direct_flow(opcode).has_value())
      continue;
    result.push_back(DirectFlowSite{
        .command = reference.command,
        .operand = reference.operand,
        .target = reference.target,
        .direct_opcode = opcode,
    });
  }
  return result;
}

std::optional<std::vector<Cell>> make_cells(const std::vector<MachineItem>& items) {
  std::vector<Cell> cells;
  std::vector<OwnedItem> labels;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    OwnedItem owned{.item = items.at(item_index), .origin = item_index};
    if (owned.item->kind == MachineItemKind::Label) {
      labels.push_back(std::move(owned));
      continue;
    }
    cells.push_back(Cell{
        .labels = std::move(labels),
        .value = std::move(owned),
    });
    labels.clear();
  }
  if (!labels.empty())
    return std::nullopt;
  return cells;
}

bool safe_cut_after(const std::vector<Cell>& cells, std::size_t cell_index) {
  const MachineItem& item = cells.at(cell_index).value.item;
  if (item.kind == MachineItemKind::Address) {
    if (cell_index == 0)
      return false;
    const MachineItem& command = cells.at(cell_index - 1).value.item;
    return command.kind == MachineItemKind::Op && command.opcode == kJumpOpcode;
  }
  if (item.kind != MachineItemKind::Op)
    return false;
  if (item.opcode == kReturnOpcode)
    return true;
  if (item.opcode == kStopOpcode || item.opcode == kErrorStopOpcode)
    return item.stop_disposition == StopDisposition::Terminal;
  return (item.opcode & 0xf0) == 0x80;
}

bool splits_late_decimal_selector_pair(const std::vector<Cell>& cells,
                                       std::size_t prefix_cells) {
  if (prefix_cells == 0U || prefix_cells >= cells.size())
    return false;
  constexpr std::string_view kHighPrefix = "late-decimal-selector-high:";
  constexpr std::string_view kLowPrefix = "late-decimal-selector-low:";
  const MachineItem& before = cells.at(prefix_cells - 1U).value.item;
  const MachineItem& after = cells.at(prefix_cells).value.item;
  for (const CellRole& role : before.roles) {
    if (!role.starts_with(kHighPrefix) || role.size() == kHighPrefix.size())
      continue;
    const std::string_view target(role.data() + kHighPrefix.size(),
                                  role.size() - kHighPrefix.size());
    const std::string expected = std::string(kLowPrefix) + std::string(target);
    if (std::find(after.roles.begin(), after.roles.end(), expected) !=
        after.roles.end()) {
      return true;
    }
  }
  return false;
}

bool direct_store_closes_digit_entry(const MachineItem& predecessor,
                                     const MachineItem& target_entry) {
  // The common direct store consumes identical X and closes digit entry
  // before any subsequent observer. The same fact permits both insertion
  // and removal of a stack/X2-preserving flow boundary.
  return predecessor.kind == MachineItemKind::Op && predecessor.opcode >= 0x00 &&
      predecessor.opcode <= 0x09 && !predecessor.raw &&
      !predecessor.manual_interaction.has_value() &&
      target_entry.kind == MachineItemKind::Op && target_entry.opcode >= 0x40 &&
      target_entry.opcode <= 0x4e && !target_entry.raw &&
      !target_entry.manual_interaction.has_value() &&
      opcode_by_code(target_entry.opcode).stack_effect == StackEffect::Preserves &&
      opcode_by_code(target_entry.opcode).x2_effect == X2Effect::Preserves;
}

bool split_segment_boundary_is_safe(
    const std::vector<Segment>& segments, std::size_t segment_index,
    std::size_t prefix_cells, int selector_register = -1) {
  if (segment_index >= segments.size() || prefix_cells == 0U ||
      prefix_cells >= segments.at(segment_index).cells.size() ||
      segments.at(segment_index).cells.at(prefix_cells).value.item->kind ==
          MachineItemKind::Address ||
      splits_late_decimal_selector_pair(segments.at(segment_index).cells,
                                        prefix_cells) ||
      safe_cut_after(segments.at(segment_index).cells, prefix_cells - 1U) ||
      selector_register > 14) {
    return false;
  }
  const MachineItem& before =
      segments.at(segment_index).cells.at(prefix_cells - 1U).value.item;
  const MachineItem& after =
      segments.at(segment_index).cells.at(prefix_cells).value.item;
  // A jump preserves numeric X/X2 but closes the entry/inhibit state. That
  // is not transparent inside a mantissa/exponent or after B-up. An adjacent
  // decimal/sign/exponent restore also depends on the preceding command's
  // entry state, not just on its nominal stack and X2 effects.
  if ((before.kind == MachineItemKind::Op &&
       ((is_number_entry_opcode(before.opcode) &&
         !direct_store_closes_digit_entry(before, after)) ||
        before.opcode == 0x0e)) ||
      (after.opcode >= 0x0a && after.opcode <= 0x0c)) {
    return false;
  }
  return true;
}

bool split_segment_with_bridge(
    std::vector<Segment>& segments, std::size_t segment_index,
    std::size_t prefix_cells, std::size_t command_origin,
    std::size_t operand_origin, TransparentSplitBridge& bridge,
    int selector_register = -1,
    std::optional<Cell> donated_command = std::nullopt) {
  if (!split_segment_boundary_is_safe(
          segments, segment_index, prefix_cells, selector_register))
    return false;
  const int bridge_opcode =
      selector_register >= 0 ? 0x80 + selector_register : kJumpOpcode;
  if (donated_command.has_value() &&
      (selector_register < 0 ||
       donated_command->value.item->kind != MachineItemKind::Op ||
       donated_command->value.item->opcode != bridge_opcode ||
       donated_command->value.item->manual_interaction.has_value())) {
    return false;
  }

  Segment suffix;
  suffix.ordinal = segments.size();
  Segment& prefix = segments.at(segment_index);
  suffix.cells.reserve(prefix.cells.size() - prefix_cells);
  for (std::size_t cell = prefix_cells; cell < prefix.cells.size(); ++cell)
    suffix.cells.push_back(std::move(prefix.cells.at(cell)));
  prefix.cells.resize(prefix_cells);
  if (suffix.cells.empty())
    return false;
  bridge = TransparentSplitBridge{
      .command_origin = donated_command.has_value()
                            ? donated_command->value.origin
                            : command_origin,
      .operand_origin = selector_register >= 0
                            ? std::nullopt
                            : std::optional<std::size_t>(operand_origin),
      .target_origin = suffix.cells.front().value.origin,
      .selector_register = selector_register,
      .reuses_existing_command = donated_command.has_value(),
  };
  if (donated_command.has_value()) {
    prefix.cells.push_back(std::move(*donated_command));
  } else {
    prefix.cells.push_back(Cell{
        .value = OwnedItem{
            .item = MachineItem::op(bridge_opcode, opcode_by_code(bridge_opcode).name),
            .origin = bridge.command_origin,
        },
    });
  }
  if (bridge.operand_origin.has_value()) {
    prefix.cells.push_back(Cell{
        .value = OwnedItem{
            .item = MachineItem::address(static_cast<int>(bridge.target_origin)),
            .origin = *bridge.operand_origin,
        },
    });
  }
  segments.push_back(std::move(suffix));
  return true;
}

int split_bridge_cells(const TransparentSplitBridge& bridge) {
  if (bridge.reuses_existing_command)
    return 0;
  return bridge.selector_register >= 0 ? 1 : 2;
}

int split_bridge_cells(const std::vector<TransparentSplitBridge>& bridges) {
  return std::accumulate(bridges.begin(), bridges.end(), 0,
                         [](int cells, const TransparentSplitBridge& bridge) {
                           return cells + split_bridge_cells(bridge);
                         });
}

std::vector<Segment> make_segments(std::vector<Cell> cells) {
  // An address cell is classified together with its preceding command.
  // Compute all boundaries before moving either payload into a segment.
  std::vector<bool> cuts;
  cuts.reserve(cells.size());
  for (std::size_t index = 0; index < cells.size(); ++index)
    cuts.push_back(safe_cut_after(cells, index));
  std::vector<Segment> segments;
  Segment current;
  current.ordinal = 0;
  for (std::size_t cell_index = 0; cell_index < cells.size(); ++cell_index) {
    const bool cut = cuts.at(cell_index);
    current.cells.push_back(std::move(cells.at(cell_index)));
    if (!cut && cell_index + 1U < cells.size())
      continue;
    segments.push_back(std::move(current));
    current = Segment{};
    current.ordinal = segments.size();
  }
  if (!current.cells.empty())
    segments.push_back(std::move(current));
  return segments;
}

bool apply_transparent_segment_splits(
    std::vector<Segment>& segments,
    const std::vector<NaturalTargetAnchorCandidate>& anchors,
    std::size_t& next_synthetic_origin,
    std::vector<TransparentSplitBridge>& bridges,
    std::string* failure_reason = nullptr) {
  const auto fail = [&](std::string reason) {
    if (failure_reason != nullptr)
      *failure_reason = std::move(reason);
    return false;
  };
  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    if (anchor.split_prefix_cells <= 0)
      continue;
    const std::optional<std::pair<std::size_t, int>> location =
        locate_origin(segments, anchor.target_origin);
    if (!location.has_value())
      return fail("split target origin is absent");
    const std::size_t segment_index = location->first;
    if (location->second != 0)
      return fail("split target is not at the start of its fallthrough segment");
    const std::size_t prefix_cells =
        static_cast<std::size_t>(anchor.split_prefix_cells);
    for (const NaturalTargetAnchorCandidate& other : anchors) {
      if (other.target_origin == anchor.target_origin)
        continue;
      const auto other_location = locate_origin(segments, other.target_origin);
      if (other_location.has_value() && other_location->first == segment_index)
        return fail("another natural target shares the split segment");
    }
    const Segment& segment = segments.at(segment_index);
    if (prefix_cells >= segment.cells.size())
      return fail("split prefix reaches or exceeds the fallthrough segment");
    if (segment.cells.at(prefix_cells).value.item->kind ==
        MachineItemKind::Address) {
      return fail("split boundary would detach an address operand");
    }
    if (safe_cut_after(segment.cells, prefix_cells - 1U))
      return fail("split boundary is already fallthrough-closed");

    TransparentSplitBridge bridge;
    if (!split_segment_with_bridge(
            segments, segment_index, prefix_cells, next_synthetic_origin,
            next_synthetic_origin + 1U, bridge)) {
      return fail("split bridge construction rejected the boundary");
    }
    next_synthetic_origin += 2U;
    bridges.push_back(bridge);
  }
  return true;
}

int segment_cells(const Segment& segment) {
  return static_cast<int>(segment.cells.size());
}

std::optional<std::pair<std::size_t, int>> locate_origin(
    const std::vector<Segment>& segments, std::size_t origin) {
  for (std::size_t segment_index = 0; segment_index < segments.size(); ++segment_index) {
    int offset = 0;
    for (const Cell& cell : segments.at(segment_index).cells) {
      if (cell.value.origin == origin)
        return std::pair{segment_index, offset};
      ++offset;
    }
  }
  return std::nullopt;
}

std::optional<std::size_t> main_origin(
    const AuthoritativePostLayoutControlFlow& control_flow) {
  std::optional<std::size_t> result;
  for (const PostLayoutExternalEntryState& entry : control_flow.external_entries) {
    if (entry.kind != ExternalEntryKind::Main)
      continue;
    if (result.has_value())
      return std::nullopt;
    result = entry.entry.item_index;
  }
  return result;
}

bool empty_return_may_be_observed(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow);

bool apply_transparent_fallthrough_jump_fold(
    const std::vector<MachineItem>& original_items,
    std::vector<Segment>& segments,
    const TransparentFallthroughJumpFold& requested,
    const std::vector<DirectReference>& references,
    const AuthoritativePostLayoutControlFlow& control_flow,
    std::size_t main_command_origin, std::string* failure_reason = nullptr,
    bool allow_unreferenced_labels = false) {
  const auto fail = [&](std::string reason) {
    if (failure_reason != nullptr)
      *failure_reason = std::move(reason);
    return false;
  };
  const auto source = locate_origin(segments, requested.command_origin);
  const std::optional<std::pair<std::size_t, int>> operand =
      requested.operand_origin.has_value()
          ? locate_origin(segments, *requested.operand_origin)
          : std::nullopt;
  const auto target = locate_origin(segments, requested.target_origin);
  const auto main = locate_origin(segments, main_command_origin);
  if (!source.has_value() ||
      (requested.operand_origin.has_value() && !operand.has_value()) ||
      !target.has_value() || !main.has_value()) {
    return fail("jump-fold component identity was lost during flow conversion: source=" +
                std::to_string(source.has_value()) + " operand=" +
                std::to_string(!requested.operand_origin.has_value() ||
                               operand.has_value()) + " target=" +
                std::to_string(target.has_value()) + " main=" +
                std::to_string(main.has_value()));
  }
  if ((operand.has_value() && source->first != operand->first) ||
      source->first == target->first ||
      target->first == main->first || target->second != 0) {
    return fail("jump-fold target is not a distinct movable component root");
  }
  const Segment& source_segment = segments.at(source->first);
  const bool source_is_terminal = operand.has_value()
                                      ? source->second >= 0 &&
                                            operand->second == source->second + 1 &&
                                            static_cast<std::size_t>(operand->second + 1) ==
                                                source_segment.cells.size()
                                      : source->second >= 0 &&
                                            static_cast<std::size_t>(source->second + 1) ==
                                                source_segment.cells.size();
  if (!source_is_terminal) {
    return fail("jump-fold pair does not terminate its fallthrough component");
  }
  // BP closes number entry. Usually its predecessor must have closed it
  // already. There is also a local postdominating proof: after a digit, an
  // ordinary direct store at the target consumes exactly the same X and
  // closes entry itself before any later command can observe entry state.
  // Do not generalize this to recalls, arbitrary unary commands, opaque
  // stores, or operator-interaction anchors merely because they end entry.
  if (source->second == 0) {
    return fail("jump-fold source has no local number-entry-closing predecessor");
  }
  const MachineItem& predecessor =
      source_segment.cells.at(static_cast<std::size_t>(source->second - 1))
          .value.item;
  const MachineItem& target_entry =
      segments.at(target->first).cells.at(static_cast<std::size_t>(target->second)).value.item;
  const bool target_store_closes_digit_entry =
      direct_store_closes_digit_entry(predecessor, target_entry);
  if (predecessor.kind != MachineItemKind::Op ||
      predecessor.opcode == 0x0e ||
      (target_entry.opcode >= 0x0a && target_entry.opcode <= 0x0c) ||
      (is_number_entry_opcode(predecessor.opcode) && !target_store_closes_digit_entry)) {
    return fail("jump-fold would remove an observable number-entry boundary");
  }
  const Cell& command_cell =
      source_segment.cells.at(static_cast<std::size_t>(source->second));
  const MachineItem& command = command_cell.value.item;
  const OpcodeInfo& jump = opcode_by_code(command.opcode);
  const bool direct_jump = requested.operand_origin.has_value();
  const bool stable_indirect_jump =
      !direct_jump && command.opcode >= 0x87 && command.opcode <= 0x8e;
  const bool operand_is_transparent = !operand.has_value() ||
      (source_segment.cells.at(static_cast<std::size_t>(operand->second))
               .labels.empty() &&
       source_segment.cells.at(static_cast<std::size_t>(operand->second))
               .value.item->kind == MachineItemKind::Address &&
       !source_segment.cells.at(static_cast<std::size_t>(operand->second))
            .value.item->raw &&
       !source_segment.cells.at(static_cast<std::size_t>(operand->second))
            .value.item->manual_interaction.has_value() &&
       source_segment.cells.at(static_cast<std::size_t>(operand->second))
            .value.item->roles.empty());
  // These roles record why lowering emitted a call/tail call. They do not
  // pin an address or expose a machine action. Removing the jump still
  // requires the independent entry-mode, write-back, complete trace and
  // return-context proofs below; provenance never supplies those facts.
  const bool call_provenance_only = std::all_of(
      command.roles.begin(), command.roles.end(), [](const CellRole& role) {
        return role == "statement-proc-call" || role == "x-argument-call" ||
               role == "empty-return-startup-tail-call";
      });
  // A zero-width annotation does not make this jump an executable entry.
  // Keep its identity, but require all real references and externally
  // admitted entries to pass the same closed-world checks below. Protected
  // labels remain barriers even when no current branch names them.
  const bool transparent_labels =
      (command_cell.labels.empty() || allow_unreferenced_labels) && std::all_of(
      command_cell.labels.begin(), command_cell.labels.end(), [](const OwnedItem& owned) {
        const MachineItem& label = owned.item;
        return label.kind == MachineItemKind::Label && !label.raw &&
               label.roles.empty() && !label.manual_interaction &&
               !label.procedure_boundary && !label.formal_opcode;
      });
  if (!transparent_labels || !operand_is_transparent ||
      command.kind != MachineItemKind::Op ||
      (!direct_jump && !stable_indirect_jump) ||
      (direct_jump && command.opcode != kJumpOpcode) ||
      command.raw || command.manual_interaction.has_value() ||
      !call_provenance_only ||
      jump.stack_effect != StackEffect::Preserves ||
      jump.x2_effect != X2Effect::Preserves) {
    return fail("jump-fold source is not an unlabelled transparent БП flow"
                " (command-labels=" +
                std::to_string(command_cell.labels.size()) +
                ", command-roles=" + std::to_string(command.roles.size()) +
                ", command-raw=" + std::to_string(command.raw) +
                ", direct=" + std::to_string(direct_jump) + ")");
  }

  const auto removed_identity = [&](std::size_t item_index) {
    return item_index == requested.command_origin ||
           (requested.operand_origin.has_value() &&
            item_index == *requested.operand_origin);
  };
  for (const DirectReference& reference : references) {
    if (removed_identity(reference.target))
      return fail("jump-fold pair is itself a direct-flow target");
  }
  for (const auto& [flow_command, targets] : control_flow.indirect_flow_targets) {
    (void)flow_command;
    if (std::any_of(targets.begin(), targets.end(), [&](const auto& identity) {
          return removed_identity(identity.item_index);
        })) {
      return fail("jump-fold pair is itself an indirect-flow target");
    }
  }
  for (const PostLayoutExternalEntryState& entry : control_flow.external_entries) {
    if (removed_identity(entry.entry.item_index) ||
        std::any_of(entry.return_stack.begin(), entry.return_stack.end(),
                    [&](const auto& identity) {
                      return removed_identity(identity.item_index);
                    })) {
      return fail("jump-fold pair is an external entry or return continuation");
    }
  }
  if (control_flow.empty_return_target.has_value() &&
      removed_identity(control_flow.empty_return_target->item_index) &&
      empty_return_may_be_observed(original_items, control_flow)) {
    return fail("jump-fold pair is the empty-return target");
  }

  const auto transported_labels = command_cell.labels;
  Segment merged = std::move(segments.at(source->first));
  merged.cells.resize(merged.cells.size() - (direct_jump ? 2U : 1U));
  Segment& target_segment = segments.at(target->first);
  target_segment.cells.front().labels.insert(
      target_segment.cells.front().labels.begin(),
      transported_labels.begin(), transported_labels.end());
  for (Cell& cell : target_segment.cells)
    merged.cells.push_back(std::move(cell));
  std::vector<Segment> rewritten;
  rewritten.reserve(segments.size() - 1U);
  for (std::size_t index = 0; index < segments.size(); ++index) {
    if (index == target->first)
      continue;
    if (index == source->first)
      rewritten.push_back(std::move(merged));
    else
      rewritten.push_back(std::move(segments.at(index)));
  }
  segments = std::move(rewritten);
  return true;
}

std::map<std::string, std::size_t> preload_index(
    const std::vector<PreloadReport>& preloads, bool& unique) {
  std::map<std::string, std::size_t> result;
  unique = true;
  for (std::size_t index = 0; index < preloads.size(); ++index) {
    if (!result.emplace(preloads.at(index).register_name, index).second)
      unique = false;
  }
  return result;
}

bool is_literal_runtime_preload(const PreloadReport& preload) {
  // Generated setup owns the delivered value when any expression/target
  // metadata is present.  Updating only this report would not rewrite or prove
  // that setup program, so the post-layout pass accepts plain literals only.
  return !preload.setup_expression && !preload.setup_expression_text.has_value() &&
         !preload.setup_source_line.has_value() && !preload.setup_target_name.has_value();
}

bool has_exact_plain_decimal_address_projection(std::string_view value) {
  // The emulator/hardware stores only the first eight mantissa digits.  A raw
  // decimal decoder is authoritative only while every integer digit survives
  // that delivery step.  A leading minus is not a mantissa digit and therefore
  // does not change that proof.  Exponent/hex spellings remain useful to
  // programs, but need a separate canonical machine-value proof before a layout
  // pass may trust them as addresses.
  if (value.starts_with('-'))
    value.remove_prefix(1U);
  const std::size_t dot = value.find('.');
  if (dot != std::string_view::npos && value.find('.', dot + 1U) != std::string_view::npos)
    return false;
  const std::string_view integer = value.substr(0, dot);
  const std::string_view fraction =
      dot == std::string_view::npos ? std::string_view{} : value.substr(dot + 1U);
  const auto decimal = [](std::string_view digits) {
    return std::all_of(digits.begin(), digits.end(),
                       [](char ch) { return ch >= '0' && ch <= '9'; });
  };
  return !integer.empty() && integer.size() <= 8U && decimal(integer) &&
         (integer.size() == 1U || integer.front() != '0') &&
         (dot == std::string_view::npos || (!fraction.empty() && decimal(fraction)));
}

struct NaturalFractionalSelectorEncoding {
  std::string delivered_value;
  int target = -1;
};

std::optional<NaturalFractionalSelectorEncoding>
natural_fractional_selector_encoding(std::string_view value) {
  if (!value.starts_with("0.") || value.size() <= 2U)
    return std::nullopt;
  const std::string_view fraction = value.substr(2U);
  if (!std::all_of(fraction.begin(), fraction.end(),
                   [](char ch) { return ch >= '0' && ch <= '9'; })) {
    return std::nullopt;
  }
  const auto first = std::find_if(fraction.begin(), fraction.end(),
                                  [](char ch) { return ch >= '1' && ch <= '9'; });
  if (first == fraction.end())
    return std::nullopt;
  const std::size_t leading_zeroes =
      static_cast<std::size_t>(std::distance(fraction.begin(), first));
  const std::string_view significant = fraction.substr(leading_zeroes);
  if (significant.size() > 8U &&
      std::any_of(significant.begin() + 8, significant.end(),
                  [](char ch) { return ch != '0'; })) {
    return std::nullopt;
  }
  std::string mantissa(significant.substr(0, std::min<std::size_t>(8U, significant.size())));
  mantissa.resize(8U, '0');
  const int target = std::stoi(mantissa.substr(6U, 2U));
  if (target <= 0)
    return std::nullopt;
  return NaturalFractionalSelectorEncoding{
      .delivered_value = mantissa.substr(0U, 1U) + "." + mantissa.substr(1U) + "E-" +
                         std::to_string(leading_zeroes + 1U),
      .target = target,
  };
}

std::optional<std::string> natural_fractional_selector_family_value(
    std::string_view stable_prefix, int target) {
  constexpr std::string_view kPackedPrefix = "packed:";
  if (stable_prefix.starts_with(kPackedPrefix)) {
    const std::string_view packed = stable_prefix.substr(kPackedPrefix.size());
    if (target < 0 || target > 99 || packed.size() != 6U ||
        !std::all_of(packed.begin(), packed.end(),
                     [](char ch) { return ch >= '0' && ch <= '9'; })) {
      return std::nullopt;
    }
    std::string candidate(packed);
    if (target < 10)
      candidate.push_back('0');
    candidate += std::to_string(target);
    return candidate.size() == 8U ? std::optional<std::string>{candidate}
                                  : std::nullopt;
  }
  if (target <= 0 || target > 99 || !stable_prefix.starts_with("0.") ||
      stable_prefix.size() <= 2U ||
      !std::all_of(stable_prefix.begin() + 2, stable_prefix.end(),
                   [](char ch) { return ch >= '0' && ch <= '9'; })) {
    return std::nullopt;
  }
  std::string candidate(stable_prefix);
  if (target < 10)
    candidate.push_back('0');
  candidate += std::to_string(target);
  const std::optional<NaturalFractionalSelectorEncoding> encoded =
      natural_fractional_selector_encoding(candidate);
  if (!encoded.has_value() || encoded->target != target)
    return std::nullopt;
  return encoded->delivered_value;
}

std::optional<std::string> canonical_plain_fraction(std::string_view value) {
  if (!value.starts_with("0.") || value.size() <= 2U ||
      !std::all_of(value.begin() + 2, value.end(),
                   [](char ch) { return ch >= '0' && ch <= '9'; })) {
    return std::nullopt;
  }
  std::string result(value);
  while (result.size() > 2U && result.back() == '0')
    result.pop_back();
  if (result.back() == '.')
    result.push_back('0');
  return result;
}

// A register can participate in an indirect memory operation both as the
// encoded selector and as a possible data target through another selector.
// Missing/empty target facts are not evidence that a data word is unobserved.
bool indirect_memory_uses_register(const MachineItem& item, int reg) {
  if (item.kind != MachineItemKind::Op || !is_indirect_memory(item.opcode))
    return false;
  if (encoded_register(item.opcode) == reg)
    return true;
  return !item.indirect_memory_targets.has_value() ||
         item.indirect_memory_targets->empty() ||
         std::find(item.indirect_memory_targets->begin(),
                   item.indirect_memory_targets->end(), reg) !=
             item.indirect_memory_targets->end();
}

std::optional<std::string> proved_natural_fractional_selector_family(
    const std::vector<MachineItem>& items, int register_index_value,
    std::string_view preload_value, std::string_view family_prefix) {
  bool saw_recall = false;
  for (const MachineItem& item : items) {
    if (item.kind != MachineItemKind::Op)
      continue;
    if (indirect_memory_uses_register(item, register_index_value)) {
      return std::nullopt;
    }
    if (item.opcode != 0x60 + register_index_value)
      continue;
    saw_recall = true;
  }
  if (!saw_recall ||
      !natural_fractional_selector_family_value(family_prefix, 1).has_value()) {
    return std::nullopt;
  }
  constexpr std::string_view kPackedPrefix = "packed:";
  const bool packed_family = family_prefix.starts_with(kPackedPrefix);
  const std::optional<std::string> canonical_preload =
      packed_family ? std::nullopt : canonical_plain_fraction(preload_value);
  const std::optional<std::string> canonical_family =
      packed_family ? std::nullopt : canonical_plain_fraction(family_prefix);
  const bool plain_family_value =
      !packed_family && canonical_preload.has_value() &&
      canonical_family.has_value() &&
      *canonical_preload == *canonical_family;
  bool delivered_family_value = false;
  for (int target = 1; target <= 99 && !delivered_family_value; ++target) {
    const std::optional<std::string> candidate =
        natural_fractional_selector_family_value(family_prefix, target);
    delivered_family_value = candidate.has_value() && *candidate == preload_value;
  }
  if (!plain_family_value && !delivered_family_value) {
    return std::nullopt;
  }
  return std::string(family_prefix);
}

bool is_canonical_natural_fractional_selector_encoding(std::string_view value) {
  if (value.size() < 12U || value.at(0) < '1' || value.at(0) > '9' ||
      value.at(1) != '.' || value.substr(9U, 2U) != "E-") {
    return false;
  }
  if (!std::all_of(value.begin() + 2, value.begin() + 9,
                   [](char ch) { return ch >= '0' && ch <= '9'; })) {
    return false;
  }
  const std::string_view exponent = value.substr(11U);
  return !exponent.empty() && exponent.front() >= '1' && exponent.front() <= '9' &&
         std::all_of(exponent.begin(), exponent.end(),
                     [](char ch) { return ch >= '0' && ch <= '9'; });
}

bool is_canonical_raw_address_selector(std::string_view value) {
  if (value.size() != 2U)
    return false;
  bool has_raw_digit = false;
  for (const char ch : value) {
    if (ch >= '0' && ch <= '9')
      continue;
    if (ch < 'A' || ch > 'F')
      return false;
    has_raw_digit = true;
  }
  return has_raw_digit;
}

bool has_proved_address_projection(std::string_view value) {
  return has_exact_plain_decimal_address_projection(value) ||
         is_canonical_natural_fractional_selector_encoding(value) ||
         is_canonical_raw_address_selector(value);
}

bool register_is_written(const std::vector<MachineItem>& items,
                         const AuthoritativePostLayoutControlFlow& flow,
                         int register_index_value) {
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind != MachineItemKind::Op)
      continue;
    if (item.opcode >= 0x40 && item.opcode <= 0x4e &&
        item.opcode - 0x40 == register_index_value) {
      return true;
    }
    if (item.opcode == 0x58 && register_index_value == 2)
      return true;
    if (item.opcode == 0x5a && register_index_value == 3)
      return true;
    if (item.opcode == 0x5b && register_index_value == 1)
      return true;
    if (item.opcode == 0x5d && register_index_value == 0)
      return true;
    if (is_indirect_memory(item.opcode) && (item.opcode & 0xf0) == 0xb0) {
      const auto targets = flow.indirect_memory_targets.find(item_index);
      if (targets == flow.indirect_memory_targets.end() ||
          std::find(targets->second.begin(), targets->second.end(), register_index_value) !=
              targets->second.end()) {
        return true;
      }
    }
  }
  return false;
}

std::string negated_literal_spelling(const std::string& value) {
  if (!value.empty() && value.front() == '-')
    return value.substr(1U);
  return "-" + value;
}

// Sign-toggle write proof for a written selector register.  Every runtime
// write must be the exact contiguous triple `П->X r; /-/; X->П r`, and the
// authoritative execution-state graph must prove the two trailing triple
// commands are only reachable by falling through from the preceding triple
// command, so no path can store anything except the negated register value.
// A proved register therefore always holds ±(preload magnitude); whether that
// is enough for a selector is decided by the caller, which must additionally
// prove the decode it relies on (for example, that both signed spellings
// decode to the same flow target).
bool register_written_only_by_uninterruptible_sign_toggles(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow, int register_index_value) {
  if (!flow.proved || flow.execution_states.empty() ||
      flow.execution_successors.size() != flow.execution_states.size()) {
    return false;
  }
  std::map<std::size_t, std::size_t> expected_predecessor_item;
  bool any_toggle = false;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind != MachineItemKind::Op)
      continue;
    if ((item.opcode == 0x58 && register_index_value == 2) ||
        (item.opcode == 0x5a && register_index_value == 3) ||
        (item.opcode == 0x5b && register_index_value == 1) ||
        (item.opcode == 0x5d && register_index_value == 0)) {
      return false;
    }
    if (is_indirect_memory(item.opcode) && (item.opcode & 0xf0) == 0xb0) {
      const auto targets = flow.indirect_memory_targets.find(item_index);
      if (targets == flow.indirect_memory_targets.end() ||
          std::find(targets->second.begin(), targets->second.end(),
                    register_index_value) != targets->second.end()) {
        return false;
      }
    }
    if (item.opcode >= 0x40 && item.opcode <= 0x4e &&
        item.opcode - 0x40 == register_index_value) {
      if (item_index < 2)
        return false;
      const MachineItem& negate = items.at(item_index - 1);
      const MachineItem& recall = items.at(item_index - 2);
      if (negate.kind != MachineItemKind::Op || negate.opcode != 0x0b ||
          recall.kind != MachineItemKind::Op ||
          recall.opcode != 0x60 + register_index_value) {
        return false;
      }
      expected_predecessor_item.emplace(item_index - 1, item_index - 2);
      expected_predecessor_item.emplace(item_index, item_index - 1);
      any_toggle = true;
    }
  }
  if (!any_toggle)
    return false;

  for (const PostLayoutExternalEntryState& entry : flow.external_entries) {
    if (expected_predecessor_item.contains(entry.entry.item_index))
      return false;
    for (const PostLayoutCommandIdentity& slot : entry.return_stack) {
      if (expected_predecessor_item.contains(slot.item_index))
        return false;
    }
  }
  if (flow.empty_return_target.has_value() &&
      expected_predecessor_item.contains(flow.empty_return_target->item_index)) {
    return false;
  }
  std::vector<char> has_predecessor(flow.execution_states.size(), 0);
  for (std::size_t state = 0; state < flow.execution_successors.size(); ++state) {
    for (const std::size_t successor : flow.execution_successors.at(state)) {
      if (successor >= flow.execution_states.size())
        return false;
      has_predecessor.at(successor) = 1;
      const auto expected = expected_predecessor_item.find(
          flow.execution_states.at(successor).item_index);
      if (expected != expected_predecessor_item.end() &&
          flow.execution_states.at(state).item_index != expected->second) {
        return false;
      }
    }
  }
  for (std::size_t state = 0; state < flow.execution_states.size(); ++state) {
    if (expected_predecessor_item.contains(flow.execution_states.at(state).item_index) &&
        !has_predecessor.at(state)) {
      return false;
    }
  }
  return true;
}

// A sign-toggled register alternates between +v and -v at runtime, so a flow
// decode through it is trustworthy only when both signed spellings decode to
// the same flow target (for example, ±99999918 -> 18 or ±99999999 -> 99).
// The machine also writes the transformed selector value back into a stable
// register on every indirect access; both spellings must therefore be fixed
// points of that write-back, or the register's observable data value would
// change on first use (for example, -18 would become -99999918).
bool sign_toggle_decode_is_invariant(const std::string& register_name_value,
                                     const std::string& value, int target,
                                     AddressSpaceModel model) {
  for (const std::string& spelling : {value, negated_literal_spelling(value)}) {
    if (!has_proved_address_projection(spelling))
      return false;
    std::optional<IndirectAddressEvaluation> evaluated;
    try {
      evaluated = evaluate_indirect_address(register_name_value, spelling,
                                            IndirectOperationKind::Flow, model);
    } catch (const std::exception&) {
      return false;
    }
    if (!evaluated.has_value() || !evaluated->actual_flow_target.has_value() ||
        *evaluated->actual_flow_target != target) {
      return false;
    }
    if (!evaluated->result_value.has_value() || *evaluated->result_value != spelling)
      return false;
  }
  return true;
}

std::vector<std::size_t> indirect_flow_uses(const std::vector<MachineItem>& items,
                                            int register_index_value) {
  std::vector<std::size_t> result;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind == MachineItemKind::Op && is_indirect_flow(item.opcode) &&
        encoded_register(item.opcode) == register_index_value) {
      result.push_back(item_index);
    }
  }
  return result;
}

bool is_late_bound_selector_consumer(const MachineItem& item) {
  return std::find(item.roles.begin(), item.roles.end(),
                   "late-decimal-selector-consumer") != item.roles.end();
}

bool is_runtime_charged_selector_consumer(const MachineItem& item) {
  return std::find(item.roles.begin(), item.roles.end(),
                   "runtime-charged-selector-consumer") != item.roles.end();
}

bool is_proved_dynamic_selector_consumer(const MachineItem& item) {
  return is_late_bound_selector_consumer(item) ||
         is_runtime_charged_selector_consumer(item);
}

bool register_has_nonflow_use(const std::vector<MachineItem>& items,
                              int register_index_value) {
  return std::any_of(items.begin(), items.end(), [&](const MachineItem& item) {
    if (item.kind != MachineItemKind::Op)
      return false;
    if (item.opcode >= 0x40 && item.opcode <= 0x4e &&
        item.opcode - 0x40 == register_index_value) {
      return true;
    }
    if (item.opcode >= 0x60 && item.opcode <= 0x6e &&
        item.opcode - 0x60 == register_index_value) {
      return true;
    }
    return indirect_memory_uses_register(item, register_index_value);
  });
}

struct NonFlowUseProjection {
  bool proved = false;
  bool has_fractional_recall = false;
};

NonFlowUseProjection prove_fractional_nonflow_projection(
    const std::vector<MachineItem>& items, int register_index_value);

std::optional<SelectorCandidate> late_bound_selector_candidate(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow, int register_index_value,
    const std::map<std::string, std::size_t>& preload_by_register) {
  const std::string name = register_name(register_index_value);
  if (name.empty() || preload_by_register.contains(name) ||
      indirect_selector_mutation(name) != IndirectSelectorMutation::Stable) {
    return std::nullopt;
  }

  bool saw_store = false;
  bool saw_high_marker = false;
  bool saw_low_marker = false;
  int flow_uses = 0;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind != MachineItemKind::Op)
      continue;

    if (item.opcode == 0x40 + register_index_value) {
      if (!has_role(item, kLateSelectorStoreRole))
        return std::nullopt;
      saw_store = true;
    } else if (item.opcode == 0x60 + register_index_value) {
      return std::nullopt;
    }

    if (indirect_memory_uses_register(item, register_index_value)) {
      return std::nullopt;
    }
    if (is_indirect_flow(item.opcode) &&
        encoded_register(item.opcode) == register_index_value) {
      if (!is_late_bound_selector_consumer(item))
        return std::nullopt;
      const auto targets = flow.indirect_flow_targets.find(item_index);
      if (targets == flow.indirect_flow_targets.end() ||
          targets->second.size() != 1U) {
        return std::nullopt;
      }
      ++flow_uses;
    }

    if (!has_late_selector_register_role(item, name))
      continue;
    for (const std::string& role : item.roles) {
      saw_high_marker = saw_high_marker ||
                        role_starts_with(role, kLateSelectorHighRolePrefix);
      saw_low_marker = saw_low_marker ||
                       role_starts_with(role, kLateSelectorLowRolePrefix);
    }
  }

  if (!saw_store || !saw_high_marker || !saw_low_marker || flow_uses == 0)
    return std::nullopt;
  return SelectorCandidate{
      .register_index = register_index_value,
      .register_name = name,
      .origin = NaturalTargetSelectorOrigin::LateBoundDecimalCharge,
      .rebindable_late_bound_decimal_charge = true,
      .displaced_flow_uses = flow_uses,
  };
}

std::vector<SelectorCandidate> selector_candidates(
    const std::vector<MachineItem>& items, const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& flow,
    const NaturalTargetComponentLayoutOptions& options) {
  bool unique = false;
  const std::map<std::string, std::size_t> preload_by_register =
      preload_index(preloads, unique);
  if (!unique)
    return {};

  std::vector<SelectorCandidate> result;
  for (int index = 7; index <= 0x0e; ++index) {
    const bool written = register_is_written(items, flow, index);
    const bool sign_toggle_written =
        written &&
        register_written_only_by_uninterruptible_sign_toggles(items, flow, index);
    const std::optional<SelectorCandidate> late =
        late_bound_selector_candidate(items, flow, index, preload_by_register);
    if (written && !sign_toggle_written && !late.has_value())
      continue;
    const std::string name = register_name(index);
    const auto preload = preload_by_register.find(name);
    if (preload != preload_by_register.end()) {
      const PreloadReport& report = preloads.at(preload->second);
      if (!is_literal_runtime_preload(report))
        continue;
      const std::string& value = report.value;
      const auto append = [&](const std::string& delivered_value) {
        // A sign-toggled register keeps its exact preload magnitude, so only
        // the delivered preload spelling itself may anchor a target, and only
        // when both signed spellings decode to that same target.
        if (sign_toggle_written && delivered_value != value)
          return;
        if (!has_proved_address_projection(delivered_value))
          return;
        std::optional<IndirectAddressEvaluation> evaluated;
        try {
          evaluated = evaluate_indirect_address(
              name, delivered_value, IndirectOperationKind::Flow,
              options.address_space_model);
        } catch (const std::exception&) {
          return;
        }
        if (!evaluated.has_value() || !evaluated->actual_flow_target.has_value())
          return;
        const int target = *evaluated->actual_flow_target;
        if (sign_toggle_written &&
            !sign_toggle_decode_is_invariant(name, delivered_value, target,
                                             options.address_space_model)) {
          return;
        }
        if (std::any_of(result.begin(), result.end(), [&](const SelectorCandidate& candidate) {
              return candidate.register_index == index && candidate.fixed_target == target;
            })) {
          return;
        }
        result.push_back(SelectorCandidate{
            .register_index = index,
            .register_name = name,
            .origin = NaturalTargetSelectorOrigin::ExistingPreload,
            .value = delivered_value,
            .fixed_target = target,
        });
      };
      append(value);
      if (const auto natural = natural_fractional_selector_encoding(value))
        append(natural->delivered_value);

      std::vector<std::size_t> uses = indirect_flow_uses(items, index);
      uses.erase(std::remove_if(uses.begin(), uses.end(), [&](std::size_t use) {
                   return is_late_bound_selector_consumer(items.at(use));
                 }),
                 uses.end());
      std::optional<IndirectAddressEvaluation> decoded_existing_flow;
      try {
        decoded_existing_flow = evaluate_indirect_address(
            name, value, IndirectOperationKind::Flow,
            options.address_space_model);
      } catch (const std::exception&) {
        decoded_existing_flow.reset();
      }
      const bool exact_existing_uses =
          uses.empty() ||
          (decoded_existing_flow.has_value() &&
           decoded_existing_flow->actual_flow_target.has_value() &&
           std::all_of(uses.begin(), uses.end(), [&](std::size_t use) {
             const auto targets = flow.indirect_flow_targets.find(use);
             return targets != flow.indirect_flow_targets.end() &&
                    targets->second.size() == 1U &&
                    targets->second.front().address ==
                        *decoded_existing_flow->actual_flow_target;
           }));
      const int current_target =
          decoded_existing_flow.has_value() &&
                  decoded_existing_flow->actual_flow_target.has_value()
              ? *decoded_existing_flow->actual_flow_target
              : -1;

      // Rebindable variants rewrite the preload value; a sign-toggled register
      // is admitted only with its exact runtime-proved ±magnitude.
      if (sign_toggle_written)
        continue;

      // A projected data constant need not already be used as an address.
      // Keep its target symbolic during opportunity discovery; the ordinary
      // flexible-placement path supplies the physical range constraint and
      // rebind_preloads proves the exact delivered fractional value afterwards.
      // Integer-only constants retain their existing address-only treatment.
      if (exact_existing_uses && value.find('.') != std::string::npos) {
        const NonFlowUseProjection projection =
            prove_fractional_nonflow_projection(items, index);
        if (projection.proved && projection.has_fractional_recall) {
          result.push_back(SelectorCandidate{
              .register_index = index,
              .register_name = name,
              .origin = NaturalTargetSelectorOrigin::ExistingPreload,
              .fixed_target = current_target,
              .rebindable_fractional_projection = true,
              .displaced_flow_uses = static_cast<int>(uses.size()),
          });
        }
      }

      if (report.retunable_natural_fractional_prefix.has_value()) {
        const std::optional<std::string> family =
            proved_natural_fractional_selector_family(
                items, index, value,
                *report.retunable_natural_fractional_prefix);
        if (!family.has_value())
          continue;
        if (exact_existing_uses) {
          result.push_back(SelectorCandidate{
              .register_index = index,
              .register_name = name,
              .origin = NaturalTargetSelectorOrigin::ExistingPreload,
              .fixed_target = current_target,
              .rebindable_natural_fractional_prefix = *family,
              .displaced_flow_uses = static_cast<int>(uses.size()),
          });
        }
      }

      // A transaction can release every old flow before allocating the
      // family again. A still-unwritten, completely unobserved preload does
      // not regain a fixed-address constraint merely because uses is empty.
      if ((!uses.empty() || options.reallocate_released_address_only_selectors) &&
          !register_has_nonflow_use(items, index) &&
          has_proved_address_projection(value)) {
        if (exact_existing_uses) {
          result.push_back(SelectorCandidate{
              .register_index = index,
              .register_name = name,
              .origin = NaturalTargetSelectorOrigin::ExistingPreload,
              .fixed_target = current_target,
              .rebindable_address = true,
              .displaced_flow_uses = static_cast<int>(uses.size()),
          });
        }
      }
    }

    if (late.has_value())
      result.push_back(*late);

  }
  return result;
}

bool selector_existing_uses_match_target(
    const SelectorCandidate& selector, std::size_t target_origin,
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow) {
  if (selector_is_flexible(selector))
    return true;
  for (const std::size_t use : indirect_flow_uses(items, selector.register_index)) {
    if (is_late_bound_selector_consumer(items.at(use)))
      continue;
    const auto targets = flow.indirect_flow_targets.find(use);
    if (targets == flow.indirect_flow_targets.end() || targets->second.size() != 1U ||
        targets->second.front().item_index != target_origin) {
      return false;
    }
  }
  return true;
}

std::optional<std::size_t> target_origin_for_flow_use(
    const AuthoritativePostLayoutControlFlow& flow, std::size_t use);

std::optional<int> displaced_selector_uses_for_target(
    const SelectorCandidate& selector, std::size_t target_origin,
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow) {
  if (!selector_is_flexible(selector))
    return 0;
  int displaced = 0;
  for (const std::size_t use :
       indirect_flow_uses(items, selector.register_index)) {
    const std::optional<std::size_t> existing_target =
        target_origin_for_flow_use(flow, use);
    if (!existing_target.has_value())
      return std::nullopt;
    if (*existing_target != target_origin)
      ++displaced;
  }
  return displaced;
}

std::optional<std::vector<Cell>> convert_direct_flows(
    const std::vector<MachineItem>& items, const std::vector<DirectFlowSite>& flows,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<NaturalTargetAnchorCandidate>& anchors,
    const std::set<std::size_t>& excluded_commands,
    std::vector<NaturalTargetFlowRewrite>& rewrites,
    std::vector<DisplacedIndirectFlowRewrite>& displaced_flows,
    std::vector<TransparentTrampoline>& trampolines,
    const std::vector<int>& released_registers) {
  const std::optional<std::vector<Cell>> original_cells = make_cells(items);
  if (!original_cells.has_value())
    return std::nullopt;

  std::map<std::size_t, const SelectorCandidate*> selector_by_target;
  std::set<int> selected_registers;
  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    if (!selector_by_target.emplace(anchor.target_origin, &anchor.selector).second ||
        !selected_registers.insert(anchor.selector.register_index).second) {
      return std::nullopt;
    }
  }

  std::set<std::size_t> converted_commands;
  std::set<std::size_t> removed_operands;
  for (const DirectFlowSite& direct_flow : flows) {
    if (excluded_commands.contains(direct_flow.command))
      continue;
    const auto selected = selector_by_target.find(direct_flow.target);
    if (selected == selector_by_target.end())
      continue;
    converted_commands.insert(direct_flow.command);
    removed_operands.insert(direct_flow.operand);
    rewrites.push_back(NaturalTargetFlowRewrite{
        .original_command_item = direct_flow.command,
        .original_target_item = direct_flow.target,
        .selector_register = selected->second->register_name,
        .original_opcode = direct_flow.direct_opcode,
    });
  }
  if ((converted_commands.empty() && released_registers.empty()) ||
      std::any_of(anchors.begin(), anchors.end(), [&](const auto& anchor) {
        if (anchor.flow_sites == 0)
          return false;
        return std::none_of(rewrites.begin(), rewrites.end(), [&](const auto& rewrite) {
          return rewrite.original_target_item == anchor.target_origin;
        });
      })) {
    return std::nullopt;
  }

  std::map<std::size_t, DisplacedIndirectFlowRewrite> displaced_by_command;
  std::size_t next_synthetic_origin = items.size();
  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    if (anchor.displaced_flow_uses <= 0 ||
        (!anchor.selector.rebindable_address &&
         !anchor.selector.rebindable_natural_fractional_prefix.has_value() &&
         !anchor.selector.rebindable_late_bound_decimal_charge)) {
      continue;
    }
    int displaced_count = 0;
    for (const std::size_t command :
         indirect_flow_uses(items, anchor.selector.register_index)) {
      const auto targets = flow.indirect_flow_targets.find(command);
      const std::optional<int> direct =
          command < items.size()
              ? direct_opcode_for_indirect_flow(items.at(command).opcode)
              : std::nullopt;
      if (targets == flow.indirect_flow_targets.end() ||
          targets->second.size() != 1U || !direct.has_value()) {
        return std::nullopt;
      }
      // Retargeting an address-only selector while keeping the same typed
      // callee does not displace its existing one-cell consumers. The final
      // preload rewrite moves those consumers and newly converted direct flows
      // together. Only consumers of a different identity need to be expanded
      // back into a two-cell direct flow.
      if (targets->second.front().item_index == anchor.target_origin)
        continue;
      DisplacedIndirectFlowRewrite rewrite{
          .command_origin = command,
          .operand_origin = next_synthetic_origin++,
          .target_origin = targets->second.front().item_index,
          .direct_opcode = *direct,
      };
      if (!displaced_by_command.emplace(command, rewrite).second)
        return std::nullopt;
      displaced_flows.push_back(rewrite);
      ++displaced_count;
    }
    if (displaced_count != anchor.displaced_flow_uses)
      return std::nullopt;
  }

  // Explicit releases do not assign the selector to another destination.
  // Their complete, stable preload families were checked before enumeration.
  for (const int reg : released_registers) {
    if (selected_registers.contains(reg))
      return std::nullopt;
    for (const std::size_t command : indirect_flow_uses(items, reg)) {
      const auto targets = flow.indirect_flow_targets.find(command);
      const auto direct = direct_opcode_for_indirect_flow(items.at(command).opcode);
      if (targets == flow.indirect_flow_targets.end() ||
          targets->second.size() != 1U || !direct.has_value())
        return std::nullopt;
      DisplacedIndirectFlowRewrite rewrite{
          .command_origin = command,
          .operand_origin = next_synthetic_origin++,
          .target_origin = targets->second.front().item_index,
          .direct_opcode = *direct,
      };
      if (!displaced_by_command.emplace(command, rewrite).second)
        return std::nullopt;
      displaced_flows.push_back(rewrite);
    }
  }

  std::vector<Cell> cells;
  cells.reserve(original_cells->size() - removed_operands.size() +
                displaced_flows.size());
  for (Cell cell : *original_cells) {
    if (removed_operands.contains(cell.value.origin)) {
      if (!cell.labels.empty())
        return std::nullopt;
      continue;
    }
    if (converted_commands.contains(cell.value.origin)) {
      MachineItem command = cell.value.item;
      const auto original_flow = std::find_if(
          flows.begin(), flows.end(), [&](const DirectFlowSite& candidate) {
            return candidate.command == cell.value.origin;
          });
      if (original_flow == flows.end() || command.kind != MachineItemKind::Op ||
          command.opcode != original_flow->direct_opcode)
        return std::nullopt;
      const auto selected = selector_by_target.find(original_flow->target);
      if (selected == selector_by_target.end())
        return std::nullopt;
      const std::optional<int> family =
          indirect_family_for_direct_flow(original_flow->direct_opcode);
      if (!family.has_value())
        return std::nullopt;
      command.opcode = *family + selected->second->register_index;
      command.mnemonic = opcode_by_code(command.opcode).name;
      command.indirect_flow_targets =
          std::vector<IrTarget>{static_cast<int>(original_flow->target)};
      if (selected->second->rebindable_late_bound_decimal_charge &&
          !has_role(command, "late-decimal-selector-consumer")) {
        command.roles.push_back("late-decimal-selector-consumer");
      }
      cell.value.item = std::move(command);
    }
    const auto displaced = displaced_by_command.find(cell.value.origin);
    if (displaced != displaced_by_command.end()) {
      MachineItem command = cell.value.item;
      command.opcode = displaced->second.direct_opcode;
      command.mnemonic = opcode_by_code(command.opcode).name;
      command.indirect_flow_targets.reset();
      command.roles.erase(
          std::remove(command.roles.begin(), command.roles.end(),
                      "late-decimal-selector-consumer"),
          command.roles.end());
      cell.value.item = std::move(command);
      cells.push_back(std::move(cell));
      cells.push_back(Cell{
          .value = OwnedItem{
              .item = MachineItem::address(
                  static_cast<int>(displaced->second.target_origin)),
              .origin = displaced->second.operand_origin,
          },
      });
      continue;
    }
    cells.push_back(std::move(cell));
  }
  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    if (!anchor.via_trampoline)
      continue;
    TransparentTrampoline trampoline{
        .selector_register = anchor.selector.register_index,
        .command_origin = next_synthetic_origin++,
        .operand_origin = next_synthetic_origin++,
        .target_origin = anchor.target_origin,
    };
    cells.push_back(Cell{
        .value = OwnedItem{
            .item = MachineItem::op(kJumpOpcode, opcode_by_code(kJumpOpcode).name),
            .origin = trampoline.command_origin,
        },
    });
    cells.push_back(Cell{
        .value = OwnedItem{
            .item = MachineItem::address(static_cast<int>(trampoline.target_origin)),
            .origin = trampoline.operand_origin,
        },
    });
    trampolines.push_back(trampoline);
  }
  return cells;
}

// Cache only the pure geometry problem. Command payloads, origins, selector
// writeback, and CFG/stack proofs belong to each candidate and are never reused.
// The per-call table retains the original insertion limit. A small second
// level can also reuse completed gap solutions across different programs
// within the same compilation, including infeasible placements.
struct LayoutOrderCache {
  using PlacementKey = std::tuple<std::size_t, int, int, int>;
  using Key = std::tuple<std::size_t, std::size_t, int, int,
                         std::vector<int>, std::vector<PlacementKey>,
                         std::vector<PlacementKey>>;
  std::size_t maximum_entries = 0;
  std::map<Key, std::optional<NaturalTargetLayoutOrder>> entries;

  using Solution = std::optional<NaturalTargetLayoutOrder>;
  using Entry = std::pair<Key, Solution>;
  using Slot = std::unique_ptr<Entry>;

  static Slot* shared_slot(const Key& key) {
    const auto& owner = detail::active_flow_proof_cache;
    const auto& [main, limit, padding, bound, lengths, fixed, bounded] = key;
    if (!owner || !owner->stats.capacity || lengths.size() > 128U ||
        fixed.size() + bounded.size() > 128U) return nullptr;

    // Searches can nest on a worker. There is no waiting, and a collision
    // only replaces a slot; the full ordered key decides every hit.
    struct Local {
      std::weak_ptr<NaturalTargetFlowProofCache> owner;
      std::array<Slot, 4096> slots{};
    };
    static thread_local Local table;
    if (table.owner.owner_before(owner) || owner.owner_before(table.owner)) {
      for (auto& slot : table.slots) slot.reset();
      table.owner = owner;
    }
    std::size_t hash = main;
    const auto mix = [&](std::size_t part) {
      hash ^= part + 0x9e3779b9U + (hash << 6) + (hash >> 2);
    };
    mix(limit);
    mix(static_cast<std::size_t>(padding));
    mix(static_cast<std::size_t>(bound));
    for (const int n : lengths) mix(static_cast<std::size_t>(n));
    for (const auto* constraints : {&fixed, &bounded}) {
      mix(constraints->size());
      for (const auto& [segment, offset, target, maximum] : *constraints) {
        mix(segment);
        mix(static_cast<std::size_t>(offset));
        mix(static_cast<std::size_t>(target));
        mix(static_cast<std::size_t>(maximum));
      }
    }
    return &table.slots[hash % table.slots.size()];
  }
};

std::optional<NaturalTargetLayoutOrder> compute_layout_order_for_targets(
    const std::vector<int>& lengths, std::size_t main_segment,
    const std::vector<NaturalTargetPlacement>& placements,
    std::size_t maximum_states, int maximum_padding,
    const std::vector<NaturalTargetPlacement>& bounded_placements = {},
    int maximum_bounded_target = std::numeric_limits<int>::max()) {
  if (main_segment >= lengths.size())
    return std::nullopt;
  if (placements.empty() && bounded_placements.empty()) {
    NaturalTargetLayoutOrder layout;
    layout.segments.reserve(lengths.size());
    layout.segments.push_back(main_segment);
    for (std::size_t index = 0; index < lengths.size(); ++index) {
      if (index != main_segment)
        layout.segments.push_back(index);
    }
    return layout;
  }

  std::map<std::size_t, int> base_by_segment;
  for (const NaturalTargetPlacement& placement : placements) {
    if (placement.target_segment >= lengths.size() ||
        placement.target_segment == main_segment || placement.target_offset < 0 ||
        placement.natural_target < placement.target_offset) {
      return std::nullopt;
    }
    const int base = placement.natural_target - placement.target_offset;
    const auto [found, inserted] =
        base_by_segment.emplace(placement.target_segment, base);
    if (!inserted && found->second != base)
      return std::nullopt;
  }

  std::vector<std::pair<int, std::size_t>> fixed_segments;
  for (const auto& [segment, base] : base_by_segment)
    fixed_segments.emplace_back(base, segment);
  std::sort(fixed_segments.begin(), fixed_segments.end());

  int cursor = lengths.at(main_segment);
  std::vector<int> gap_capacities;
  gap_capacities.reserve(fixed_segments.size());
  for (const auto& [base, segment] : fixed_segments) {
    if (base < cursor)
      return std::nullopt;
    gap_capacities.push_back(base - cursor);
    cursor = base + lengths.at(segment);
  }

  std::vector<std::size_t> eligible;
  for (std::size_t index = 0; index < lengths.size(); ++index) {
    if (index != main_segment && !base_by_segment.contains(index))
      eligible.push_back(index);
  }

  std::map<std::size_t, int> bounded_deadline_by_segment;
  for (const NaturalTargetPlacement& placement : bounded_placements) {
    const int maximum = std::min(maximum_bounded_target, placement.maximum_address);
    if (placement.target_segment >= lengths.size() || placement.target_offset < 0 ||
        placement.target_offset > maximum) {
      return std::nullopt;
    }
    const int deadline = maximum - placement.target_offset;
    const auto [found, inserted] =
        bounded_deadline_by_segment.emplace(placement.target_segment, deadline);
    if (!inserted)
      found->second = std::min(found->second, deadline);
  }
  std::map<std::size_t, std::size_t> eligible_index_by_segment;
  for (std::size_t index = 0; index < eligible.size(); ++index)
    eligible_index_by_segment.emplace(eligible.at(index), index);

  using GapTotals = std::vector<int>;
  using GapAssignment = std::vector<int>;
  // Constraints name an interior entry, not the end of its component.
  // Convert latest starts to completion deadlines before applying EDF.
  const auto completion_deadline = [&](std::size_t segment) -> long long {
    const auto bound = bounded_deadline_by_segment.find(segment);
    return bound == bounded_deadline_by_segment.end()
        ? std::numeric_limits<long long>::max()
        : static_cast<long long>(bound->second) +
              lengths.at(segment);
  };
  std::vector<std::tuple<long long, std::size_t, std::size_t>> ranked_bounded;
  for (const auto& [segment, deadline] : bounded_deadline_by_segment) {
    (void)deadline;
    const auto eligible_index = eligible_index_by_segment.find(segment);
    if (eligible_index != eligible_index_by_segment.end()) {
      ranked_bounded.emplace_back(deadline, segment,
                                  eligible_index->second);
    }
  }
  std::sort(ranked_bounded.begin(), ranked_bounded.end());
  std::vector<int> bounded_rank_slot_by_eligible(eligible.size(), -1);
  for (std::size_t rank = 0; rank < ranked_bounded.size(); ++rank) {
    bounded_rank_slot_by_eligible.at(std::get<2>(ranked_bounded.at(rank))) =
        static_cast<int>(rank);
  }

  std::vector<int> eligible_lengths;
  eligible_lengths.reserve(eligible.size());
  for (const std::size_t segment : eligible)
    eligible_lengths.push_back(lengths.at(segment));
  const int maximum_gap = gap_capacities.empty()
                              ? 0
                              : *std::max_element(gap_capacities.begin(),
                                                  gap_capacities.end());
  const LayoutGapCapacityBound capacity_bound(eligible_lengths, maximum_gap);
  if (capacity_bound.minimum_single_use_padding(0U, gap_capacities) > maximum_padding)
    return std::nullopt;

  struct GapAssignmentNode {
    std::size_t parent = std::numeric_limits<std::size_t>::max();
    std::size_t eligible_index = std::numeric_limits<std::size_t>::max();
    int gap = -1;
    std::vector<int> bounded_deadline_rank;
  };
  std::vector<GapAssignmentNode> assignment_nodes;
  assignment_nodes.push_back(GapAssignmentNode{
      .bounded_deadline_rank = std::vector<int>(
          ranked_bounded.size(), std::numeric_limits<int>::max()),
  });
  // A fill vector is a mixed-radix number. Index compact products directly
  // and keep a sparse index for large ones. The index is not the frontier:
  // both use the same lexicographic traversal and deadline tie break.
  constexpr std::size_t dense_limit = 4096U;
  constexpr auto vacant = std::numeric_limits<std::size_t>::max();
  std::size_t volume = 1U;
  std::vector<std::size_t> strides(gap_capacities.size());
  for (std::size_t gap = gap_capacities.size(); gap-- > 0U;) {
    const auto radix = static_cast<std::size_t>(gap_capacities[gap]) + 1U;
    if (!radix || radix > dense_limit / volume) {
      volume = 0U;
      break;
    }
    strides[gap] = volume;
    volume *= radix;
  }
  std::vector<std::size_t> slots(volume, vacant);
  std::map<GapTotals, std::size_t> sparse;
  using Frontier = std::vector<std::pair<GapTotals, std::size_t>>;
  Frontier states, next;
  states.emplace_back(GapTotals(gap_capacities.size(), 0), 0U);
  const int total_gap_capacity =
      std::accumulate(gap_capacities.begin(), gap_capacities.end(), 0);
  const int minimum_required_fill =
      std::max(0, total_gap_capacity - maximum_padding);
  std::vector<int> suffix_segment_cells(eligible.size() + 1U, 0);
  for (std::size_t index = eligible.size(); index > 0U; --index) {
    suffix_segment_cells.at(index - 1U) =
        suffix_segment_cells.at(index) +
        lengths.at(eligible.at(index - 1U));
  }
  for (std::size_t eligible_index = 0; eligible_index < eligible.size();
       ++eligible_index) {
    next.clear();
    sparse.clear();
    std::fill(slots.begin(), slots.end(), vacant);
    const int length = lengths.at(eligible.at(eligible_index));
    const int remaining_cells = suffix_segment_cells.at(eligible_index + 1U);
    const auto retain = [&](const GapTotals& totals, std::size_t code, int filled,
                            std::size_t assignment_node, int gap) {
      if (volume && slots[code] != vacant && ranked_bounded.empty()) return true;
      if (filled + remaining_cells < minimum_required_fill ||
          capacity_bound.minimum_single_use_padding(eligible_index + 1U,
                                                    gap_capacities, totals) >
              maximum_padding)
        return true;

      auto& position = volume ? slots[code] : sparse.try_emplace(totals, vacant).first->second;
      const auto& parent_rank = assignment_nodes[assignment_node].bounded_deadline_rank;
      const auto rank_slot = gap < 0 ? vacant :
          static_cast<std::size_t>(bounded_rank_slot_by_eligible[eligible_index]);
      if (position != vacant) {
        const auto& best = assignment_nodes[next[position].second].bounded_deadline_rank;
        // Compare the prospective update without allocating a rank vector
        // for every losing path. On ties retain the first assignment.
        std::size_t i = 0;
        for (; i < best.size(); ++i) {
          const int value = i == rank_slot ? gap : parent_rank[i];
          if (value > best[i]) return true;
          if (value < best[i]) break;
        }
        if (i == best.size()) return true;
      }
      std::size_t node = assignment_node;
      if (gap >= 0) {
        auto rank = parent_rank;
        if (rank_slot != vacant) rank.at(rank_slot) = gap;
        node = assignment_nodes.size();
        assignment_nodes.push_back(GapAssignmentNode{
            .parent = assignment_node,
            .eligible_index = eligible_index,
            .gap = gap,
            .bounded_deadline_rank = std::move(rank),
        });
      }
      if (position == vacant) {
        position = next.size();
        next.emplace_back(totals, node);
      } else {
        next[position].second = node;
      }
      return next.size() <= maximum_states;
    };

    for (auto& [totals, assignment_node] : states) {
      std::size_t code = 0;
      int filled = 0;
      for (std::size_t gap = 0; gap < totals.size(); ++gap) {
        filled += totals[gap];
        if (volume) code += static_cast<std::size_t>(totals[gap]) * strides[gap];
      }
      if (!retain(totals, code, filled, assignment_node, -1)) return std::nullopt;
      for (std::size_t gap = 0; gap < gap_capacities.size(); ++gap) {
        if (totals[gap] + length > gap_capacities[gap]) continue;
        const auto delta = volume ? static_cast<std::size_t>(length) * strides[gap] : 0U;
        totals[gap] += length;
        if (!retain(totals, code + delta, filled + length, assignment_node, static_cast<int>(gap)))
          return std::nullopt;
        totals[gap] -= length;
      }
    }
    std::sort(next.begin(), next.end(), [](const auto& a, const auto& b) {
      return a.first < b.first;
    });
    states.swap(next);
    if (states.empty())
      return std::nullopt;
  }

  const auto assignment_for_node = [&](std::size_t node) {
    GapAssignment assignment(eligible.size(), -1);
    while (node != 0U) {
      const GapAssignmentNode& current = assignment_nodes.at(node);
      assignment.at(current.eligible_index) = current.gap;
      node = current.parent;
    }
    return assignment;
  };

  if (!bounded_placements.empty()) {
    const auto make_layout = [&](const GapAssignment& assignment,
                                  const GapTotals& totals, int padding_cells,
                                  bool use_completion_deadlines)
        -> std::optional<NaturalTargetLayoutOrder> {
      const auto append_ordered = [&](NaturalTargetLayoutOrder& layout,
                                      std::vector<std::size_t> ordered) {
        std::stable_sort(ordered.begin(), ordered.end(), [&](std::size_t left,
                                                             std::size_t right) {
          const auto deadline = [&](std::size_t segment) -> long long {
            if (use_completion_deadlines)
              return completion_deadline(segment);
            const auto bound = bounded_deadline_by_segment.find(segment);
            return bound == bounded_deadline_by_segment.end()
                ? std::numeric_limits<long long>::max() : bound->second;
          };
          return std::pair{deadline(eligible.at(left)), eligible.at(left)} <
                 std::pair{deadline(eligible.at(right)), eligible.at(right)};
        });
        for (const std::size_t index : ordered)
          layout.segments.push_back(eligible.at(index));
      };
      NaturalTargetLayoutOrder layout;
      layout.padding_cells = padding_cells;
      layout.segments.reserve(lengths.size());
      layout.segments.push_back(main_segment);
      for (std::size_t gap = 0; gap < fixed_segments.size(); ++gap) {
        std::vector<std::size_t> assigned;
        for (std::size_t index = 0; index < eligible.size(); ++index)
          if (assignment.at(index) == static_cast<int>(gap))
            assigned.push_back(index);
        append_ordered(layout, std::move(assigned));
        const std::size_t fixed_segment = fixed_segments.at(gap).second;
        const int padding = gap_capacities.at(gap) - totals.at(gap);
        if (padding > 0)
          layout.padding_before_segment.emplace(fixed_segment, padding);
        layout.segments.push_back(fixed_segment);
      }
      std::vector<std::size_t> trailing;
      for (std::size_t index = 0; index < eligible.size(); ++index)
        if (assignment.at(index) < 0)
          trailing.push_back(index);
      append_ordered(layout, std::move(trailing));
      if (layout.segments.size() != lengths.size())
        return std::nullopt;

      std::map<std::size_t, int> start_by_segment;
      int address = 0;
      for (const std::size_t segment : layout.segments) {
        const auto padding = layout.padding_before_segment.find(segment);
        if (padding != layout.padding_before_segment.end())
          address += padding->second;
        start_by_segment.emplace(segment, address);
        address += lengths.at(segment);
      }
      const bool bounded = std::all_of(
          bounded_placements.begin(), bounded_placements.end(),
          [&](const NaturalTargetPlacement& placement) {
            const auto at = start_by_segment.find(placement.target_segment);
            return at != start_by_segment.end() &&
                   at->second + placement.target_offset <=
                       std::min(maximum_bounded_target, placement.maximum_address);
          });
      return bounded ? std::optional<NaturalTargetLayoutOrder>{std::move(layout)}
                     : std::nullopt;
    };

    std::optional<NaturalTargetLayoutOrder> best;
    const auto consider = [&](std::optional<NaturalTargetLayoutOrder> trial) {
      if (trial && (!best ||
          std::pair{trial->padding_cells, trial->segments} <
              std::pair{best->padding_cells, best->segments}))
        best = std::move(trial);
    };
    for (const auto& [totals, assignment_node] : states) {
      const int filled = std::accumulate(totals.begin(), totals.end(), 0);
      const int padding = total_gap_capacity - filled;
      if (padding < 0 || padding > maximum_padding ||
          (best && padding > best->padding_cells))
        continue;
      consider(make_layout(assignment_for_node(assignment_node), totals, padding, false));
    }

    // Preserve a proved incumbent on equal cost. EDF repairs infeasible
    // assignments or removes padding; arbitrary equal-cost reordering is not
    // a saving and needlessly perturbs downstream layout/tie-break decisions.
    if (!best || best->padding_cells > 0) {
      for (const auto& [totals, assignment_node] : states) {
        const int padding = total_gap_capacity -
            std::accumulate(totals.begin(), totals.end(), 0);
        if (padding < 0 || padding > maximum_padding ||
            (best && padding >= best->padding_cells))
          continue;
        consider(make_layout(assignment_for_node(assignment_node), totals, padding, true));
      }
    }

    // A single lexicographic witness per gap fill is not a dominance proof:
    // different bounded workloads leave different room for future components.
    // Keep the cheap incumbent, and only rescue a failed/padded placement with
    // a bounded Pareto frontier of cumulative completion-deadline demand.
    if (!best || best->padding_cells > 0) {
      std::vector<DeadlinePackingComponent> components;
      for (const std::size_t segment : eligible) {
        const auto bound = bounded_deadline_by_segment.find(segment);
        components.push_back({lengths.at(segment),
            bound == bounded_deadline_by_segment.end()
                ? std::nullopt : std::optional<int>{bound->second}});
      }
      std::vector<DeadlinePackingGap> gaps;
      int gap_start = lengths.at(main_segment);
      for (const auto& [base, segment] : fixed_segments) {
        gaps.push_back({gap_start, base - gap_start});
        gap_start = base + lengths.at(segment);
      }
      const auto packed = pack_components_with_deadlines(
          components, gaps, gap_start,
          best ? best->padding_cells - 1 : maximum_padding, maximum_states);
      if (packed.proved && !packed.exhausted) {
        GapTotals totals(gaps.size(), 0);
        for (std::size_t index = 0; index < eligible.size(); ++index)
          if (packed.assignment.at(index) >= 0)
            totals.at(static_cast<std::size_t>(packed.assignment.at(index))) +=
                components.at(index).cells;
        consider(make_layout(packed.assignment, totals, packed.padding, true));
      }
    }
    return best;
  }

  auto solution = states.end();
  int best_filled = -1;
  for (auto state = states.begin(); state != states.end(); ++state) {
    int filled = 0;
    for (const int total : state->first)
      filled += total;
    if (filled > best_filled) {
      best_filled = filled;
      solution = state;
    }
  }
  const int padding_cells = total_gap_capacity - best_filled;
  if (solution == states.end() || padding_cells < 0 || padding_cells > maximum_padding)
    return std::nullopt;

  NaturalTargetLayoutOrder layout;
  const GapAssignment solution_assignment = assignment_for_node(solution->second);
  layout.padding_cells = padding_cells;
  layout.segments.reserve(lengths.size());
  layout.segments.push_back(main_segment);
  for (std::size_t gap = 0; gap < fixed_segments.size(); ++gap) {
    for (std::size_t index = 0; index < eligible.size(); ++index) {
      if (solution_assignment.at(index) == static_cast<int>(gap))
        layout.segments.push_back(eligible.at(index));
    }
    const std::size_t fixed_segment = fixed_segments.at(gap).second;
    const int padding = gap_capacities.at(gap) - solution->first.at(gap);
    if (padding > 0)
      layout.padding_before_segment.emplace(fixed_segment, padding);
    layout.segments.push_back(fixed_segment);
  }
  for (std::size_t index = 0; index < eligible.size(); ++index) {
    if (solution_assignment.at(index) < 0)
      layout.segments.push_back(eligible.at(index));
  }
  return layout.segments.size() == lengths.size()
             ? std::optional<NaturalTargetLayoutOrder>(std::move(layout))
             : std::nullopt;
}

std::vector<int> segment_lengths(const std::vector<Segment>& segments) {
  std::vector<int> lengths;
  lengths.reserve(segments.size());
  for (const auto& segment : segments) lengths.push_back(segment_cells(segment));
  return lengths;
}

std::optional<NaturalTargetLayoutOrder> layout_order_for_lengths(
    LayoutOrderCache& gap_layout_cache,
    std::vector<int> lengths, std::size_t main_segment,
    const std::vector<NaturalTargetPlacement>& placements,
    std::size_t maximum_states, int maximum_padding,
    const std::vector<NaturalTargetPlacement>& bounded_placements,
    int maximum_bounded_target) {
  if (gap_layout_cache.maximum_entries == 0U) {
    return compute_layout_order_for_targets(
        lengths, main_segment, placements, maximum_states, maximum_padding,
        bounded_placements, maximum_bounded_target);
  }
  const auto placement_key = [](const auto& values) {
    std::vector<LayoutOrderCache::PlacementKey> keys;
    keys.reserve(values.size());
    for (const NaturalTargetPlacement& placement : values) {
      keys.emplace_back(placement.target_segment, placement.target_offset,
                        placement.natural_target, placement.maximum_address);
    }
    return keys;
  };
  LayoutOrderCache::Key key{
      main_segment, maximum_states, maximum_padding, maximum_bounded_target,
      std::move(lengths), placement_key(placements),
      placement_key(bounded_placements)};
  const auto found = gap_layout_cache.entries.find(key);
  if (found != gap_layout_cache.entries.end())
    return found->second;
  auto* slot = LayoutOrderCache::shared_slot(key);
  const bool hit = slot && *slot && (*slot)->first == key;
  auto result = hit ? (*slot)->second : compute_layout_order_for_targets(
      std::get<4>(key), main_segment, placements, maximum_states, maximum_padding,
      bounded_placements, maximum_bounded_target);
  if (slot && !hit) *slot = std::make_unique<LayoutOrderCache::Entry>(key, result);
  if (gap_layout_cache.entries.size() < gap_layout_cache.maximum_entries)
    gap_layout_cache.entries.emplace(std::move(key), result);
  return result;
}

std::optional<NaturalTargetLayoutOrder> layout_order_for_targets(
    LayoutOrderCache& gap_layout_cache,
    const std::vector<Segment>& segments, std::size_t main_segment,
    const std::vector<NaturalTargetPlacement>& placements,
    std::size_t maximum_states, int maximum_padding,
    const std::vector<NaturalTargetPlacement>& bounded_placements = {},
    int maximum_bounded_target = std::numeric_limits<int>::max()) {
  return layout_order_for_lengths(gap_layout_cache, segment_lengths(segments), main_segment,
      placements, maximum_states, maximum_padding, bounded_placements, maximum_bounded_target);
}

struct NaturalTargetLayoutVariant {
  std::vector<Segment> segments;
  NaturalTargetLayoutOrder order;
  std::vector<TransparentSplitBridge> bridges;
  int layout_cost = 0;
};

std::optional<NaturalTargetLayoutVariant>
layout_order_with_optional_split(
    LayoutOrderCache& gap_layout_cache,
    const std::vector<Segment>& segments, std::size_t main_segment,
    const std::vector<NaturalTargetPlacement>& placements,
    std::size_t maximum_states, int maximum_padding,
    std::size_t bridge_command_origin, int maximum_layout_cells,
    const std::vector<NaturalTargetPlacement>& bounded_placements = {},
    int maximum_bounded_target = std::numeric_limits<int>::max(),
    const std::vector<SplitBridgeDonor>& bridge_donors = {},
    bool allow_transactional_trailing_split = false,
    bool allow_main_prefix_split = true) {
  std::optional<NaturalTargetLayoutVariant> best;
  auto consider = [&](std::vector<Segment> trial_segments,
                      NaturalTargetLayoutOrder trial_order,
                      std::vector<TransparentSplitBridge> bridges) {
    const int cost = trial_order.padding_cells + split_bridge_cells(bridges);
    if (best.has_value() &&
        std::tuple{best->layout_cost, best->order.padding_cells,
                   best->bridges.size()} <=
            std::tuple{cost, trial_order.padding_cells, bridges.size()}) {
      return;
    }
    best = NaturalTargetLayoutVariant{
        .segments = std::move(trial_segments),
        .order = std::move(trial_order),
        .bridges = std::move(bridges),
        .layout_cost = cost,
    };
  };

  // A fixed helper may lie inside main's original fallthrough component.
  // Keep its externally rooted prefix at 00 and move only a safe suffix.
  // Charge the ordinary BP pair before composing the existing helper-split
  // search, and disable this fallback recursively: at most one main split.
  const auto finish_with_main_prefix = [&]() {
    if (best.has_value() || !allow_main_prefix_split || maximum_padding < 2 ||
        main_segment >= segments.size())
      return best;
    int first_base = std::numeric_limits<int>::max();
    for (const NaturalTargetPlacement& placement : placements) {
      if (placement.target_segment >= segments.size() ||
          placement.target_offset < 0 ||
          placement.natural_target < placement.target_offset)
        return best;
      if (placement.target_segment != main_segment)
        first_base = std::min(first_base,
                             placement.natural_target - placement.target_offset);
    }
    if (first_base < 3 ||
        first_base >= segment_cells(segments.at(main_segment)))
      return best;
    const int prefix_cells = first_base - 2;
    if (!split_segment_boundary_is_safe(
            segments, main_segment, static_cast<std::size_t>(prefix_cells)))
      return best;
    std::vector<Segment> trial_segments = segments;
    TransparentSplitBridge bridge;
    if (!split_segment_with_bridge(
            trial_segments, main_segment, static_cast<std::size_t>(prefix_cells),
            bridge_command_origin, bridge_command_origin + 1U, bridge))
      return best;
    const std::size_t suffix_segment = trial_segments.size() - 1U;
    const auto remap = [&](std::vector<NaturalTargetPlacement> values) {
      for (NaturalTargetPlacement& placement : values) {
        if (placement.target_segment == main_segment &&
            placement.target_offset >= prefix_cells) {
          placement.target_segment = suffix_segment;
          placement.target_offset -= prefix_cells;
        }
      }
      return values;
    };
    auto trial = layout_order_with_optional_split(
        gap_layout_cache, trial_segments, main_segment, remap(placements), maximum_states,
        maximum_padding - 2, bridge_command_origin + 2U, maximum_layout_cells,
        remap(bounded_placements), maximum_bounded_target, bridge_donors,
        allow_transactional_trailing_split, false);
    if (trial.has_value()) {
      trial->bridges.insert(trial->bridges.begin(), bridge);
      consider(std::move(trial->segments), std::move(trial->order),
               std::move(trial->bridges));
    }
    return best;
  };

  auto try_direct_gap_splits =
      [&](const std::vector<Segment>& base_segments,
          const std::vector<NaturalTargetPlacement>& base_placements,
          const std::vector<TransparentSplitBridge>& base_bridges,
          const std::vector<NaturalTargetPlacement>&
              base_bounded_placements) {
        const int existing_bridge_cells = split_bridge_cells(base_bridges);
        if (main_segment >= base_segments.size() ||
            maximum_padding < existing_bridge_cells + 2) {
          return;
        }

        std::map<std::size_t, int> base_by_segment;
        for (const NaturalTargetPlacement& placement : base_placements) {
          if (placement.target_segment >= base_segments.size())
            return;
          const int base = placement.natural_target - placement.target_offset;
          const auto [found, inserted] =
              base_by_segment.emplace(placement.target_segment, base);
          if (!inserted && found->second != base)
            return;
        }

        std::vector<std::pair<int, std::size_t>> fixed_segments;
        fixed_segments.reserve(base_by_segment.size());
        std::set<std::size_t> anchored_segments;
        for (const auto& [segment, base] : base_by_segment)
          fixed_segments.emplace_back(base, segment), anchored_segments.insert(segment);
        std::sort(fixed_segments.begin(), fixed_segments.end());

        std::set<int> gap_capacities;
        int previous_end = segment_cells(base_segments.at(main_segment));
        for (const auto& [base, segment] : fixed_segments) {
          if (base > previous_end)
            gap_capacities.insert(base - previous_end);
          previous_end = std::max(
              previous_end, base + segment_cells(base_segments.at(segment)));
        }
        if (allow_transactional_trailing_split) {
          const int remaining_split_padding =
              maximum_padding - existing_bridge_cells - 2;
          const int split_layout_cells =
              2 + std::accumulate(
                      base_segments.begin(), base_segments.end(), 0,
                      [](const int cells, const Segment& candidate) {
                        return cells + segment_cells(candidate);
                      });
          // A larger atomic rewrite may temporarily extend beyond the
          // architectural program window before its downstream erasure.  Its
          // final fixed component therefore need not end at that window: the
          // candidate's actual packed cell count defines a useful tail gap.
          // Enumerate only tail sizes admitted by the transaction's explicit
          // growth budget; the caller publishes the layout only after the
          // downstream rewrite and final authoritative proof both succeed.
          for (int padding = 0; padding <= remaining_split_padding; ++padding) {
            const int trailing_gap = split_layout_cells + padding - previous_end;
            if (trailing_gap > 0)
              gap_capacities.insert(trailing_gap);
          }
        }
        if (gap_capacities.empty())
          return;

        std::vector<std::size_t> candidate_segments;
        candidate_segments.reserve(base_segments.size());
        for (std::size_t segment = 0; segment < base_segments.size(); ++segment) {
          if (segment == main_segment)
            continue;
          candidate_segments.push_back(segment);
        }
        const auto bounded_deadline = [&](const std::size_t segment) {
          int deadline = std::numeric_limits<int>::max();
          for (const NaturalTargetPlacement& placement :
               base_bounded_placements) {
            if (placement.target_segment == segment) {
              deadline = std::min(
                  deadline,
                  std::min(maximum_bounded_target, placement.maximum_address) -
                      placement.target_offset);
            }
          }
          return deadline;
        };
        std::stable_sort(candidate_segments.begin(), candidate_segments.end(),
                         [&](const std::size_t left, const std::size_t right) {
          return std::tuple{bounded_deadline(left), left} <
                 std::tuple{bounded_deadline(right), right};
        });

        const auto lengths = segment_lengths(base_segments);
        for (const std::size_t segment : candidate_segments) {
          if (best.has_value() &&
              best->layout_cost <= existing_bridge_cells + 2) {
            return;
          }
          const int length = segment_cells(base_segments.at(segment));
          std::map<int, int> cut_priority;
          const int maximum_cut_slack = std::min(
              maximum_padding - existing_bridge_cells - 2,
              std::max(0, length - 1));
          for (const int gap : gap_capacities) {
            // An exact gap-sized prefix/suffix is only one point on the
            // profitable frontier.  That cut can fall between an address
            // command and its operand even though a nearby cut plus a small
            // amount of padding is both legal and still size-reducing.
            // Enumerate precisely the slack already admitted by the global
            // saving budget; split_segment_with_bridge and the final layout
            // proof continue to reject unsafe boundaries and arrangements.
            for (int slack = 0; slack <= maximum_cut_slack; ++slack) {
              for (const int cut : {gap - 2 - slack,
                                    length - gap + slack}) {
                const auto [existing, inserted] =
                    cut_priority.emplace(cut, slack);
                if (!inserted)
                  existing->second = std::min(existing->second, slack);
              }
            }
          }
          const auto anchored_base = base_by_segment.find(segment);
          if (anchored_base != base_by_segment.end()) {
            // A fixed natural target near the end of the executable address
            // window may head a component that no longer fits contiguously.
            // Keep the target-bearing prefix at its proved base and move only
            // the fallthrough suffix behind an ordinary transparent BP pair.
            // Final CFG/stack/X2 and target-identity validation are shared with
            // every other transparent component split.
            const int available = maximum_layout_cells - anchored_base->second;
            const int boundary_cut = available - 2;
            if (length > available && boundary_cut > 0 &&
                boundary_cut < length) {
              const auto [existing, inserted] =
                  cut_priority.emplace(boundary_cut, -1);
              if (!inserted)
                existing->second = std::min(existing->second, -1);
            }
          }
          std::vector<std::pair<int, int>> cut_candidates;
          cut_candidates.reserve(cut_priority.size());
          for (const auto& [cut, slack] : cut_priority)
            cut_candidates.emplace_back(slack, cut);
          std::sort(cut_candidates.begin(), cut_candidates.end());
          for (const auto& [slack, cut] : cut_candidates) {
            (void)slack;
            if (cut <= 0 || cut >= length ||
                !split_segment_boundary_is_safe(
                    base_segments, segment, static_cast<std::size_t>(cut)))
              continue;
            // The order solver uses only segment lengths. An ordinary
            // bridge adds the jump and its operand to the retained prefix.
            // Delay cloning commands, labels and proof metadata until this
            // exact geometry is feasible, including on a cached rejection.
            auto trial_lengths = lengths;
            trial_lengths[segment] = cut + 2;
            trial_lengths.push_back(length - cut);

            std::vector<NaturalTargetPlacement> trial_placements =
                base_placements;
            std::vector<NaturalTargetPlacement> trial_bounded_placements =
                base_bounded_placements;
            const std::size_t suffix_segment = base_segments.size();
            for (NaturalTargetPlacement& placement : trial_placements) {
              if (placement.target_segment != segment ||
                  placement.target_offset < cut) {
                continue;
              }
              placement.target_segment = suffix_segment;
              placement.target_offset -= cut;
            }
            for (NaturalTargetPlacement& placement :
                 trial_bounded_placements) {
              if (placement.target_segment != segment ||
                  placement.target_offset < cut) {
                continue;
              }
              placement.target_segment = suffix_segment;
              placement.target_offset -= cut;
            }
            const auto trial_order = layout_order_for_lengths(
                gap_layout_cache, std::move(trial_lengths), main_segment, trial_placements, maximum_states,
                maximum_padding - existing_bridge_cells - 2,
                trial_bounded_placements, maximum_bounded_target);
            if (!trial_order.has_value())
              continue;

            std::vector<Segment> trial_segments = base_segments;
            TransparentSplitBridge bridge;
            const auto bridge_origin = bridge_command_origin + base_bridges.size() * 2U;
            if (!split_segment_with_bridge(trial_segments, segment, static_cast<std::size_t>(cut),
                                           bridge_origin, bridge_origin + 1U, bridge))
              continue;
            std::vector<TransparentSplitBridge> bridges = base_bridges;
            bridges.push_back(bridge);
            consider(std::move(trial_segments), *trial_order,
                     std::move(bridges));
            if (best.has_value() &&
                best->layout_cost <= existing_bridge_cells + 2) {
              return;
            }
          }
        }
      };

  const auto ordinary = layout_order_for_targets(
      gap_layout_cache, segments, main_segment, placements, maximum_states, maximum_padding,
      bounded_placements, maximum_bounded_target);
  if (ordinary.has_value()) {
    consider(segments, *ordinary, {});
  }
  if (!ordinary.has_value() || ordinary->padding_cells > 2)
    try_direct_gap_splits(segments, placements, {}, bounded_placements);

  for (const NaturalTargetPlacement& bridge_target : placements) {
    if (bridge_target.target_segment >= segments.size() ||
        bridge_target.target_offset <= 0 ||
        bridge_target.selector_register < 0) {
      continue;
    }
    const std::size_t prefix_cells =
        static_cast<std::size_t>(bridge_target.target_offset);
    if (!split_segment_boundary_is_safe(
            segments, bridge_target.target_segment, prefix_cells,
            bridge_target.selector_register)) {
      continue;
    }
    const std::size_t suffix_origin =
        segments.at(bridge_target.target_segment)
            .cells.at(prefix_cells).value.origin;
    for (const SplitBridgeDonor& donor : bridge_donors) {
      if (donor.selector_register != bridge_target.selector_register ||
          donor.target_origin != suffix_origin) {
        continue;
      }
      const auto donor_location = locate_origin(segments, donor.command_origin);
      if (!donor_location.has_value() ||
          donor_location->first == main_segment ||
          donor_location->first == bridge_target.target_segment ||
          segments.at(donor_location->first).cells.size() != 1U ||
          donor_location->second != 0) {
        continue;
      }
      const bool donor_is_placed =
          std::any_of(placements.begin(), placements.end(),
                      [&](const NaturalTargetPlacement& placement) {
                        return placement.target_segment == donor_location->first;
                      }) ||
          std::any_of(bounded_placements.begin(), bounded_placements.end(),
                      [&](const NaturalTargetPlacement& placement) {
                        return placement.target_segment == donor_location->first;
                      });
      if (donor_is_placed)
        continue;

      std::vector<Segment> trial_segments = segments;
      Cell donated = std::move(
          trial_segments.at(donor_location->first).cells.front());
      trial_segments.erase(trial_segments.begin() +
                           static_cast<std::ptrdiff_t>(donor_location->first));
      const auto remap_segment = [&](std::size_t segment) {
        return segment > donor_location->first ? segment - 1U : segment;
      };
      const std::size_t trial_main = remap_segment(main_segment);
      const std::size_t trial_target_segment =
          remap_segment(bridge_target.target_segment);
      std::vector<NaturalTargetPlacement> trial_placements = placements;
      std::vector<NaturalTargetPlacement> trial_bounded_placements =
          bounded_placements;
      for (NaturalTargetPlacement& placement : trial_placements)
        placement.target_segment = remap_segment(placement.target_segment);
      for (NaturalTargetPlacement& placement : trial_bounded_placements)
        placement.target_segment = remap_segment(placement.target_segment);

      TransparentSplitBridge bridge;
      if (!split_segment_with_bridge(
              trial_segments, trial_target_segment, prefix_cells,
              bridge_command_origin, bridge_command_origin + 1U, bridge,
              bridge_target.selector_register, std::move(donated))) {
        continue;
      }
      const std::size_t suffix_segment = trial_segments.size() - 1U;
      for (NaturalTargetPlacement& placement : trial_placements) {
        if (placement.target_segment != trial_target_segment ||
            placement.target_offset < static_cast<int>(prefix_cells)) {
          continue;
        }
        placement.target_segment = suffix_segment;
        placement.target_offset -= static_cast<int>(prefix_cells);
      }
      for (NaturalTargetPlacement& placement : trial_bounded_placements) {
        if (placement.target_segment != trial_target_segment ||
            placement.target_offset < static_cast<int>(prefix_cells)) {
          continue;
        }
        placement.target_segment = suffix_segment;
        placement.target_offset -= static_cast<int>(prefix_cells);
      }
      const auto trial_order = layout_order_for_targets(
          gap_layout_cache, trial_segments, trial_main, trial_placements, maximum_states,
          maximum_padding, trial_bounded_placements,
          maximum_bounded_target);
      if (trial_order.has_value())
        consider(std::move(trial_segments), *trial_order, {bridge});
    }
  }

  if (maximum_padding >= 1) {
    // A retunable/bounded selector is just as capable of closing the
    // fallthrough edge as a fixed natural selector.  Its final target is the
    // suffix command identity selected by the layout below, and the ordinary
    // preload-rebind/runtime-selector proofs validate that address after the
    // split.  Restricting this search to fixed placements needlessly made a
    // movable target's containing component indivisible.
    std::vector<NaturalTargetPlacement> split_bridge_targets = placements;
    for (const NaturalTargetPlacement& bounded : bounded_placements) {
      const bool duplicate = std::any_of(
          split_bridge_targets.begin(), split_bridge_targets.end(),
          [&](const NaturalTargetPlacement& existing) {
            return existing.target_segment == bounded.target_segment &&
                   existing.target_offset == bounded.target_offset &&
                   existing.selector_register == bounded.selector_register;
          });
      if (!duplicate)
        split_bridge_targets.push_back(bounded);
    }
    for (const NaturalTargetPlacement& bridge_target : split_bridge_targets) {
      if (bridge_target.target_segment >= segments.size() ||
          bridge_target.target_offset <= 0 || bridge_target.selector_register < 0) {
        continue;
      }
      const std::size_t prefix_cells =
          static_cast<std::size_t>(bridge_target.target_offset);
      if (!split_segment_boundary_is_safe(
              segments, bridge_target.target_segment, prefix_cells,
              bridge_target.selector_register))
        continue;
      std::vector<Segment> trial_segments = segments;
      TransparentSplitBridge bridge;
      const bool split = split_segment_with_bridge(
          trial_segments, bridge_target.target_segment, prefix_cells,
          bridge_command_origin, bridge_command_origin + 1U, bridge,
          bridge_target.selector_register);
      if (!split) {
        continue;
      }
      std::vector<NaturalTargetPlacement> trial_placements = placements;
      const std::size_t suffix_segment = trial_segments.size() - 1U;
      for (NaturalTargetPlacement& placement : trial_placements) {
        if (placement.target_segment != bridge_target.target_segment ||
            placement.target_offset < static_cast<int>(prefix_cells)) {
          continue;
        }
        placement.target_segment = suffix_segment;
        placement.target_offset -= static_cast<int>(prefix_cells);
      }
      std::vector<NaturalTargetPlacement> trial_bounded_placements = bounded_placements;
      for (NaturalTargetPlacement& placement : trial_bounded_placements) {
        if (placement.target_segment != bridge_target.target_segment ||
            placement.target_offset < static_cast<int>(prefix_cells)) {
          continue;
        }
        placement.target_segment = suffix_segment;
        placement.target_offset -= static_cast<int>(prefix_cells);
      }
      const auto trial_order = layout_order_for_targets(
          gap_layout_cache, trial_segments, main_segment, trial_placements, maximum_states,
          maximum_padding - 1, trial_bounded_placements,
          maximum_bounded_target);
      if (trial_order.has_value())
        consider(trial_segments, *trial_order, {bridge});
      if (!trial_order.has_value() || trial_order->padding_cells > 2)
        try_direct_gap_splits(trial_segments, trial_placements, {bridge},
                              trial_bounded_placements);
    }
  }

  if (!bounded_placements.empty())
    return finish_with_main_prefix();

  if (maximum_padding < 2 || placements.size() < 2U ||
      main_segment >= segments.size()) {
    return finish_with_main_prefix();
  }

  std::map<std::size_t, int> base_by_segment;
  for (const NaturalTargetPlacement& placement : placements) {
    if (placement.target_segment >= segments.size() ||
        placement.target_segment == main_segment || placement.target_offset < 0 ||
        placement.natural_target < placement.target_offset) {
      return finish_with_main_prefix();
    }
    const int base = placement.natural_target - placement.target_offset;
    const auto [found, inserted] =
        base_by_segment.emplace(placement.target_segment, base);
    if (!inserted && found->second != base)
      return finish_with_main_prefix();
  }

  std::vector<std::pair<int, std::size_t>> fixed_segments;
  fixed_segments.reserve(base_by_segment.size());
  for (const auto& [segment, base] : base_by_segment)
    fixed_segments.emplace_back(base, segment);
  std::sort(fixed_segments.begin(), fixed_segments.end());

  std::set<std::pair<std::size_t, std::size_t>> split_candidates;
  for (std::size_t index = 1; index < fixed_segments.size(); ++index) {
    const auto [base, segment] = fixed_segments.at(index - 1U);
    const int next_base = fixed_segments.at(index).first;
    const int prefix_cells = next_base - base - 2;
    if (base + segment_cells(segments.at(segment)) > next_base &&
        prefix_cells > 0 &&
        prefix_cells < segment_cells(segments.at(segment))) {
      split_candidates.emplace(segment,
                               static_cast<std::size_t>(prefix_cells));
    }
  }

  for (const auto& [segment, prefix_cells] : split_candidates) {
    if (!split_segment_boundary_is_safe(segments, segment, prefix_cells))
      continue;
    std::vector<Segment> trial_segments = segments;
    TransparentSplitBridge bridge;
    if (!split_segment_with_bridge(
            trial_segments, segment, prefix_cells, bridge_command_origin,
            bridge_command_origin + 1U, bridge)) {
      continue;
    }

    std::vector<NaturalTargetPlacement> trial_placements = placements;
    const std::size_t suffix_segment = trial_segments.size() - 1U;
    for (NaturalTargetPlacement& placement : trial_placements) {
      if (placement.target_segment != segment ||
          placement.target_offset < static_cast<int>(prefix_cells)) {
        continue;
      }
      placement.target_segment = suffix_segment;
      placement.target_offset -= static_cast<int>(prefix_cells);
    }
    const auto trial_order = layout_order_for_targets(
        gap_layout_cache, trial_segments, main_segment, trial_placements, maximum_states,
        maximum_padding - 2);
    if (trial_order.has_value())
      consider(std::move(trial_segments), *trial_order, {bridge});
  }
  return finish_with_main_prefix();
}

std::vector<MachineItem> flatten_segments(
    const std::vector<Segment>& segments, const std::vector<std::size_t>& order,
    const std::map<std::size_t, int>& padding_before_segment,
    std::map<std::size_t, std::size_t>& new_item_by_origin) {
  std::vector<MachineItem> result;
  for (const std::size_t segment_index : order) {
    const auto padding = padding_before_segment.find(segment_index);
    if (padding != padding_before_segment.end()) {
      for (int cell = 0; cell < padding->second; ++cell) {
        MachineItem spacer = MachineItem::op(0x54, opcode_by_code(0x54).name);
        spacer.roles.push_back("natural-target-component-layout:padding");
        result.push_back(std::move(spacer));
      }
    }
    for (const Cell& cell : segments.at(segment_index).cells) {
      for (const OwnedItem& label : cell.labels) {
        new_item_by_origin.emplace(label.origin, result.size());
        result.push_back(label.item);
      }
      new_item_by_origin.emplace(cell.value.origin, result.size());
      result.push_back(cell.value.item);
    }
  }
  return result;
}

std::map<std::size_t, int> origin_addresses(
    const std::vector<MachineItem>& items,
    const std::map<std::size_t, std::size_t>& new_item_by_origin) {
  const ArtifactIndex index = index_artifact(items);
  std::map<std::size_t, int> result;
  for (const auto& [origin, item_index] : new_item_by_origin) {
    if (item_index < index.item_addresses.size())
      result.emplace(origin, index.item_addresses.at(item_index));
  }
  return result;
}

bool retarget_direct_references(
    std::vector<MachineItem>& items, const std::vector<DirectReference>& references,
    const std::set<std::size_t>& removed_operands,
    const std::map<std::size_t, std::size_t>& new_item_by_origin,
    const std::map<std::size_t, int>& new_address_by_origin, AddressSpaceModel model) {
  for (const DirectReference& reference : references) {
    if (removed_operands.contains(reference.operand))
      continue;
    const auto operand = new_item_by_origin.find(reference.operand);
    const auto target = new_address_by_origin.find(reference.target);
    if (operand == new_item_by_origin.end() || target == new_address_by_origin.end())
      return false;
    MachineItem& address = items.at(operand->second);
    if (address.kind != MachineItemKind::Address)
      return false;
    if (reference.preserved_formal_opcode &&
        target->second != formal_address_info(*reference.preserved_formal_opcode, model).actual)
      return false;
    address.target = target->second;
    address.formal_opcode = reference.preserved_formal_opcode;
  }
  return true;
}

bool retarget_indirect_facts(
    std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& original_flow,
    const std::map<std::size_t, std::size_t>& new_item_by_origin,
    const std::map<std::size_t, int>& new_address_by_origin,
    const std::vector<NaturalTargetFlowRewrite>& converted_flows,
    const std::vector<DisplacedIndirectFlowRewrite>& displaced_flows,
    const std::vector<NaturalTargetAnchorCandidate>& anchors,
    const std::vector<TransparentTrampoline>& trampolines,
    const std::set<std::size_t>& removed_indirect_flow_commands) {
  std::map<int, std::size_t> selected_physical_targets;
  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    const std::optional<std::size_t> physical =
        physical_target_origin(anchor, trampolines);
    if (!physical.has_value() ||
        !selected_physical_targets
             .emplace(anchor.selector.register_index, *physical)
             .second) {
      return false;
    }
  }
  std::set<std::size_t> displaced_commands;
  for (const DisplacedIndirectFlowRewrite& rewrite : displaced_flows)
    displaced_commands.insert(rewrite.command_origin);
  for (const auto& [flow_origin, targets] : original_flow.indirect_flow_targets) {
    if (displaced_commands.contains(flow_origin) ||
        removed_indirect_flow_commands.contains(flow_origin))
      continue;
    const auto command = new_item_by_origin.find(flow_origin);
    if (command == new_item_by_origin.end())
      return false;
    const MachineItem& rewritten_command = items.at(command->second);
    if (rewritten_command.kind != MachineItemKind::Op ||
        !is_indirect_flow(rewritten_command.opcode)) {
      return false;
    }
    const auto selected =
        selected_physical_targets.find(encoded_register(rewritten_command.opcode));
    std::vector<IrTarget> rebound;
    rebound.reserve(targets.size());
    for (const PostLayoutCommandIdentity& target : targets) {
      const std::size_t target_origin =
          selected == selected_physical_targets.end() ? target.item_index
                                                      : selected->second;
      const auto address = new_address_by_origin.find(target_origin);
      if (address == new_address_by_origin.end())
        return false;
      rebound.emplace_back(address->second);
    }
    items.at(command->second).indirect_flow_targets = std::move(rebound);
  }
  for (const DisplacedIndirectFlowRewrite& rewrite : displaced_flows) {
    const auto operand = new_item_by_origin.find(rewrite.operand_origin);
    const auto target = new_address_by_origin.find(rewrite.target_origin);
    if (operand == new_item_by_origin.end() ||
        target == new_address_by_origin.end()) {
      return false;
    }
    MachineItem& address = items.at(operand->second);
    if (address.kind != MachineItemKind::Address)
      return false;
    address.target = target->second;
    address.formal_opcode.reset();
  }
  for (const NaturalTargetFlowRewrite& rewrite : converted_flows) {
    const auto command = new_item_by_origin.find(rewrite.original_command_item);
    const auto anchor = std::find_if(
        anchors.begin(), anchors.end(), [&](const NaturalTargetAnchorCandidate& candidate) {
          return candidate.selector.register_name == rewrite.selector_register &&
                 candidate.target_origin == rewrite.original_target_item;
        });
    if (anchor == anchors.end())
      return false;
    const std::optional<std::size_t> physical =
        physical_target_origin(*anchor, trampolines);
    if (!physical.has_value())
      return false;
    const auto target = new_address_by_origin.find(*physical);
    if (command == new_item_by_origin.end() || target == new_address_by_origin.end())
      return false;
    items.at(command->second).indirect_flow_targets =
        std::vector<IrTarget>{target->second};
  }
  return true;
}

bool retarget_trampolines(
    std::vector<MachineItem>& items,
    const std::map<std::size_t, std::size_t>& new_item_by_origin,
    const std::map<std::size_t, int>& new_address_by_origin,
    const std::vector<TransparentTrampoline>& trampolines) {
  for (const TransparentTrampoline& trampoline : trampolines) {
    const auto operand = new_item_by_origin.find(trampoline.operand_origin);
    const auto target = new_address_by_origin.find(trampoline.target_origin);
    if (operand == new_item_by_origin.end() || target == new_address_by_origin.end())
      return false;
    MachineItem& address = items.at(operand->second);
    if (address.kind != MachineItemKind::Address)
      return false;
    address.target = target->second;
    address.formal_opcode.reset();
  }
  return true;
}

bool retarget_split_bridges(
    std::vector<MachineItem>& items,
    const std::map<std::size_t, std::size_t>& new_item_by_origin,
    const std::map<std::size_t, int>& new_address_by_origin,
    const std::vector<TransparentSplitBridge>& bridges) {
  for (const TransparentSplitBridge& bridge : bridges) {
    const auto command = new_item_by_origin.find(bridge.command_origin);
    const auto target = new_address_by_origin.find(bridge.target_origin);
    if (command == new_item_by_origin.end() || target == new_address_by_origin.end())
      return false;
    MachineItem& jump = items.at(command->second);
    if (bridge.selector_register >= 0) {
      if (jump.kind != MachineItemKind::Op ||
          jump.opcode != 0x80 + bridge.selector_register) {
        return false;
      }
      jump.indirect_flow_targets = std::vector<IrTarget>{target->second};
      continue;
    }
    if (!bridge.operand_origin.has_value())
      return false;
    const auto operand = new_item_by_origin.find(*bridge.operand_origin);
    if (operand == new_item_by_origin.end())
      return false;
    MachineItem& address = items.at(operand->second);
    if (address.kind != MachineItemKind::Address)
      return false;
    address.target = target->second;
    address.formal_opcode.reset();
  }
  return true;
}

bool decimal_digits(std::string_view text) {
  return !text.empty() && std::all_of(text.begin(), text.end(), [](char ch) {
           return ch >= '0' && ch <= '9';
         });
}

std::optional<std::string> rebind_stable_decimal_value(std::string_view value,
                                                       int target) {
  if (target < 0)
    return std::nullopt;
  const std::size_t dot = value.find('.');
  const std::string_view integer = value.substr(0, dot);
  if (!decimal_digits(integer))
    return std::nullopt;
  std::string suffix;
  if (dot != std::string_view::npos) {
    const std::string_view fraction = value.substr(dot + 1U);
    if (!decimal_digits(fraction))
      return std::nullopt;
    suffix = "." + std::string(fraction);
  }
  return std::to_string(target) + suffix;
}

std::optional<std::size_t> canonical_decimal_integer_width(std::string_view value) {
  const std::size_t dot = value.find('.');
  const std::string_view integer = value.substr(0, dot);
  if (!decimal_digits(integer) || (integer.size() > 1U && integer.front() == '0'))
    return std::nullopt;
  return integer.size();
}

bool fractional_projection_survives_rebind(std::string_view old_value,
                                           std::string_view new_value) {
  const std::size_t old_dot = old_value.find('.');
  const std::size_t new_dot = new_value.find('.');
  if (old_dot == std::string_view::npos || new_dot == std::string_view::npos)
    return old_dot == new_dot;
  const std::optional<std::size_t> old_width =
      canonical_decimal_integer_width(old_value);
  const std::optional<std::size_t> new_width =
      canonical_decimal_integer_width(new_value);
  if (!old_width.has_value() || !new_width.has_value() || *old_width != *new_width)
    return false;
  // MK-61 retains a fixed-width mantissa.  Equal canonical integer widths and
  // an identical textual suffix therefore retain, truncate, and round exactly
  // the same fractional digits.  A width change must fail closed: merely
  // copying the suffix can otherwise change К{x} for long decimal literals.
  return old_value.substr(old_dot) == new_value.substr(new_dot);
}

bool direct_recall_of(const MachineItem& item, int register_index_value) {
  if (item.kind != MachineItemKind::Op)
    return false;
  if (register_index_value == 0 && item.opcode == 0x6f)
    return true;
  return item.opcode == 0x60 + register_index_value;
}

NonFlowUseProjection prove_fractional_nonflow_projection(
    const std::vector<MachineItem>& items, int register_index_value) {
  NonFlowUseProjection result{.proved = true};
  const OpcodeInfo& fractional = opcode_by_code(kFractionalPartOpcode);
  if (fractional.stack_effect != StackEffect::Preserves ||
      fractional.x2_effect != X2Effect::Preserves) {
    result.proved = false;
    return result;
  }
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind != MachineItemKind::Op)
      continue;
    if (is_indirect_flow(item.opcode) && encoded_register(item.opcode) == register_index_value)
      continue;
    if (indirect_memory_uses_register(item, register_index_value)) {
      result.proved = false;
      return result;
    }
    if (!direct_recall_of(item, register_index_value))
      continue;
    if (item.manual_interaction.has_value()) {
      result.proved = false;
      return result;
    }
    const std::optional<std::size_t> next = next_cell_item(items, item_index);
    if (!next.has_value() || items.at(*next).kind != MachineItemKind::Op ||
        items.at(*next).opcode != kFractionalPartOpcode ||
        items.at(*next).manual_interaction.has_value()) {
      result.proved = false;
      return result;
    }
    const OpcodeInfo& recall = opcode_by_code(item.opcode);
    if (recall.stack_effect != StackEffect::Shifts ||
        recall.x2_effect != X2Effect::Affects) {
      result.proved = false;
      return result;
    }
    result.has_fractional_recall = true;
  }
  return result;
}

bool prove_numeric_nonflow_projection(const std::vector<MachineItem>& items,
                                      int register_index_value) {
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind != MachineItemKind::Op)
      continue;
    if (is_indirect_flow(item.opcode) && encoded_register(item.opcode) == register_index_value)
      continue;
    if (indirect_memory_uses_register(item, register_index_value))
      return false;
    if (!direct_recall_of(item, register_index_value))
      continue;
    const std::optional<std::size_t> next = next_cell_item(items, item_index);
    if (!next.has_value() || items.at(*next).kind != MachineItemKind::Op ||
        items.at(*next).opcode < 0x10 || items.at(*next).opcode > 0x13 ||
        items.at(*next).manual_interaction.has_value()) {
      return false;
    }
  }
  return true;
}

std::optional<std::size_t> target_origin_for_flow_use(
    const AuthoritativePostLayoutControlFlow& flow, std::size_t use) {
  const auto targets = flow.indirect_flow_targets.find(use);
  if (targets == flow.indirect_flow_targets.end() || targets->second.size() != 1U)
    return std::nullopt;
  return targets->second.front().item_index;
}

bool preload_value_targets(const std::string& register_name_value,
                           const std::string& value, int target,
                           AddressSpaceModel model) {
  if (!has_proved_address_projection(value))
    return false;
  try {
    const std::optional<IndirectAddressEvaluation> evaluated = evaluate_indirect_address(
        register_name_value, value, IndirectOperationKind::Flow, model);
    return evaluated.has_value() && evaluated->actual_flow_target == target;
  } catch (const std::exception&) {
    return false;
  }
}

bool rebind_preloads(
    const std::vector<MachineItem>& original_items,
    const AuthoritativePostLayoutControlFlow& original_flow,
    const std::map<std::size_t, int>& original_address_by_origin,
    const std::map<std::size_t, int>& new_address_by_origin,
    const std::vector<SelectorCandidate>& selectors,
    const std::vector<NaturalTargetAnchorCandidate>& anchors,
    const std::vector<DisplacedIndirectFlowRewrite>& displaced_flows,
    const std::vector<TransparentTrampoline>& trampolines,
    const std::vector<NaturalTargetDeferredSelectorReconciliation>&
        deferred_selector_reconciliations,
    AddressSpaceModel model, std::vector<PreloadReport>& preloads,
    std::vector<NaturalTargetPreloadRewrite>& rewrites,
    std::string* failure = nullptr) {
  const auto original_preloads = preloads;
  const auto reject = [&](std::string reason) {
    if (failure != nullptr)
      *failure = std::move(reason);
    return false;
  };
  bool unique = false;
  std::map<std::string, std::size_t> preload_by_register =
      preload_index(preloads, unique);
  if (!unique)
    return reject("preloads are not unique by register");

  std::map<int, const NaturalTargetAnchorCandidate*> selected_by_register;
  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    if (!selected_by_register
             .emplace(anchor.selector.register_index, &anchor)
             .second) {
      return reject("multiple anchors use the same selector register");
    }
  }

  std::set<std::size_t> displaced_commands;
  for (const DisplacedIndirectFlowRewrite& rewrite : displaced_flows)
    displaced_commands.insert(rewrite.command_origin);

  std::map<int, std::set<std::size_t>> required_targets;
  for (std::size_t item_index = 0; item_index < original_items.size(); ++item_index) {
    const MachineItem& item = original_items.at(item_index);
    if (item.kind != MachineItemKind::Op || !is_indirect_flow(item.opcode))
      continue;
    if (displaced_commands.contains(item_index))
      continue;
    const int reg = encoded_register(item.opcode);
    if (is_proved_dynamic_selector_consumer(item))
      continue;
    const std::optional<std::size_t> target =
        target_origin_for_flow_use(original_flow, item_index);
    if (!target.has_value())
      return reject("an original indirect flow has no unique target");
    const auto selected = selected_by_register.find(reg);
    if (selected != selected_by_register.end()) {
      const std::optional<std::size_t> physical =
          physical_target_origin(*selected->second, trampolines);
      if (!physical.has_value())
        return reject("a selected trampoline has no physical target");
      required_targets[reg].insert(*physical);
    } else {
      required_targets[reg].insert(*target);
    }
  }
  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    const std::optional<std::size_t> physical =
        physical_target_origin(anchor, trampolines);
    if (!physical.has_value())
      return reject("an anchor has no physical target");
    required_targets[anchor.selector.register_index].insert(*physical);
  }

  for (const auto& [reg, target_origins] : required_targets) {
    if (reg < 7 || reg > 0x0e || target_origins.size() != 1U)
      return reject("selector register does not have one required target");
    const auto runtime_selected = selected_by_register.find(reg);
    if (runtime_selected != selected_by_register.end() &&
        runtime_selected->second->selector.rebindable_late_bound_decimal_charge) {
      if (!runtime_selected->second->runtime_target_label.has_value())
        return reject("late-bound selector target has no symbolic label");
      continue;
    }
    const bool written = register_is_written(original_items, original_flow, reg);
    const bool sign_toggle_written =
        written && register_written_only_by_uninterruptible_sign_toggles(
                       original_items, original_flow, reg);
    if (written && !sign_toggle_written)
      return reject("selector register " + register_name(reg) +
                    " is written at runtime");
    const std::string name = register_name(reg);
    const auto preload = preload_by_register.find(name);
    if (preload == preload_by_register.end())
      return reject("selector register has no preload");
    if (!is_literal_runtime_preload(preloads.at(preload->second)))
      return reject("selector preload is not a runtime literal");
    const std::size_t target_origin = *target_origins.begin();
    std::size_t original_target_origin = target_origin;
    const auto selected = selected_by_register.find(reg);
    if (selected != selected_by_register.end() &&
        selected->second->via_trampoline) {
      original_target_origin = selected->second->target_origin;
    }
    const auto old_target = original_address_by_origin.find(original_target_origin);
    const auto new_target = new_address_by_origin.find(target_origin);
    if (old_target == original_address_by_origin.end() ||
        new_target == new_address_by_origin.end()) {
      return reject("selector target identity was lost during layout");
    }
    const std::string old_value = preloads.at(preload->second).value;
    const SelectorCandidate* relocation_selector =
        selected == selected_by_register.end() ? nullptr : &selected->second->selector;
    // Moving one anchored component can also relocate targets of unrelated
    // indirect flows that were already present in the artifact. Reuse their
    // independently proved flexible selector facts instead of treating them
    // as fixed decimal preloads merely because they are not selected anchors
    // in this transaction.
    if (relocation_selector == nullptr) {
      const auto rebindable = std::find_if(
          selectors.begin(), selectors.end(), [&](const SelectorCandidate& candidate) {
            return candidate.register_index == reg && selector_is_flexible(candidate);
          });
      if (rebindable != selectors.end())
        relocation_selector = &*rebindable;
    }

    // Existing typed facts must describe the exact delivered selector before
    // relocation; otherwise a preload report cannot be elevated into a proof.
    const std::vector<std::size_t> original_uses =
        indirect_flow_uses(original_items, reg);
    const bool had_original_flow_use =
        std::any_of(original_uses.begin(), original_uses.end(),
                    [&](std::size_t use) {
                      return !displaced_commands.contains(use) &&
                             !is_late_bound_selector_consumer(
                                 original_items.at(use));
                    });
    bool deferred_reconciliation = false;
    if (had_original_flow_use) {
      if (!preload_value_targets(name, old_value, old_target->second, model)) {
        deferred_reconciliation =
            preload_value_targets(name, old_value, new_target->second, model) &&
            std::all_of(
                original_uses.begin(), original_uses.end(),
                [&](std::size_t use) {
                  if (displaced_commands.contains(use) ||
                      is_late_bound_selector_consumer(original_items.at(use))) {
                    return true;
                  }
                  const std::optional<std::size_t> use_target =
                      target_origin_for_flow_use(original_flow, use);
                  return use_target.has_value() &&
                         *use_target == original_target_origin &&
                         std::any_of(
                             deferred_selector_reconciliations.begin(),
                             deferred_selector_reconciliations.end(),
                             [&](const NaturalTargetDeferredSelectorReconciliation&
                                     reconciliation) {
                               return reconciliation.source_item == use &&
                                      reconciliation.target_item == *use_target &&
                                      reconciliation.final_target_address ==
                                          new_target->second;
                             });
                });
        if (!deferred_reconciliation) {
          return reject("original preload does not decode to its typed target: R" +
                        name + " temporary=" +
                        std::to_string(old_target->second) + " final=" +
                        std::to_string(new_target->second) + " uses=" +
                        std::to_string(original_uses.size()) + " contracts=" +
                        std::to_string(
                            deferred_selector_reconciliations.size()));
        }
      }
    }
    if (sign_toggle_written) {
      // The register alternates between ±(preload magnitude) at runtime, so
      // its decode must reach the (possibly relocated) target under both
      // signs, and the preload value itself must never be rewritten.
      if (had_original_flow_use && !deferred_reconciliation &&
          !preload_value_targets(name, negated_literal_spelling(old_value),
                                 old_target->second, model)) {
        return reject("sign-toggled selector does not decode to its typed target when negated");
      }
      if (had_original_flow_use && deferred_reconciliation &&
          !preload_value_targets(name, negated_literal_spelling(old_value),
                                 new_target->second, model)) {
        return reject(
            "deferred sign-toggled selector does not decode to its final target");
      }
      if (!sign_toggle_decode_is_invariant(name, old_value, new_target->second, model))
        return reject("sign-toggled selector preload cannot be rebound");
      continue;
    }
    if (preload_value_targets(name, old_value, new_target->second, model))
      continue;

    if (relocation_selector != nullptr && relocation_selector->rebindable_address) {
      if (register_has_nonflow_use(original_items, reg))
        return reject("an address-only selector has a non-flow use");
      const std::optional<std::string> rebound = new_target->second > 99
          ? rebind_stable_preloaded_indirect_flow_selector(
                original_items,original_preloads.at(preload->second),original_flow,
                old_target->second,new_target->second,model,&original_preloads)
          : std::optional<std::string>{std::to_string(new_target->second)};
      if (!rebound || !preload_value_targets(name, *rebound, new_target->second, model))
        return reject("rebound address-only preload R" + name + "=" + rebound.value_or("<unencodable>") +
                      " does not decode to target " +
                      std::to_string(new_target->second));
      preloads.at(preload->second).value = *rebound;
      rewrites.push_back(NaturalTargetPreloadRewrite{
          .register_name = name,
          .old_value = old_value,
          .new_value = *rebound,
          .fractional_projection_only = false,
      });
      continue;
    }
    if (relocation_selector != nullptr &&
        relocation_selector->rebindable_natural_fractional_prefix.has_value()) {
      const std::optional<std::string> proved_family =
          preloads.at(preload->second).retunable_natural_fractional_prefix.has_value()
              ? proved_natural_fractional_selector_family(
                    original_items, reg, old_value,
                    *preloads.at(preload->second)
                         .retunable_natural_fractional_prefix)
              : std::nullopt;
      if (!proved_family.has_value() ||
          *proved_family !=
              *relocation_selector->rebindable_natural_fractional_prefix) {
        return reject("natural fractional selector family was not proved");
      }
      const std::optional<std::string> rebound =
          natural_fractional_selector_family_value(*proved_family,
                                                   new_target->second);
      if (!rebound.has_value() ||
          !preload_value_targets(name, *rebound, new_target->second, model)) {
        return reject("rebound natural fractional selector does not decode to its target");
      }
      preloads.at(preload->second).value = *rebound;
      rewrites.push_back(NaturalTargetPreloadRewrite{
          .register_name = name,
          .old_value = old_value,
          .new_value = *rebound,
          .fractional_projection_only = false,
      });
      continue;
    }
    if (selected != selected_by_register.end() &&
        selected->second->selector.value.has_value()) {
      const std::optional<NaturalFractionalSelectorEncoding> natural =
          natural_fractional_selector_encoding(old_value);
      if (natural.has_value() && natural->target == new_target->second &&
          natural->delivered_value == *selected->second->selector.value &&
          preload_value_targets(name, *selected->second->selector.value,
                                new_target->second, model) &&
          prove_numeric_nonflow_projection(original_items, reg)) {
        preloads.at(preload->second).value = *selected->second->selector.value;
        rewrites.push_back(NaturalTargetPreloadRewrite{
            .register_name = name,
            .old_value = old_value,
            .new_value = *selected->second->selector.value,
            .fractional_projection_only = false,
        });
        continue;
      }
    }

    const NonFlowUseProjection projection =
        prove_fractional_nonflow_projection(original_items, reg);
    if (!projection.proved) {
      const auto masked = rebind_stable_preloaded_indirect_flow_selector(
          original_items, original_preloads.at(preload->second), original_flow,
          old_target->second, new_target->second, model, &original_preloads);
      if (masked) {
        preloads.at(preload->second).value = *masked;
        rewrites.push_back(NaturalTargetPreloadRewrite{
            .register_name = name, .old_value = old_value, .new_value = *masked,
            .fractional_projection_only = false});
        continue;
      }
      return reject("non-flow selector projection was not proved for R" + name +
                    "=" + old_value + " old-target=" +
                    std::to_string(old_target->second) + " new-target=" +
                    std::to_string(new_target->second));
    }
    const std::optional<std::string> rebound = new_target->second > 99
        ? rebind_stable_preloaded_indirect_flow_selector(
              original_items, original_preloads.at(preload->second), original_flow,
              old_target->second, new_target->second, model, &original_preloads)
        : rebind_stable_decimal_value(old_value, new_target->second);
    if (!rebound.has_value() ||
        !preload_value_targets(name, *rebound, new_target->second, model))
      return reject("stable decimal preload cannot be rebound to its target");
    if (projection.has_fractional_recall &&
        !fractional_projection_survives_rebind(old_value, *rebound)) {
      return reject("fractional non-flow projection changes after rebinding");
    }
    preloads.at(preload->second).value = *rebound;
    rewrites.push_back(NaturalTargetPreloadRewrite{
        .register_name = name,
        .old_value = old_value,
        .new_value = *rebound,
        .fractional_projection_only = projection.has_fractional_recall,
    });
  }
  return true;
}

int count_moved_segments(const std::vector<std::size_t>& order) {
  int moved = 0;
  for (std::size_t position = 0; position < order.size(); ++position) {
    if (order.at(position) != position)
      ++moved;
  }
  return moved;
}

std::optional<std::size_t> origin_for_item(
    const std::map<std::size_t, std::size_t>& origin_by_item,
    std::size_t item_index) {
  const auto found = origin_by_item.find(item_index);
  return found == origin_by_item.end() ? std::nullopt
                                       : std::optional<std::size_t>(found->second);
}

std::optional<int> trace_counter_domain(std::optional<int> counter, AddressSpaceModel model) {
  if (!counter) return 0; // Unplaced linear code is not a guessed physical alias.
  try {
    const auto info = formal_address_info(*counter, model);
    if (info.kind == FormalAddressKind::Official) return 0;
    if (info.one_command || info.extra) return std::nullopt;
    return 1000 * static_cast<int>(info.kind) + info.ordinal - info.actual;
  } catch (const std::exception&) { return std::nullopt; }
}

template <class Visit>
bool visit_trace_graph_rows(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::map<std::size_t, std::size_t>& origin_by_item,
    AddressSpaceModel model,
    const std::map<std::size_t, std::size_t>* transparent_aliases,
    Visit visit) {
  if (!flow.proved ||
      flow.execution_states.size() != flow.execution_edges.size())
    return false;
  std::vector<std::size_t> physical_items;
  physical_items.reserve(items.size());
  for (std::size_t at = 0; at < items.size(); ++at)
    if (items[at].kind != MachineItemKind::Label) physical_items.push_back(at);
  const auto canonical_origin = [&](std::size_t origin) {
    if (transparent_aliases) {
      const auto found = transparent_aliases->find(origin);
      if (found != transparent_aliases->end()) return found->second;
    }
    return origin;
  };
  // Only independently proved transparent jumps can stutter. Follow the real
  // execution edge, retaining its counter and every return frame; never
  // reconstruct fallthrough from a physical address.
  const auto retained_state = [&](std::size_t state) -> std::optional<std::size_t> {
    if (!transparent_aliases || transparent_aliases->empty())
      return state < flow.execution_states.size() ? std::optional{state} : std::nullopt;
    std::set<std::size_t> seen;
    for (;;) {
      if (state >= flow.execution_states.size() || !seen.insert(state).second)
        return std::nullopt;
      const auto at = flow.execution_states[state].item_index;
      const auto origin = origin_for_item(origin_by_item, at);
      if (!origin || at >= items.size()) return std::nullopt;
      if (!transparent_aliases->contains(*origin)) return state;
      if (items[at].kind != MachineItemKind::Op ||
          (items[at].opcode != kJumpOpcode && (items[at].opcode & 0xf0) != 0x80) ||
          flow.execution_edges[state].size() != 1U)
        return std::nullopt;
      const auto next = flow.execution_edges[state].front().target_state;
      if (next >= flow.execution_states.size()) return std::nullopt;
      const auto& before = flow.execution_states[state];
      const auto& after = flow.execution_states[next];
      const auto target = origin_for_item(origin_by_item, after.item_index);
      if (!target || *target != transparent_aliases->at(*origin) ||
          before.return_stack != after.return_stack ||
          before.formal_return_stack != after.formal_return_stack)
        return std::nullopt;
      state = next;
    }
  };
  std::vector<std::optional<TraceState>> projected_states(flow.execution_states.size());
  const auto projected = [&](std::size_t state) -> const TraceState* {
    if (state >= flow.execution_states.size()) return nullptr;
    auto& slot = projected_states[state];
    if (slot) return &*slot;
    const auto& execution = flow.execution_states[state];
    const auto origin = origin_for_item(origin_by_item, execution.item_index);
    const auto mode = trace_counter_domain(execution.formal_opcode, model);
    if (!origin || !mode || execution.return_stack.size() != execution.formal_return_stack.size())
      return nullptr;
    TraceState result{.command = *origin, .counter_domain = *mode};
    for (std::size_t n = 0; n < execution.return_stack.size(); ++n) {
      const int address = execution.return_stack[n];
      if (address < 0 || static_cast<std::size_t>(address) >= physical_items.size())
        return nullptr;
      const auto item = physical_items[static_cast<std::size_t>(address)];
      if (items[item].kind != MachineItemKind::Op) return nullptr;
      const auto frame = origin_for_item(origin_by_item, item);
      const auto frame_mode = trace_counter_domain(execution.formal_return_stack[n], model);
      if (!frame || !frame_mode) return nullptr;
      result.returns.push_back(canonical_origin(*frame));
      result.return_domains.push_back(*frame_mode);
    }
    slot = std::move(result);
    return &*slot;
  };
  for (std::size_t state = 0; state < flow.execution_states.size(); ++state) {
    const auto retained = retained_state(state);
    if (!retained) return false;
    if (*retained != state) continue;
    const auto source = projected(state);
    const auto at = flow.execution_states[state].item_index;
    if (!source || at >= items.size() || items[at].kind != MachineItemKind::Op)
      return false;
    const auto& item = items[at];
    std::vector<TraceEdge> edges;
    edges.reserve(flow.execution_edges[state].size());
    for (const auto& edge : flow.execution_edges[state]) {
      const auto target_state = retained_state(edge.target_state);
      const auto target = target_state ? projected(*target_state) : nullptr;
      if (!target) return false;
      TraceEdgeKind kind;
      switch (edge.kind) {
      case PostLayoutExecutionEdgeKind::Fallthrough:
        kind = is_direct_conditional(item.opcode) || is_indirect_conditional(item.opcode)
            ? TraceEdgeKind::Fallthrough : TraceEdgeKind::Next;
        break;
      case PostLayoutExecutionEdgeKind::DirectTarget:
      case PostLayoutExecutionEdgeKind::IndirectTarget:
        kind = item.opcode == kCallOpcode || is_indirect_call(item.opcode)
            ? TraceEdgeKind::Call : TraceEdgeKind::Taken;
        break;
      case PostLayoutExecutionEdgeKind::Return: kind = TraceEdgeKind::Next; break;
      case PostLayoutExecutionEdgeKind::Resume: kind = TraceEdgeKind::Resume; break;
      default: return false;
      }
      edges.push_back({.kind = kind, .target = *target});
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    if (!visit(*source, std::move(edges))) return false;
  }
  return true;
}

std::optional<TraceGraph> build_trace_graph(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::map<std::size_t, std::size_t>& origin_by_item,
    AddressSpaceModel model, int maximum_states,
    const std::map<std::size_t, std::size_t>* transparent_aliases = nullptr) {
  if (maximum_states <= 0) return std::nullopt;
  TraceGraph graph;
  if (!visit_trace_graph_rows(items, flow, origin_by_item, model, transparent_aliases,
      [&](const TraceState& source, std::vector<TraceEdge>&& edges) {
    const auto [found, inserted] = graph.try_emplace(source, std::move(edges));
    // A quotient must be deterministic with respect to the retained context.
    // Never hide different hardware continuations by unioning their edges.
    return (inserted || found->second == edges) &&
        graph.size() <= static_cast<std::size_t>(maximum_states);
  })) return std::nullopt;
  return graph;
}

bool trace_graph_matches(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow,
    const std::map<std::size_t, std::size_t>& origin_by_item,
    AddressSpaceModel model, const TraceGraph& expected) {
  std::vector<const TraceState*> covered;
  covered.reserve(flow.execution_states.size());
  if (!visit_trace_graph_rows(items, flow, origin_by_item, model, nullptr,
      [&](const TraceState& source, const std::vector<TraceEdge>& edges) {
    const auto found = expected.find(source);
    if (found == expected.end() || found->second != edges) return false;
    covered.push_back(&found->first);
    return true;
  })) return false;
  // All constructed rows matched the corresponding reference row, including
  // duplicates. Require coverage as well, so no reference state can vanish.
  std::sort(covered.begin(), covered.end(), std::less<>{});
  return static_cast<std::size_t>(
      std::unique(covered.begin(), covered.end()) - covered.begin()) == expected.size();
}

using ExternalIdentity =
    std::tuple<std::size_t, std::vector<std::size_t>, int, bool, int, int, int,
               int, std::vector<int>>;

std::optional<std::vector<ExternalIdentity>> external_identities(
    const AuthoritativePostLayoutControlFlow& flow,
    const std::map<std::size_t, std::size_t>& origin_by_item) {
  std::vector<ExternalIdentity> result;
  for (const PostLayoutExternalEntryState& entry : flow.external_entries) {
    const std::optional<std::size_t> command =
        origin_for_item(origin_by_item, entry.entry.item_index);
    if (!command.has_value())
      return std::nullopt;
    std::vector<std::size_t> returns;
    for (const PostLayoutCommandIdentity& slot : entry.return_stack) {
      const std::optional<std::size_t> origin =
          origin_for_item(origin_by_item, slot.item_index);
      if (!origin.has_value())
        return std::nullopt;
      returns.push_back(*origin);
    }
    const bool has_manual = entry.manual_interaction.has_value();
    const int protocol = has_manual ? entry.manual_interaction->protocol_id : -1;
    const int phase = has_manual ? entry.manual_interaction->phase : -1;
    const int manual_kind = has_manual
                                ? static_cast<int>(entry.manual_interaction->kind)
                                : -1;
    const auto domain = trace_counter_domain(entry.formal_opcode, flow.address_space_model);
    if (!domain || entry.return_stack.size() != entry.formal_return_stack.size())
      return std::nullopt;
    std::vector<int> frame_domains;
    for (const auto counter : entry.formal_return_stack) {
      const auto frame = trace_counter_domain(counter, flow.address_space_model);
      if (!frame) return std::nullopt;
      frame_domains.push_back(*frame);
    }
    result.emplace_back(*command, std::move(returns), static_cast<int>(entry.kind),
                        has_manual, protocol, phase, manual_kind, *domain,
                        std::move(frame_domains));
  }
  std::sort(result.begin(), result.end());
  return result;
}

bool indirect_memory_facts_equivalent(
    const AuthoritativePostLayoutControlFlow& original,
    const AuthoritativePostLayoutControlFlow& rewritten,
    const std::map<std::size_t, std::size_t>& rewritten_origin_by_item) {
  std::map<std::size_t, std::vector<int>> rebound;
  for (const auto& [item_index, targets] : rewritten.indirect_memory_targets) {
    const std::optional<std::size_t> origin =
        origin_for_item(rewritten_origin_by_item, item_index);
    if (!origin.has_value())
      return false;
    rebound.emplace(*origin, targets);
  }
  return rebound == original.indirect_memory_targets;
}

struct FlowEffectProofKey {
  std::vector<std::pair<std::string, int>> anchors;
  std::vector<std::tuple<std::size_t, std::size_t, std::string, int>> flows;
  std::vector<std::pair<std::size_t, int>> displaced;
  std::vector<int> released;
  auto operator<=>(const FlowEffectProofKey&) const = default;
};
struct FlowEffectProofResult {
  bool equivalent = false;
  std::string reason;
  std::optional<std::size_t> failure_command;
  int x2_reconvergence_flows = 0;
  // A closed path already proves safety. Whether X == X2 also held on
  // entry only affects the tie-break for a candidate that reaches ranking.
  std::vector<std::size_t> displaced_tie_breaks;
};
struct FlowEffectProofMemo {
  std::mutex mutex;
  std::map<FlowEffectProofKey, FlowEffectProofResult> completed;
};

using SymbolicFlowEntries = std::vector<passes::SharedX2State>;

// IDs cover the full trace state, including the return stack. The trace is
// immutable and outlives the index; IDs never cross a prepared-source boundary.
struct IndexedFlow {
  struct Edge {
    std::size_t id;
    TraceEdgeKind kind;
  };
  struct Row {
    const TraceState* state;
    std::vector<Edge> next;
    bool equal_at_entry = false;
    std::vector<std::size_t> needs_direct;
  };
  std::vector<Row> rows;
  std::vector<std::vector<std::size_t>> at_command;
};

// The input is published once for a particular typed program, trace and set
// of external entries. The once flags never guard work for a different key.
struct PreparedFlowSource {
  TraceGraph trace;
  std::once_flag index_once;
  IndexedFlow index;
  std::once_flag symbolic_once;
  std::map<std::size_t, IrOp> raised_commands;
  SymbolicFlowEntries symbolic_entries;
  FlowEffectProofMemo effect_memo;
};

struct FlowSourceProgram {
  std::vector<MachineItem> items;
  std::vector<PostLayoutExternalEntryState> entries;
  AddressSpaceModel model;
  std::set<std::size_t> external_commands;
};

struct FlowSourceCacheEntry {
  std::size_t signature;
  std::shared_ptr<const FlowSourceProgram> program;
  std::shared_ptr<PreparedFlowSource> source;
};

struct ConvertedFlowEffectProofContext {
  std::shared_ptr<NaturalTargetFlowProofCache> cache;
  std::shared_ptr<const FlowSourceProgram> program;
  std::shared_ptr<PreparedFlowSource> original_source;
  std::shared_ptr<PreparedFlowSource> alternate_source;
  const TraceGraph* original_trace = nullptr;
  bool memoize_effects = true;
};

// This is a discriminator only: hits must still compare every typed item,
// external entry and trace edge. Sample inexpensive fields before walking the
// full trace or comparing proof metadata while holding the cache mutex.
std::size_t flow_source_signature(const FlowSourceProgram& program, const TraceGraph& trace) {
  std::size_t result = trace.size();
  const auto mix = [&](std::size_t value) {
    result ^= value + 0x9e3779b9U + (result << 6) + (result >> 2);
  };
  mix(static_cast<std::size_t>(program.model));
  mix(program.items.size());
  for (const auto& item : program.items) {
    mix(static_cast<std::size_t>(item.kind));
    mix(static_cast<std::size_t>(item.opcode));
  }
  for (const auto& entry : program.entries) mix(entry.entry.item_index);
  return result;
}

std::shared_ptr<PreparedFlowSource> make_prepared_flow_source(const TraceGraph& trace) {
  auto source = std::make_shared<PreparedFlowSource>();
  source->trace = trace;
  return source;
}

std::shared_ptr<PreparedFlowSource> prepare_flow_source(
    const TraceGraph& trace, const ConvertedFlowEffectProofContext& context) {
  if (!context.cache || context.cache->stats.capacity == 0)
    return make_prepared_flow_source(trace);
  const auto signature = flow_source_signature(*context.program, trace);
  const std::lock_guard lock(context.cache->mutex);
  auto& entries = context.cache->completed;
  for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
    const auto entry = std::static_pointer_cast<const FlowSourceCacheEntry>(*it);
    if (entry->signature != signature ||
        (entry->program != context.program &&
         (entry->program->model != context.program->model ||
          entry->program->entries != context.program->entries ||
          !same_layout_search_items(entry->program->items, context.program->items))) ||
        entry->source->trace != trace)
      continue;
    ++context.cache->stats.hits;
    // Move only the entry handle. A worker can still use an evicted source.
    std::rotate(it.base() - 1, it.base(), entries.end());
    return entry->source;
  }
  ++context.cache->stats.misses;
  auto source = make_prepared_flow_source(trace);
  if (entries.size() == context.cache->stats.capacity) entries.pop_front();
  entries.push_back(std::make_shared<const FlowSourceCacheEntry>(
      FlowSourceCacheEntry{signature, context.program, source}));
  ++context.cache->stats.insertions;
  return source;
}

PreparedFlowSource& bind_flow_proof_trace(
    const TraceGraph& trace, ConvertedFlowEffectProofContext& context) {
  if (&trace == context.original_trace) return *context.original_source;
  if (context.original_source->trace == trace) return *context.original_source;
  if (!context.alternate_source || context.alternate_source->trace != trace)
    context.alternate_source = prepare_flow_source(trace, context);
  return *context.alternate_source;
}

ConvertedFlowEffectProofContext build_converted_flow_effect_proof_context(
    const std::vector<MachineItem>& original_items,
    const AuthoritativePostLayoutControlFlow& control_flow,
    const TraceGraph& trace,
    std::shared_ptr<NaturalTargetFlowProofCache> cache = {},
    bool memoize_effects = true) {
  auto program = std::make_shared<FlowSourceProgram>(
      FlowSourceProgram{original_items, control_flow.external_entries, control_flow.address_space_model});
  for (const auto& entry : program->entries)
    program->external_commands.insert(entry.entry.item_index);

  ConvertedFlowEffectProofContext result{.cache = std::move(cache),
      .program = std::move(program), .original_trace = &trace, .memoize_effects = memoize_effects};
  result.original_source = prepare_flow_source(trace, result);
  return result;
}

// Entry equality is a conjunction. An affecting direct fallthrough supplies
// a fact only while its command remains direct; preserving edges forward all
// such requirements. Solve the least fixed point once, without assuming which
// commands a particular layout will convert.
IndexedFlow index_flow(const TraceGraph& trace, const FlowSourceProgram& program) {
  struct Dependencies {
    bool incoming = false;
    bool blocked = false;
    std::size_t remaining = 0;
    std::vector<std::size_t> users;
  };
  IndexedFlow flow;
  flow.rows.reserve(trace.size());
  flow.at_command.resize(program.items.size());
  std::map<TraceState, std::size_t> ids;
  for (const auto& [state, edges] : trace) {
    const auto id = flow.rows.size();
    ids.emplace_hint(ids.end(), state, id);
    flow.rows.push_back({.state = &state});
    flow.rows.back().next.reserve(edges.size());
    if (state.command < flow.at_command.size())
      flow.at_command[state.command].push_back(id);
  }

  std::vector<Dependencies> deps(flow.rows.size());
  const auto command_preserves_x = [](int opcode) {
    return (opcode >= 0x40 && opcode <= 0x4f) || opcode == 0x51 || opcode == 0x53 ||
           opcode == 0x54 || is_indirect_flow(opcode) ||
           (opcode >= 0xb0 && opcode <= 0xbf);
  };
  std::size_t from = 0;
  for (const auto& [state, edges] : trace) {
    const auto command = state.command;
    const auto* item = command < program.items.size() ? &program.items[command] : nullptr;
    for (const auto& edge : edges) {
      const auto target = ids.find(edge.target);
      if (target == ids.end()) return {};  // Incomplete trace: no proof.
      const auto to = target->second;
      flow.rows[from].next.push_back({to, edge.kind});
      auto& dep = deps[to];
      dep.incoming = true;
      if (!item || item->kind != MachineItemKind::Op) {
        dep.blocked = true;
        continue;
      }
      const auto& info = opcode_by_code(item->opcode);
      if (info.stack_effect != StackEffect::Preserves) {
        dep.blocked = true;
        continue;
      }
      if (is_direct_conditional(item->opcode)) {
        if (!info.conditional_x2_effect) {
          dep.blocked = true;
          continue;
        }
        const bool fallthrough = edge.kind == TraceEdgeKind::Fallthrough;
        const auto effect = fallthrough ? info.conditional_x2_effect->fallthrough
                                        : info.conditional_x2_effect->jump;
        if (fallthrough && effect == X2Effect::Affects) {
          flow.rows[to].needs_direct.push_back(command);
          continue;
        }
        if (effect != X2Effect::Preserves) {
          dep.blocked = true;
          continue;
        }
      } else if (!command_preserves_x(item->opcode) || info.x2_effect != X2Effect::Preserves) {
        dep.blocked = true;
        continue;
      }
      ++dep.remaining;
      deps[from].users.push_back(to);
    }
    ++from;
  }

  // An external entry, an unknown predecessor or an ungrounded preserving
  // cycle never becomes ready. A user needs every predecessor, not just one.
  std::vector<std::size_t> ready;
  for (std::size_t id = 0; id < deps.size(); ++id) {
    auto& dep = deps[id];
    if (!dep.incoming || program.external_commands.contains(flow.rows[id].state->command))
      dep.blocked = true;
    if (!dep.blocked && dep.remaining == 0) ready.push_back(id);
  }
  for (std::size_t cursor = 0; cursor < ready.size(); ++cursor) {
    const auto id = ready[cursor];
    auto& row = flow.rows[id];
    row.equal_at_entry = true;
    auto& guards = row.needs_direct;
    if (guards.size() > 1) {
      std::sort(guards.begin(), guards.end());
      guards.erase(std::unique(guards.begin(), guards.end()), guards.end());
    }
    for (const auto to : deps[id].users) {
      if (deps[to].blocked) continue;
      auto& dst = flow.rows[to].needs_direct;
      dst.insert(dst.end(), guards.begin(), guards.end());
      if (--deps[to].remaining == 0) ready.push_back(to);
    }
  }
  return flow;
}

const IndexedFlow& ensure_flow_index(PreparedFlowSource& source,
                                     const FlowSourceProgram& program) {
  std::call_once(source.index_once, [&] { source.index = index_flow(source.trace, program); });
  return source.index;
}

std::map<std::size_t, IrOp> raise_flow_commands(const std::vector<MachineItem>& items) {
  auto raised = raise_machine_to_ir(items);
  std::map<std::size_t, IrOp> commands;
  std::size_t cursor = 0;
  for (std::size_t at = 0; at < items.size(); ++at) {
    if (items[at].kind != MachineItemKind::Op) continue;
    while (cursor < raised.size() && raised[cursor].kind == IrKind::Label) ++cursor;
    if (cursor >= raised.size() || raised[cursor].opcode != items[at].opcode) return {};
    commands.emplace_hint(commands.end(), at, std::move(raised[cursor++]));
  }
  return commands;
}

passes::X2DataflowEdgeKind x2_edge_kind(TraceEdgeKind kind) {
  return kind == TraceEdgeKind::Fallthrough ? passes::X2DataflowEdgeKind::Fallthrough
         : kind == TraceEdgeKind::Taken ? passes::X2DataflowEdgeKind::Jump
                                        : passes::X2DataflowEdgeKind::Normal;
}

SymbolicFlowEntries compute_symbolic_flow_entries(
    const IndexedFlow& index, const FlowSourceProgram& program,
    const std::map<std::size_t, IrOp>& raised) {
  // Retain original seed and edge order, and original item IDs as producers.
  const auto count = index.rows.size();
  std::vector<const IrOp*> commands(count, nullptr);
  SymbolicFlowEntries states(count);
  const auto initial = std::make_shared<const passes::X2ValueDataflowState>(
      passes::empty_x2_value_dataflow_state(true));
  std::vector<bool> queued(count, false);
  std::deque<std::size_t> pending;
  const auto enqueue = [&](std::size_t id) {
    if (queued[id]) return;
    queued[id] = true;
    pending.push_back(id);
  };
  for (std::size_t id = 0; id < count; ++id) {
    const auto item = index.rows[id].state->command;
    if (const auto command = raised.find(item); command != raised.end())
      commands[id] = &command->second;
    if (program.external_commands.contains(item)) {
      states[id] = initial;
      enqueue(id);
    }
  }
  // Transfers are immutable and may already be shared across candidate
  // layouts. Memoize joins of those very same ordered inputs as well.
  // Both owners are retained: allocator reuse cannot turn a collision
  // into a hit. Equal-but-distinct states just take the normal path.
  struct Join {
    passes::SharedX2State left, right, result;
  };
  struct LocalJoins {
    std::weak_ptr<NaturalTargetFlowProofCache> owner;
    std::array<Join, 256> slots{};
  };
  static thread_local LocalJoins joins;
  const auto& owner = detail::active_flow_proof_cache;
  const bool reuse = owner && owner->stats.capacity;
  if (joins.owner.owner_before(owner) || owner.owner_before(joins.owner)) {
    for (auto& slot : joins.slots) slot = {};
    joins.owner = owner;
  }
  const auto merge_entry = [&](const passes::SharedX2State& left,
                               const passes::SharedX2State& right) {
    Join* cached = nullptr;
    if (reuse) {
      const auto a = reinterpret_cast<std::uintptr_t>(left.get()) >> 4U;
      const auto b = reinterpret_cast<std::uintptr_t>(right.get()) >> 4U;
      cached = &joins.slots[(a * 131U + b) % joins.slots.size()];
      if (cached->left == left && cached->right == right) return cached->result;
    }
    auto result = left;
    if (!passes::same_x2_value_dataflow_state(*left, *right)) {
      auto joined = passes::join_x2_value_dataflow_states(left.get(), *right, true);
      if (!passes::same_x2_value_dataflow_state(*left, joined))
        result = std::make_shared<const passes::X2ValueDataflowState>(std::move(joined));
    }
    if (cached) *cached = {left, right, result};
    return result;
  };
  while (!pending.empty()) {
    const auto id = pending.front();
    pending.pop_front();
    queued[id] = false;
    if (!states[id] || commands[id] == nullptr) continue;

    // Compute each transfer before any join (including self-edges).
    const auto& row = index.rows[id];
    std::array<passes::SharedX2State, 3> outputs;
    for (const auto& edge : row.next) {
      const auto kind = x2_edge_kind(edge.kind);
      const auto slot = static_cast<std::size_t>(kind);
      if (outputs[slot]) continue;
      outputs[slot] = passes::shared_x2_edge_transfer(
          states[id], *commands[id], kind,
          passes::X2TransferStateOptions{.track_register_memory = true},
          static_cast<int>(row.state->command));
    }
    for (const auto& edge : row.next) {
      const auto& output = outputs[static_cast<std::size_t>(x2_edge_kind(edge.kind))];
      if (!output) continue;
      auto& existing = states[edge.id];
      // With register tracking enabled the first incoming edge is an
      // identity join. Only a genuine merge needs a new, distinct state.
      if (!existing) {
        existing = output;
      } else {
        if (existing == output) continue;
        auto joined = merge_entry(existing, output);
        if (joined == existing) continue;
        existing = std::move(joined);
      }
      enqueue(edge.id);
    }
  }
  return states;
}

const SymbolicFlowEntries& ensure_symbolic_flow_entries(
    PreparedFlowSource& source, const ConvertedFlowEffectProofContext& context) {
  std::call_once(source.symbolic_once, [&] {
    const auto& index = ensure_flow_index(source, *context.program);
    source.raised_commands = raise_flow_commands(context.program->items);
    source.symbolic_entries =
        compute_symbolic_flow_entries(index, *context.program, source.raised_commands);
    if (context.cache) {
      const std::lock_guard lock(context.cache->mutex);
      ++context.cache->stats.symbolic_evaluations;
    }
  });
  return source.symbolic_entries;
}

bool symbolic_entry_has_x2_equal_x(
    std::size_t command, PreparedFlowSource& prepared,
    const ConvertedFlowEffectProofContext& proof_context) {
  const auto& index = ensure_flow_index(prepared, *proof_context.program);
  if (command >= index.at_command.size() || index.at_command[command].empty())
    return false;
  const auto& entries = ensure_symbolic_flow_entries(prepared, proof_context);
  for (const auto id : index.at_command[command]) {
    const auto& entry = entries[id];
    if (!entry || entry->x.size() != 1U || entry->x2.size() != 1U ||
        *entry->x.begin() != *entry->x2.begin())
      return false;
  }
  return true;
}

bool converted_flow_effects_equivalent_uncached(
    const std::vector<MachineItem>& original_items,
    const std::vector<NaturalTargetAnchorCandidate>& anchors,
    const std::vector<NaturalTargetFlowRewrite>& flows,
    const std::vector<DisplacedIndirectFlowRewrite>& displaced_flows,
    PreparedFlowSource& prepared, const ConvertedFlowEffectProofContext& proof_context,
    const std::vector<int>& released_registers,
    std::string* failure_reason = nullptr,
    std::size_t* failure_command = nullptr,
    int* x2_reconvergence_flows = nullptr,
    std::vector<std::size_t>* displaced_tie_breaks = nullptr) {
  const auto& trace = prepared.trace;
  if (x2_reconvergence_flows != nullptr)
    *x2_reconvergence_flows = 0;
  const auto fail = [&](std::string reason) {
    if (failure_reason != nullptr)
      *failure_reason = std::move(reason);
    return false;
  };
  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    if (indirect_selector_mutation(anchor.selector.register_name) !=
        IndirectSelectorMutation::Stable) {
      return fail("unstable-selector-" + anchor.selector.register_name);
    }
  }
  std::set<std::size_t> converted_commands;
  for (const NaturalTargetFlowRewrite& flow : flows)
    converted_commands.insert(flow.original_command_item);

  const auto flow_index = [&]() -> const IndexedFlow& {
    return ensure_flow_index(prepared, *proof_context.program);
  };

  std::map<std::size_t, int> converted_opcode_by_command;
  for (const NaturalTargetFlowRewrite& flow : flows) {
    const auto anchor = std::find_if(
        anchors.begin(), anchors.end(), [&](const auto& candidate) {
          return candidate.selector.register_name == flow.selector_register;
        });
    const std::optional<int> family =
        indirect_family_for_direct_flow(flow.original_opcode);
    if (anchor != anchors.end() && family.has_value()) {
      converted_opcode_by_command.emplace(
          flow.original_command_item,
          *family + anchor->selector.register_index);
    }
  }

  for (const DisplacedIndirectFlowRewrite& flow : displaced_flows)
    converted_opcode_by_command.emplace(flow.command_origin, flow.direct_opcode);

  const auto paired_x2_reconverges_after_fallthrough =
      [&](std::size_t command) {
        const auto& index = flow_index();
        if (command >= index.at_command.size()) return false;
        const auto& symbolic_x2_entries = ensure_symbolic_flow_entries(prepared, proof_context);
        const auto& raised_command_by_item = prepared.raised_commands;
        const auto raised_command = raised_command_by_item.find(command);
        const auto converted_opcode = converted_opcode_by_command.find(command);
        if (raised_command == raised_command_by_item.end() ||
            converted_opcode == converted_opcode_by_command.end()) {
          return false;
        }

        IrOp indirect_command = raised_command->second;
        indirect_command.opcode = converted_opcode->second;

        const auto target_starts_with_vp = [&](const TraceState& target) {
          return target.command < original_items.size() &&
                 original_items.at(target.command).kind == MachineItemKind::Op &&
                 original_items.at(target.command).opcode == 0x0c;
        };
        const auto transfer = [&](const passes::X2ValueDataflowState& input,
                                  const IrOp& op, const IndexedFlow::Edge& edge,
                                  std::size_t source) {
          return passes::transfer_x2_value_state_for_edge(
              input, op, x2_edge_kind(edge.kind),
              passes::X2TransferStateOptions{
                  .track_register_memory = true,
                  .target_starts_with_vp = target_starts_with_vp(*index.rows[edge.id].state)},
              static_cast<int>(source));
        };
        const auto proved_equal = [&](const passes::X2ValueDataflowState& left,
                                      const passes::X2ValueDataflowState& right) {
          return passes::same_x2_value_dataflow_state(left, right) &&
                 left.x.size() == 1U && left.x2.size() == 1U &&
                 left.xShape.size() == 1U && left.x2Shape.size() == 1U;
        };
        const auto same_except_hidden_x2 =
            [&](const passes::X2ValueDataflowState& left,
                const passes::X2ValueDataflowState& right) {
              passes::X2ValueDataflowState normalized_left =
                  passes::clone_x2_value_dataflow_state(left);
              passes::X2ValueDataflowState normalized_right =
                  passes::clone_x2_value_dataflow_state(right);
              normalized_left.x2 = {"paired:hidden-x2"};
              normalized_right.x2 = normalized_left.x2;
              normalized_left.x2Shape = {"paired:hidden-x2-shape"};
              normalized_right.x2Shape = normalized_left.x2Shape;
              return passes::same_x2_value_dataflow_state(
                  normalized_left, normalized_right);
        };

        struct PendingPair {
          std::size_t id;
          passes::X2ValueDataflowState direct_state;
          passes::X2ValueDataflowState indirect_state;
        };
        std::map<std::size_t, std::vector<std::pair<passes::X2ValueDataflowState,
                                                   passes::X2ValueDataflowState>>>
            visited;
        std::deque<PendingPair> pending;
        bool found_fallthrough = false;

        for (const auto id : index.at_command[command]) {
          const auto& symbolic_entry = symbolic_x2_entries[id];
          if (!symbolic_entry) return false;

          passes::X2ValueDataflowState input =
              passes::clone_x2_value_dataflow_state(*symbolic_entry);
          const std::string suffix = "@" + std::to_string(command);
          if (input.x.empty())
            input.x.insert("paired:x" + suffix);
          if (input.x2.empty())
            input.x2.insert("paired:x2" + suffix);
          if (input.xShape.empty())
            input.xShape.insert("paired:x-shape" + suffix);
          if (input.x2Shape.empty())
            input.x2Shape.insert("paired:x2-shape" + suffix);

          for (const auto& edge : index.rows[id].next) {
            if (edge.kind != TraceEdgeKind::Fallthrough)
              continue;
            found_fallthrough = true;
            auto direct_state =
                transfer(input, raised_command->second, edge, command);
            auto indirect_state =
                transfer(input, indirect_command, edge, command);
            if (!direct_state.has_value() || !indirect_state.has_value())
              return false;
            pending.push_back(PendingPair{.id = edge.id,
                                          .direct_state = std::move(*direct_state),
                                          .indirect_state = std::move(*indirect_state)});
          }
        }
        if (!found_fallthrough)
          return false;

        std::size_t explored = 0;
        while (!pending.empty()) {
          PendingPair current = std::move(pending.front());
          pending.pop_front();
          if (proved_equal(current.direct_state, current.indirect_state))
            continue;
          if (!same_except_hidden_x2(current.direct_state,
                                     current.indirect_state)) {
            return false;
          }
          if (++explored > 512U)
            return false;

          auto& states_at_command = visited[current.id];
          const bool repeated = std::any_of(
              states_at_command.begin(), states_at_command.end(),
              [&](const auto& previous) {
                return passes::same_x2_value_dataflow_state(
                           previous.first, current.direct_state) &&
                       passes::same_x2_value_dataflow_state(
                           previous.second, current.indirect_state);
              });
          if (repeated)
            return false;
          const auto& row = index.rows[current.id];
          const auto item_index = row.state->command;

          if (item_index >= original_items.size())
            return false;
          const MachineItem& item =
              original_items.at(item_index);
          if (item.kind != MachineItemKind::Op)
            return false;
          const auto rewritten_opcode =
              converted_opcode_by_command.find(item_index);
          const int final_opcode =
              rewritten_opcode == converted_opcode_by_command.end()
                  ? item.opcode
                  : rewritten_opcode->second;
          if (row.next.empty())
            return false;
          const auto next_command =
              raised_command_by_item.find(item_index);
          if (next_command == raised_command_by_item.end())
            return false;
          IrOp final_command = next_command->second;
          final_command.opcode = final_opcode;
          for (const auto& edge : row.next) {
            auto direct_state = transfer(
                current.direct_state, next_command->second, edge,
                item_index);
            auto indirect_state = transfer(
                current.indirect_state, final_command, edge,
                item_index);
            if (!direct_state.has_value() || !indirect_state.has_value())
              return false;
            if (direct_state->x.empty() || indirect_state->x.empty() ||
                direct_state->x2.empty() || indirect_state->x2.empty() ||
                direct_state->xShape.empty() ||
                indirect_state->xShape.empty() ||
                direct_state->x2Shape.empty() ||
                indirect_state->x2Shape.empty()) {
              return false;
            }
            pending.push_back(PendingPair{.id = edge.id,
                                          .direct_state = std::move(*direct_state),
                                          .indirect_state = std::move(*indirect_state)});
          }
          states_at_command.emplace_back(std::move(current.direct_state),
                                         std::move(current.indirect_state));
        }
        return true;
      };

  const auto entry_has_x2_equal_x = [&](std::size_t command) {
    const auto& index = flow_index();
    if (command >= index.at_command.size() || index.at_command[command].empty())
      return false;
    for (const auto id : index.at_command[command]) {
      const auto& row = index.rows[id];
      if (!row.equal_at_entry) return false;
      for (const auto guard : row.needs_direct)
        if (converted_commands.contains(guard)) return false;
    }
    return true;
  };

  const auto x2_difference_reconverges = [&](std::size_t command,
                                              bool fallthrough_only) {
    // This is a safety property, not a termination proof. Keep the exact return
    // context and a path-local fresh-entry certificate. A call/store can close
    // number entry before a literal in another component; its first digit then
    // overwrites the hidden X2 difference instead of restoring it.
    const auto& index = flow_index();
    if (command >= index.at_command.size()) return false;
    struct ReconvergenceState {
      std::size_t id;
      bool automatic_entry;
    };
    // All seeds must be safe, so a single reachable unsafe state suffices
    // to reject the whole conversion. Traverse the preserving closure once:
    // a closed cycle is safe, but every exit is still examined.
    std::vector<std::array<bool, 2>> seen(index.rows.size());
    std::vector<ReconvergenceState> pending;
    const auto enqueue = [&](std::size_t id, bool automatic) {
      auto& visited = seen[id][automatic ? 1U : 0U];
      if (visited) return;
      visited = true;
      pending.push_back({id, automatic});
    };
    for (const auto id : index.at_command[command])
      for (const auto& edge : index.rows[id].next)
        if (!fallthrough_only || edge.kind == TraceEdgeKind::Fallthrough)
          enqueue(edge.id, false);
    if (pending.empty()) return false;

    for (std::size_t cursor = 0; cursor < pending.size(); ++cursor) {
      const auto state = pending[cursor];
      const auto& row = index.rows[state.id];
      const TraceState& context = *row.state;
      if (context.command >= original_items.size()) {
        return false;
      }
      const MachineItem& item = original_items.at(context.command);
      if (item.kind != MachineItemKind::Op || item.raw ||
          item.manual_interaction.has_value()) {
        return false;
      }
      // A terminal stop admits no continuation that could expose hidden X2.
      // Resumable stops and manual interactions are deliberately not sinks.
      if (item.opcode == 0x50 &&
          item.stop_disposition == StopDisposition::Terminal) {
        continue;
      }
      const auto rewritten = converted_opcode_by_command.find(context.command);
      const int final_opcode = rewritten == converted_opcode_by_command.end()
                                   ? item.opcode
                                   : rewritten->second;
      if (state.automatic_entry && item.opcode >= 0 && item.opcode <= 9 &&
          final_opcode == item.opcode) {
        // Only a fresh mantissa digit is an overwrite. Dot, sign and VP remain
        // context-sensitive restores and must pass the ordinary proof.
        continue;
      }

      const OpcodeInfo& before = opcode_by_code(item.opcode);
      const OpcodeInfo& after = opcode_by_code(final_opcode);
      const bool conditional =
          is_direct_conditional(item.opcode) || is_indirect_conditional(item.opcode);
      if (!conditional) {
        if (before.x2_effect == X2Effect::Affects &&
            after.x2_effect == X2Effect::Affects)
          continue;
        if (before.x2_effect != X2Effect::Preserves ||
            after.x2_effect != X2Effect::Preserves) {
          return false;
        }
      } else if (!before.conditional_x2_effect.has_value() ||
                 !after.conditional_x2_effect.has_value()) {
        return false;
      }

      if (row.next.empty()) return false;
      const auto entry_after = [&](int opcode) {
        if (selector_charge_entry_closer_opcode(opcode))
          return true;
        return state.automatic_entry &&
               (opcode == 0x51 || opcode == 0x54 ||
                (opcode == 0x52 && !context.returns.empty()));
      };
      const bool automatic_entry =
          entry_after(item.opcode) && entry_after(final_opcode);
      for (const auto& edge : row.next) {
        const auto effect = [&](const OpcodeInfo& info) {
          if (!conditional)
            return info.x2_effect;
          return edge.kind == TraceEdgeKind::Fallthrough
                     ? info.conditional_x2_effect->fallthrough
                     : info.conditional_x2_effect->jump;
        };
        const X2Effect before_effect = effect(before);
        const X2Effect after_effect = effect(after);
        if (before_effect == X2Effect::Affects &&
            after_effect == X2Effect::Affects)
          continue;
        const auto preserves_or_syncs = [](X2Effect value) {
          return value == X2Effect::Preserves || value == X2Effect::Affects;
        };
        if (!preserves_or_syncs(before_effect) || !preserves_or_syncs(after_effect))
          return false;
        // A one-sided sync still leaves at most the hidden X2 difference.
        enqueue(edge.id, automatic_entry);
      }
    }
    return true;
  };

  for (const NaturalTargetFlowRewrite& flow : flows) {
    const auto fail_flow = [&](std::string reason) {
      if (failure_command != nullptr)
        *failure_command = flow.original_command_item;
      return fail(std::move(reason));
    };
    const auto anchor = std::find_if(anchors.begin(), anchors.end(), [&](const auto& candidate) {
      return candidate.selector.register_name == flow.selector_register;
    });
    if (anchor == anchors.end())
      return fail_flow("missing-anchor@" +
                       std::to_string(flow.original_command_item));
    const std::optional<int> indirect_family =
        indirect_family_for_direct_flow(flow.original_opcode);
    if (!indirect_family.has_value())
      return fail_flow("missing-indirect-family@" +
                       std::to_string(flow.original_command_item));
    const OpcodeInfo& direct = opcode_by_code(flow.original_opcode);
    const OpcodeInfo& indirect =
        opcode_by_code(*indirect_family + anchor->selector.register_index);
    bool x2_equivalent = direct.x2_effect == indirect.x2_effect;
    bool used_x2_reconvergence = false;
    const bool command_reachable = std::any_of(
        trace.begin(), trace.end(), [&](const auto& state_and_edges) {
          return state_and_edges.first.command == flow.original_command_item;
        });
    if (!command_reachable) {
      // `trace` is built from every authoritative external entry and exact
      // return-stack state. Replacing an unreachable flow command cannot expose
      // its different hidden-X2 transfer; CFG edge identities are still checked
      // on the final artifact below.
      x2_equivalent = true;
    } else if (is_direct_conditional(flow.original_opcode)) {
      const bool same_fallthrough_effect =
          direct.conditional_x2_effect.has_value() &&
          indirect.conditional_x2_effect.has_value() &&
          direct.conditional_x2_effect->fallthrough ==
              indirect.conditional_x2_effect->fallthrough;
      const bool equal_at_entry =
          !same_fallthrough_effect && entry_has_x2_equal_x(flow.original_command_item);
      used_x2_reconvergence =
          !same_fallthrough_effect && !equal_at_entry &&
          x2_difference_reconverges(flow.original_command_item, true);
      const bool value_equal_at_entry =
          !same_fallthrough_effect && !equal_at_entry && !used_x2_reconvergence &&
          symbolic_entry_has_x2_equal_x(flow.original_command_item, prepared, proof_context);
      const bool paired_reconvergence =
          !same_fallthrough_effect && !equal_at_entry && !used_x2_reconvergence &&
          !value_equal_at_entry && paired_x2_reconverges_after_fallthrough(
                                       flow.original_command_item);
      x2_equivalent = direct.conditional_x2_effect.has_value() &&
                      indirect.conditional_x2_effect.has_value() &&
                      direct.conditional_x2_effect->jump ==
                          indirect.conditional_x2_effect->jump &&
                      (same_fallthrough_effect || equal_at_entry ||
                       used_x2_reconvergence || value_equal_at_entry ||
                       paired_reconvergence);
    }
    const bool stack_equivalent = direct.stack_effect == indirect.stack_effect;
    const bool address_shape_equivalent =
        direct.takes_address != indirect.takes_address;
    const bool original_identity_matches =
        flow.original_command_item < original_items.size() &&
        original_items.at(flow.original_command_item).kind == MachineItemKind::Op &&
        original_items.at(flow.original_command_item).opcode == flow.original_opcode;
    if (!stack_equivalent || !x2_equivalent || !address_shape_equivalent ||
        !original_identity_matches) {
      return fail_flow("item=" + std::to_string(flow.original_command_item) +
                       ",opcode=" + std::to_string(flow.original_opcode) +
                       ",target-item=" + std::to_string(flow.original_target_item) +
                       ",selector=" + flow.selector_register +
                       ",stack=" + (stack_equivalent ? "1" : "0") +
                       ",x2=" + (x2_equivalent ? "1" : "0") +
                       ",shape=" + (address_shape_equivalent ? "1" : "0") +
                       ",identity=" +
                       (original_identity_matches ? "1" : "0"));
    }
    if (used_x2_reconvergence && x2_reconvergence_flows != nullptr)
      ++*x2_reconvergence_flows;
  }
  for (const DisplacedIndirectFlowRewrite& displaced : displaced_flows) {
    if (displaced.command_origin >= original_items.size())
      return fail("displaced-flow-identity");
    const MachineItem& original = original_items.at(displaced.command_origin);
    if (original.kind != MachineItemKind::Op ||
        !is_indirect_flow(original.opcode)) {
      return fail("displaced-flow-opcode@" +
                  std::to_string(displaced.command_origin));
    }
    const auto anchor = std::find_if(
        anchors.begin(), anchors.end(), [&](const auto& candidate) {
          return candidate.selector.register_index ==
                 encoded_register(original.opcode);
        });
    if (anchor == anchors.end() &&
        std::find(released_registers.begin(), released_registers.end(),
                  encoded_register(original.opcode)) == released_registers.end())
      return fail("displaced-flow-anchor@" +
                  std::to_string(displaced.command_origin));
    const OpcodeInfo& before = opcode_by_code(original.opcode);
    const OpcodeInfo& after = opcode_by_code(displaced.direct_opcode);
    bool x2_equivalent = before.x2_effect == after.x2_effect;
    bool used_x2_reconvergence = false;
    if (is_indirect_conditional(original.opcode) &&
        is_direct_conditional(displaced.direct_opcode)) {
      const bool effects_known = before.conditional_x2_effect.has_value() &&
                                 after.conditional_x2_effect.has_value();
      const bool same_jump = effects_known &&
                             before.conditional_x2_effect->jump ==
                                 after.conditional_x2_effect->jump;
      const bool same_fallthrough = effects_known &&
                                    before.conditional_x2_effect->fallthrough ==
                                        after.conditional_x2_effect->fallthrough;
      // Try the return-sensitive kill proof before constructing the
      // symbolic fixed point. Ranking still prefers equality at entry
      // when both arguments hold, independent of which was found first.
      x2_equivalent = same_jump && (same_fallthrough ||
          entry_has_x2_equal_x(displaced.command_origin));
      if (same_jump && !x2_equivalent) {
        const auto command = displaced.command_origin;
        const bool closed = x2_difference_reconverges(command, true);
        if (!closed) {
          x2_equivalent = symbolic_entry_has_x2_equal_x(command, prepared, proof_context);
        } else {
          x2_equivalent = true;
          if (displaced_tie_breaks) {
            displaced_tie_breaks->push_back(command);
          } else if (x2_reconvergence_flows) {
            used_x2_reconvergence =
                !symbolic_entry_has_x2_equal_x(command, prepared, proof_context);
          }
        }
      }
    }
    if (before.stack_effect != after.stack_effect || !x2_equivalent ||
        before.takes_address == after.takes_address) {
      return fail("displaced-runtime-x2@" +
                  std::to_string(displaced.command_origin));
    }
    if (used_x2_reconvergence && x2_reconvergence_flows != nullptr)
      ++*x2_reconvergence_flows;
  }
  return true;
}

bool converted_flow_effects_equivalent(
    const std::vector<MachineItem>& original_items,
    const std::vector<NaturalTargetAnchorCandidate>& anchors,
    const std::vector<NaturalTargetFlowRewrite>& flows,
    const std::vector<DisplacedIndirectFlowRewrite>& displaced_flows,
    const TraceGraph& trace, ConvertedFlowEffectProofContext& proof_context,
    const std::vector<int>& released_registers,
    std::string* failure_reason = nullptr,
    std::size_t* failure_command = nullptr,
    int* x2_reconvergence_flows = nullptr) {
  auto& prepared = bind_flow_proof_trace(trace, proof_context);
  if (!proof_context.memoize_effects)
    return converted_flow_effects_equivalent_uncached(
        original_items, anchors, flows, displaced_flows, prepared, proof_context,
        released_registers, failure_reason, failure_command, x2_reconvergence_flows);
  auto& memo = prepared.effect_memo;
  FlowEffectProofKey key;
  for (const auto& anchor : anchors)
    key.anchors.emplace_back(anchor.selector.register_name, anchor.selector.register_index);
  for (const auto& flow : flows)
    key.flows.emplace_back(flow.original_command_item, flow.original_target_item,
                           flow.selector_register, flow.original_opcode);
  for (const auto& displaced : displaced_flows)
    key.displaced.emplace_back(displaced.command_origin, displaced.direct_opcode);
  key.released = released_registers;
  const auto publish = [&](const FlowEffectProofResult& result) {
    if (!result.equivalent && failure_reason) *failure_reason = result.reason;
    if (result.failure_command && failure_command) *failure_command = *result.failure_command;
    if (x2_reconvergence_flows) {
      *x2_reconvergence_flows = result.x2_reconvergence_flows;
      for (const auto command : result.displaced_tie_breaks)
        if (!symbolic_entry_has_x2_equal_x(command, prepared, proof_context))
          ++*x2_reconvergence_flows;
    }
    return result.equivalent;
  };
  std::optional<FlowEffectProofResult> cached;
  {
    const std::lock_guard lock(memo.mutex);
    const auto found = memo.completed.find(key);
    if (found != memo.completed.end()) cached = found->second;
  }
  if (proof_context.cache) {
    const std::lock_guard lock(proof_context.cache->mutex);
    if (cached) ++proof_context.cache->stats.effect_hits;
    else ++proof_context.cache->stats.effect_evaluations;
  }
  if (cached) return publish(*cached);
  FlowEffectProofResult result;
  std::size_t failed = std::numeric_limits<std::size_t>::max();
  result.equivalent = converted_flow_effects_equivalent_uncached(
      original_items, anchors, flows, displaced_flows, prepared, proof_context,
      released_registers, &result.reason, &failed, &result.x2_reconvergence_flows,
      &result.displaced_tie_breaks);
  if (failed != std::numeric_limits<std::size_t>::max()) result.failure_command = failed;
  {
    const std::lock_guard lock(memo.mutex);
    if (memo.completed.size() >= 128U) memo.completed.erase(memo.completed.begin());
    memo.completed.emplace(std::move(key), result);
  }
  return publish(result);
}

std::optional<std::vector<NaturalTargetRuntimeSelectorProof>> prove_runtime_selectors(
    const std::vector<MachineItem>& original_items,
    const AuthoritativePostLayoutControlFlow& original_flow,
    const std::vector<MachineItem>& final_items,
    const AuthoritativePostLayoutControlFlow& final_flow,
    const std::map<std::size_t, std::size_t>& final_origin_by_item,
    const std::vector<PreloadReport>& preloads, AddressSpaceModel model,
    const std::map<std::size_t, std::size_t>& transparent_aliases,
    bool prove_late_runtime_values) {
  bool unique = false;
  const std::map<std::string, std::size_t> preload_by_register =
      preload_index(preloads, unique);
  if (!unique)
    return std::nullopt;

  std::vector<NaturalTargetRuntimeSelectorProof> result;
  std::optional<StableRegisterValueFlow> late_values;
  for (const auto& [final_command, targets] : final_flow.indirect_flow_targets) {
    if (final_command >= final_items.size() || targets.empty())
      return std::nullopt;
    const MachineItem& command = final_items.at(final_command);
    if (command.kind != MachineItemKind::Op || !is_indirect_flow(command.opcode))
      return std::nullopt;
    const std::optional<std::size_t> command_origin =
        origin_for_item(final_origin_by_item, final_command);
    const bool late_bound_consumer = is_late_bound_selector_consumer(command);
    const bool runtime_charged_consumer =
        is_runtime_charged_selector_consumer(command);
    if (late_bound_consumer || runtime_charged_consumer) {
      if (!command_origin.has_value() || *command_origin >= original_items.size())
        return std::nullopt;
      if (!prove_late_runtime_values) {
        const MachineItem& original_command = original_items.at(*command_origin);
        const std::string_view proof_role =
            late_bound_consumer ? "late-decimal-selector-consumer"
                                : "runtime-charged-selector-consumer";
        if (!has_role(original_command, proof_role))
          return std::nullopt;
        std::vector<std::size_t> logical_target_origins;
        logical_target_origins.reserve(targets.size());
        for (const PostLayoutCommandIdentity& target : targets) {
          const std::optional<std::size_t> target_origin =
              origin_for_item(final_origin_by_item, target.item_index);
          if (!target_origin.has_value())
            return std::nullopt;
          std::size_t logical_target_origin = *target_origin;
          if (const auto alias = transparent_aliases.find(logical_target_origin);
              alias != transparent_aliases.end()) {
            logical_target_origin = alias->second;
          }
          logical_target_origins.push_back(logical_target_origin);
        }
        std::sort(logical_target_origins.begin(), logical_target_origins.end());
        logical_target_origins.erase(
            std::unique(logical_target_origins.begin(),
                        logical_target_origins.end()),
            logical_target_origins.end());
        const auto original_targets =
            original_flow.indirect_flow_targets.find(*command_origin);
        if (original_targets == original_flow.indirect_flow_targets.end())
          return std::nullopt;
        std::vector<std::size_t> original_target_origins;
        original_target_origins.reserve(original_targets->second.size());
        for (const PostLayoutCommandIdentity& target : original_targets->second)
          original_target_origins.push_back(target.item_index);
        std::sort(original_target_origins.begin(), original_target_origins.end());
        original_target_origins.erase(
            std::unique(original_target_origins.begin(),
                        original_target_origins.end()),
            original_target_origins.end());
        if (logical_target_origins != original_target_origins)
          return std::nullopt;
        continue;
      }
      if (targets.size() != 1U)
        return std::nullopt;
      const int reg = encoded_register(command.opcode);
      const std::string name = register_name(reg);
      if (reg < 7 || reg > 0x0e || name.empty() ||
          indirect_selector_mutation(name) != IndirectSelectorMutation::Stable) {
        return std::nullopt;
      }
      if (!late_values.has_value()) {
        late_values = analyze_stable_register_value_flow(
            final_items, preloads, final_flow, model);
      }
      if (!late_values->proved)
        return std::nullopt;
      const auto before = late_values->before_item.find(final_command);
      if (before == late_values->before_item.end() ||
          !before->second.at(static_cast<std::size_t>(reg - 7)).has_value()) {
        return std::nullopt;
      }
      const std::string& value =
          *before->second.at(static_cast<std::size_t>(reg - 7));
      std::optional<IndirectAddressEvaluation> decoded;
      try {
        decoded = evaluate_indirect_address(
            name, value, IndirectOperationKind::Flow, model);
      } catch (const std::exception&) {
        return std::nullopt;
      }
      if (!decoded.has_value() || !decoded->actual_flow_target.has_value() ||
          *decoded->actual_flow_target != targets.front().address ||
          !decoded->result_value.has_value() || *decoded->result_value != value) {
        return std::nullopt;
      }
      const std::optional<std::size_t> target_origin =
          origin_for_item(final_origin_by_item, targets.front().item_index);
      if (!target_origin.has_value())
        return std::nullopt;
      std::size_t logical_target_origin = *target_origin;
      if (const auto alias = transparent_aliases.find(logical_target_origin);
          alias != transparent_aliases.end()) {
        logical_target_origin = alias->second;
      }
      const auto original_targets =
          original_flow.indirect_flow_targets.find(*command_origin);
      if (original_targets != original_flow.indirect_flow_targets.end() &&
          (original_targets->second.size() != 1U ||
           original_targets->second.front().item_index != logical_target_origin)) {
        return std::nullopt;
      }
      result.push_back(NaturalTargetRuntimeSelectorProof{
          .original_command_item = *command_origin,
          .final_command_item = final_command,
          .original_target_item = logical_target_origin,
          .register_name = name,
          .delivered_preload = value,
          .decoded_target = *decoded->actual_flow_target,
          .final_target_address = targets.front().address,
          .stable_mutation_class = true,
          .selector_unwritten = false,
          .selector_sign_toggle_invariant = false,
          .typed_target_matches_runtime_decode = true,
      });
      continue;
    }
    if (targets.size() != 1U)
      return std::nullopt;
    const std::optional<std::size_t> target_origin =
        origin_for_item(final_origin_by_item, targets.front().item_index);
    if (!command_origin.has_value() || !target_origin.has_value())
      return std::nullopt;
    std::size_t logical_target_origin = *target_origin;
    if (const auto alias = transparent_aliases.find(logical_target_origin);
        alias != transparent_aliases.end()) {
      logical_target_origin = alias->second;
    }
    const int reg = encoded_register(command.opcode);
    const std::string name = register_name(reg);
    const auto preload = preload_by_register.find(name);
    if (name.empty() || preload == preload_by_register.end())
      return std::nullopt;
    if (!is_literal_runtime_preload(preloads.at(preload->second)))
      return std::nullopt;
    const bool stable = indirect_selector_mutation(name) ==
                        IndirectSelectorMutation::Stable;
    const bool unwritten = !register_is_written(original_items, original_flow, reg);
    // A written selector remains provable only when both the original and the
    // final artifact write it exclusively through uninterruptible sign
    // toggles, and its decode is invariant under both signs.
    const bool sign_toggle_written =
        !unwritten &&
        register_written_only_by_uninterruptible_sign_toggles(
            original_items, original_flow, reg) &&
        register_written_only_by_uninterruptible_sign_toggles(
            final_items, final_flow, reg);
    if (!stable || (!unwritten && !sign_toggle_written))
      return std::nullopt;
    const std::string& value = preloads.at(preload->second).value;
    if (!has_proved_address_projection(value))
      return std::nullopt;
    std::optional<IndirectAddressEvaluation> decoded;
    try {
      decoded = evaluate_indirect_address(name, value, IndirectOperationKind::Flow, model);
    } catch (const std::exception&) {
      return std::nullopt;
    }
    if (!decoded.has_value() || !decoded->actual_flow_target.has_value() ||
        *decoded->actual_flow_target != targets.front().address)
      return std::nullopt;
    if (sign_toggle_written &&
        !sign_toggle_decode_is_invariant(name, value, targets.front().address, model))
      return std::nullopt;

    // Existing indirect commands must retain the same target identity.  A
    // newly converted direct flow has no original indirect-map entry and is
    // checked by the command-identity trace instead.
    const auto original_targets = original_flow.indirect_flow_targets.find(*command_origin);
    if (original_targets != original_flow.indirect_flow_targets.end()) {
      if (original_targets->second.size() != 1U ||
          original_targets->second.front().item_index != logical_target_origin)
        return std::nullopt;
    }
    result.push_back(NaturalTargetRuntimeSelectorProof{
        .original_command_item = *command_origin,
        .final_command_item = final_command,
        .original_target_item = logical_target_origin,
        .register_name = name,
        .delivered_preload = value,
        .decoded_target = *decoded->actual_flow_target,
        .final_target_address = targets.front().address,
        .stable_mutation_class = stable,
        .selector_unwritten = unwritten,
        .selector_sign_toggle_invariant = sign_toggle_written,
        .typed_target_matches_runtime_decode = true,
    });
  }
  std::sort(result.begin(), result.end(),
            [](const NaturalTargetRuntimeSelectorProof& left,
               const NaturalTargetRuntimeSelectorProof& right) {
              return std::tie(left.original_command_item, left.register_name) <
                     std::tie(right.original_command_item, right.register_name);
            });
  return result;
}

bool unchanged_command_effects_preserved(
    const std::vector<MachineItem>& original_items,
    const std::vector<MachineItem>& rewritten_items,
    const std::map<std::size_t, std::size_t>& new_item_by_origin,
    const std::vector<NaturalTargetFlowRewrite>& flows,
    const std::vector<DisplacedIndirectFlowRewrite>& displaced_flows,
    const std::vector<NaturalTargetAnchorCandidate>& anchors,
    const std::set<std::size_t>& transparently_removed_commands = {},
    std::string* failure = nullptr) {
  const auto reject = [&](std::size_t origin, const std::string& reason) {
    if (failure != nullptr)
      *failure = "origin=" + std::to_string(origin) + ":" + reason;
    return false;
  };
  std::set<std::size_t> converted;
  for (const NaturalTargetFlowRewrite& flow : flows)
    converted.insert(flow.original_command_item);
  std::map<std::size_t, int> displaced;
  for (const DisplacedIndirectFlowRewrite& rewrite : displaced_flows)
    displaced.emplace(rewrite.command_origin, rewrite.direct_opcode);
  for (std::size_t origin = 0; origin < original_items.size(); ++origin) {
    const MachineItem& before = original_items.at(origin);
    if (before.kind != MachineItemKind::Op)
      continue;
    if (transparently_removed_commands.contains(origin))
      continue;
    const auto found = new_item_by_origin.find(origin);
    if (found == new_item_by_origin.end())
      return reject(origin, "missing rewritten identity");
    const MachineItem& after = rewritten_items.at(found->second);
    if (after.kind != MachineItemKind::Op || before.stop_disposition != after.stop_disposition ||
        before.manual_interaction != after.manual_interaction)
      return reject(origin, "observable disposition changed");
    const auto displaced_command = displaced.find(origin);
    if (displaced_command != displaced.end()) {
      const OpcodeInfo& before_info = opcode_by_code(before.opcode);
      const OpcodeInfo& after_info = opcode_by_code(after.opcode);
      if (after.opcode != displaced_command->second ||
          before_info.stack_effect != after_info.stack_effect ||
          before_info.takes_address == after_info.takes_address) {
        return reject(origin, "displaced flow effect mismatch " +
                                  std::to_string(before.opcode) + "->" +
                                  std::to_string(after.opcode));
      }
    } else if (!converted.contains(origin) && before.opcode != after.opcode) {
      const bool proved_late_charge_digit =
          before.opcode >= 0x00 && before.opcode <= 0x09 &&
          after.opcode >= 0x00 && after.opcode <= 0x09 && !before.raw &&
          !after.raw &&
          std::any_of(anchors.begin(), anchors.end(), [&](const auto& anchor) {
            if (!anchor.selector.rebindable_late_bound_decimal_charge ||
                !has_late_selector_register_role(
                    before, anchor.selector.register_name) ||
                !has_late_selector_register_role(
                    after, anchor.selector.register_name)) {
              return false;
            }
            const bool high =
                std::any_of(before.roles.begin(), before.roles.end(),
                            [](const std::string& role) {
                              return role_starts_with(
                                  role, kLateSelectorHighRolePrefix);
                            }) &&
                std::any_of(after.roles.begin(), after.roles.end(),
                            [](const std::string& role) {
                              return role_starts_with(
                                  role, kLateSelectorHighRolePrefix);
                            });
            const bool low =
                std::any_of(before.roles.begin(), before.roles.end(),
                            [](const std::string& role) {
                              return role_starts_with(
                                  role, kLateSelectorLowRolePrefix);
                            }) &&
                std::any_of(after.roles.begin(), after.roles.end(),
                            [](const std::string& role) {
                              return role_starts_with(
                                  role, kLateSelectorLowRolePrefix);
                            });
            return high != low;
          });
      if (!proved_late_charge_digit)
        return reject(origin, "unproved opcode change " +
                                  std::to_string(before.opcode) + "->" +
                                  std::to_string(after.opcode));
    }
  }
  return true;
}

// A configured empty-return policy is not an external root. Consult the
// reachable, labelled execution contexts, including executable address words,
// rather than reserving its physical address when every return has a caller.
bool empty_return_may_be_observed(
    const std::vector<MachineItem>& items,
    const AuthoritativePostLayoutControlFlow& flow) {
  if (!flow.proved || flow.execution_states.empty() ||
      flow.execution_states.size() != flow.execution_successors.size() ||
      flow.execution_states.size() != flow.execution_edges.size())
    return true;
  for (std::size_t index = 0; index < flow.execution_states.size(); ++index) {
    const auto& state = flow.execution_states.at(index);
    if (state.item_index >= items.size())
      return true;
    if (state.return_stack.empty() &&
        std::any_of(flow.execution_edges.at(index).begin(),
                    flow.execution_edges.at(index).end(), [](const auto& edge) {
          return edge.kind == PostLayoutExecutionEdgeKind::Return;
        }))
      return true;
  }
  return false;
}

bool transparent_trampolines_proved(
    const std::vector<MachineItem>& items,
    const std::map<std::size_t, std::size_t>& new_item_by_origin,
    const std::map<std::size_t, int>& new_address_by_origin,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<TransparentTrampoline>& trampolines) {
  const ArtifactIndex index = index_artifact(items);
  const OpcodeInfo& jump = opcode_by_code(kJumpOpcode);
  if (jump.stack_effect != StackEffect::Preserves ||
      jump.x2_effect != X2Effect::Preserves)
    return false;
  std::set<std::size_t> trampoline_commands;
  for (const TransparentTrampoline& trampoline : trampolines) {
    const auto command = new_item_by_origin.find(trampoline.command_origin);
    const auto operand = new_item_by_origin.find(trampoline.operand_origin);
    const auto target = new_address_by_origin.find(trampoline.target_origin);
    if (command == new_item_by_origin.end() || operand == new_item_by_origin.end() ||
        target == new_address_by_origin.end()) {
      return false;
    }
    const MachineItem& jump_item = items.at(command->second);
    const MachineItem& address_item = items.at(operand->second);
    const int* encoded_target = std::get_if<int>(&address_item.target);
    if (jump_item.kind != MachineItemKind::Op || jump_item.opcode != kJumpOpcode ||
        jump_item.manual_interaction.has_value() ||
        address_item.kind != MachineItemKind::Address || address_item.raw ||
        !address_item.roles.empty() || encoded_target == nullptr ||
        *encoded_target != target->second ||
        index.item_addresses.at(operand->second) !=
            index.item_addresses.at(command->second) + 1) {
      return false;
    }
    trampoline_commands.insert(command->second);
  }
  for (const PostLayoutExternalEntryState& entry : flow.external_entries) {
    if (trampoline_commands.contains(entry.entry.item_index))
      return false;
    for (const PostLayoutCommandIdentity& slot : entry.return_stack) {
      if (trampoline_commands.contains(slot.item_index))
        return false;
    }
  }
  return !flow.empty_return_target.has_value() ||
         !trampoline_commands.contains(flow.empty_return_target->item_index) ||
         !empty_return_may_be_observed(items, flow);
}

bool transparent_split_bridges_proved(
    const std::vector<MachineItem>& items,
    const std::map<std::size_t, std::size_t>& new_item_by_origin,
    const std::map<std::size_t, int>& new_address_by_origin,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::vector<TransparentSplitBridge>& bridges) {
  const ArtifactIndex index = index_artifact(items);
  const OpcodeInfo& jump = opcode_by_code(kJumpOpcode);
  if (jump.stack_effect != StackEffect::Preserves ||
      jump.x2_effect != X2Effect::Preserves)
    return false;
  std::set<std::size_t> bridge_commands;
  for (const TransparentSplitBridge& bridge : bridges) {
    const auto command = new_item_by_origin.find(bridge.command_origin);
    const auto target = new_address_by_origin.find(bridge.target_origin);
    if (command == new_item_by_origin.end() || target == new_address_by_origin.end()) {
      return false;
    }
    const MachineItem& jump_item = items.at(command->second);
    if (jump_item.kind != MachineItemKind::Op ||
        jump_item.manual_interaction.has_value()) {
      return false;
    }
    if (bridge.selector_register >= 0) {
      const auto flow_target = flow.indirect_flow_targets.find(command->second);
      const OpcodeInfo& indirect = opcode_by_code(jump_item.opcode);
      if (jump_item.opcode != 0x80 + bridge.selector_register ||
          indirect.stack_effect != StackEffect::Preserves ||
          indirect.x2_effect != X2Effect::Preserves ||
          flow_target == flow.indirect_flow_targets.end() ||
          flow_target->second.size() != 1U ||
          flow_target->second.front().item_index !=
              new_item_by_origin.at(bridge.target_origin) ||
          flow_target->second.front().address != target->second) {
        return false;
      }
    } else {
      if (!bridge.operand_origin.has_value())
        return false;
      const auto operand = new_item_by_origin.find(*bridge.operand_origin);
      if (operand == new_item_by_origin.end())
        return false;
      const MachineItem& address_item = items.at(operand->second);
      const int* encoded_target = std::get_if<int>(&address_item.target);
      if (jump_item.opcode != kJumpOpcode ||
          address_item.kind != MachineItemKind::Address || address_item.raw ||
          !address_item.roles.empty() || encoded_target == nullptr ||
          *encoded_target != target->second ||
          index.item_addresses.at(operand->second) !=
              index.item_addresses.at(command->second) + 1) {
        return false;
      }
    }
    if (!bridge.reuses_existing_command)
      bridge_commands.insert(command->second);
  }
  for (const PostLayoutExternalEntryState& entry : flow.external_entries) {
    if (bridge_commands.contains(entry.entry.item_index))
      return false;
    for (const PostLayoutCommandIdentity& slot : entry.return_stack) {
      if (bridge_commands.contains(slot.item_index))
        return false;
    }
  }
  return !flow.empty_return_target.has_value() ||
         !bridge_commands.contains(flow.empty_return_target->item_index) ||
         !empty_return_may_be_observed(items, flow);
}

std::optional<CandidateArtifact> try_candidate(
    LayoutOrderCache& gap_layout_cache,
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control_flow,
    const NaturalTargetComponentLayoutOptions& options,
    const std::vector<DirectReference>& references,
    const std::vector<DirectFlowSite>& flows,
    const std::vector<SelectorCandidate>& selectors,
    const std::vector<NaturalTargetAnchorCandidate>& anchors,
    const std::vector<BoundedTarget>& bounded_target_origins,
    const TraceGraph& original_trace,
    ConvertedFlowEffectProofContext& flow_effect_proof_context,
    const std::vector<ExternalIdentity>& original_external,
    bool attempt_jump_folds,
    std::optional<std::size_t> preserved_jump_command,
    std::vector<std::string>* rejection_reasons,
    bool prefer_existing_flexible_target = true) {
  const auto reject = [&](std::string reason) -> std::optional<CandidateArtifact> {
    if (rejection_reasons != nullptr &&
        rejection_reasons->size() < options.maximum_rejection_reasons) {
      std::string detail;
      for (const NaturalTargetAnchorCandidate& anchor : anchors) {
        if (!detail.empty())
          detail += ",";
        detail += "R" + anchor.selector.register_name + "->" +
                  (selector_is_flexible(anchor.selector)
                       ? std::string("rebind")
                       : std::to_string(anchor.selector.fixed_target)) +
                  (anchor.via_trampoline ? std::string("/trampoline")
                                         : std::string{}) +
                  (anchor.split_prefix_cells > 0
                       ? "/split-" + std::to_string(anchor.split_prefix_cells)
                       : std::string{}) +
                  " target-item=" +
                  std::to_string(anchor.target_origin);
      }
      detail += ": " + reason;
      if (std::find(rejection_reasons->begin(), rejection_reasons->end(), detail) ==
          rejection_reasons->end()) {
        rejection_reasons->push_back(detail);
      }
    }
    return std::nullopt;
  };
  const bool has_flow_anchor =
      std::any_of(anchors.begin(), anchors.end(), [](const auto& anchor) {
        return anchor.flow_sites > 0;
      });
  const bool bounded_only =
      !has_flow_anchor && options.allow_size_neutral_bounded_layout &&
      !bounded_target_origins.empty();
  const bool absolute_only =
      !has_flow_anchor && options.allow_size_neutral_absolute_layout &&
      !options.required_absolute_targets.empty();
  const bool selector_target_only =
      !has_flow_anchor && options.allow_size_neutral_selector_target_layout &&
      !options.required_selector_targets.empty();
  const bool jump_fold_only =
      !has_flow_anchor && attempt_jump_folds &&
      options.allow_standalone_fallthrough_jump_fold;
  const bool releases_family = !options.released_flow_selector_registers.empty();
  const bool layout_only = !releases_family &&
      (bounded_only || absolute_only || selector_target_only || jump_fold_only);
  if (!has_flow_anchor && !layout_only && !releases_family)
    return reject("candidate has no natural-target anchors");
  std::vector<NaturalTargetFlowRewrite> rewrites;
  std::vector<DisplacedIndirectFlowRewrite> displaced_flows;
  std::vector<TransparentTrampoline> trampolines;
  std::set<std::size_t> excluded_direct_commands;
  if (preserved_jump_command.has_value())
    excluded_direct_commands.insert(*preserved_jump_command);
  std::vector<std::string> excluded_direct_failures;
  std::optional<std::vector<Cell>> converted;
  if (layout_only) {
    converted = make_cells(items);
    if (!converted.has_value())
      return reject("bounded layout input cannot be represented as complete cells");
  } else {
    for (;;) {
      rewrites.clear();
      displaced_flows.clear();
      trampolines.clear();
      converted = convert_direct_flows(items, flows, control_flow, anchors,
                                       excluded_direct_commands, rewrites,
                                       displaced_flows, trampolines,
                                       options.released_flow_selector_registers);
      if (!converted.has_value() || (rewrites.empty() && displaced_flows.empty())) {
        std::string reason = "direct-flow conversion failed";
        if (!excluded_direct_commands.empty()) {
          reason += " after excluding";
          for (const auto command : excluded_direct_commands)
            reason += " " + std::to_string(command);
          for (const auto& failure : excluded_direct_failures)
            reason += "; " + failure;
        }
        return reject(reason);
      }
      std::string failure;
      std::size_t failure_command = std::numeric_limits<std::size_t>::max();
      if (converted_flow_effects_equivalent(
              items, anchors, rewrites, displaced_flows, original_trace,
              flow_effect_proof_context, options.released_flow_selector_registers, &failure,
              &failure_command)) {
        break;
      }
      if (failure_command == std::numeric_limits<std::size_t>::max() ||
          !excluded_direct_commands.insert(failure_command).second) {
        return reject("direct-flow effect proof failed: " + failure);
      }
      excluded_direct_failures.push_back(failure);
    }
  }
  std::vector<Segment> segments = make_segments(*converted);
  std::size_t next_synthetic_origin =
      items.size() + displaced_flows.size() + 2U * trampolines.size();
  std::vector<TransparentSplitBridge> split_bridges;
  std::string split_failure;
  if (!apply_transparent_segment_splits(segments, anchors, next_synthetic_origin,
                                        split_bridges, &split_failure)) {
    return reject("fallthrough segment split could not be proved: " +
                  split_failure);
  }

  const std::optional<std::size_t> main = main_origin(control_flow);
  if (!main.has_value())
    return reject("main entry identity is ambiguous");
  std::vector<TransparentFallthroughJumpFold> jump_folds;
  if (attempt_jump_folds) {
    std::vector<TransparentFallthroughJumpFold> fold_candidates;
    for (const DirectReference& reference : references) {
      if (preserved_jump_command.has_value() &&
          reference.command != *preserved_jump_command) {
        continue;
      }
      if (reference.command < items.size() &&
          items.at(reference.command).kind == MachineItemKind::Op &&
          items.at(reference.command).opcode == kJumpOpcode) {
        fold_candidates.push_back(TransparentFallthroughJumpFold{
            .command_origin = reference.command,
            .operand_origin = reference.operand,
            .target_origin = reference.target,
        });
      }
    }
    {
      for (const DisplacedIndirectFlowRewrite& displaced : displaced_flows) {
        if (preserved_jump_command && displaced.command_origin != *preserved_jump_command) continue;
        if (displaced.direct_opcode == kJumpOpcode) {
          fold_candidates.push_back(TransparentFallthroughJumpFold{
              .command_origin = displaced.command_origin,
              .operand_origin = displaced.operand_origin,
              .target_origin = displaced.target_origin,
          });
        }
      }
      for (const auto& [command_origin, targets] :
           control_flow.indirect_flow_targets) {
        if (command_origin >= items.size() || targets.size() != 1U ||
            (preserved_jump_command && command_origin != *preserved_jump_command))
          continue;
        const MachineItem& command = items.at(command_origin);
        if (command.kind != MachineItemKind::Op || command.opcode < 0x87 ||
            command.opcode > 0x8e)
          continue;
        fold_candidates.push_back(TransparentFallthroughJumpFold{
            .command_origin = command_origin,
            .operand_origin = std::nullopt,
            .target_origin = targets.front().item_index,
        });
      }
    }
    std::sort(fold_candidates.begin(), fold_candidates.end(),
              [](const auto& left, const auto& right) {
        return std::tie(left.command_origin, left.operand_origin,
                        left.target_origin) <
               std::tie(right.command_origin, right.operand_origin,
                        right.target_origin);
              });
    fold_candidates.erase(
        std::unique(fold_candidates.begin(), fold_candidates.end(),
                    [](const auto& left, const auto& right) {
                      return left.command_origin == right.command_origin &&
                             left.operand_origin == right.operand_origin &&
                             left.target_origin == right.target_origin;
                    }),
        fold_candidates.end());
    std::string fold_failures =
        "converted artifact contains no direct jump candidate";
    for (const TransparentFallthroughJumpFold& fold : fold_candidates) {
      std::string fold_failure;
      if (apply_transparent_fallthrough_jump_fold(
              items, segments, fold, references, control_flow, *main,
              &fold_failure, options.allow_unreferenced_jump_labels)) {
        jump_folds.push_back(fold);
      } else {
        if (!fold_failures.empty())
          fold_failures += "; ";
        fold_failures += "command=" + std::to_string(fold.command_origin) +
                         " operand=" +
                         (fold.operand_origin.has_value()
                              ? std::to_string(*fold.operand_origin)
                              : std::string("indirect")) +
                         " target=" + std::to_string(fold.target_origin) +
                         ": " + fold_failure;
      }
    }
    if (jump_folds.empty()) {
      return reject("fallthrough jump fold could not be proved: " +
                    fold_failures);
    }
  }
  const ArtifactIndex original_index = index_artifact(items);
  if (*main >= original_index.item_addresses.size() ||
      original_index.item_addresses.at(*main) != 0)
    return reject("main entry is not physical cell 00");
  const std::optional<std::pair<std::size_t, int>> main_location =
      locate_origin(segments, *main);
  if (!main_location.has_value() || main_location->second != 0)
    return reject("main component identity cannot be located");

  std::vector<NaturalTargetPlacement> bounded_placements;
  bounded_placements.reserve(bounded_target_origins.size());
  for (const BoundedTarget& target : bounded_target_origins) {
    const auto target_location = locate_origin(segments, target.origin);
    if (!target_location.has_value())
      return reject("bounded target component identity cannot be located");
    bounded_placements.push_back(NaturalTargetPlacement{
        .target_segment = target_location->first,
        .target_offset = target_location->second,
        .maximum_address = target.maximum_address,
    });
  }

  std::vector<NaturalTargetPlacement> placements;
  std::vector<NaturalTargetPlacement> flexible_placements;
  std::map<std::size_t, const NaturalTargetAnchorCandidate*> anchor_by_target_origin;
  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    if (anchor.selector.origin != NaturalTargetSelectorOrigin::ExistingPreload &&
        anchor.selector.origin !=
            NaturalTargetSelectorOrigin::LateBoundDecimalCharge) {
      return reject("selector origin is not proof-supported");
    }
    const std::optional<std::size_t> placement_origin =
        physical_target_origin(anchor, trampolines);
    if (!placement_origin.has_value())
      return reject("trampoline target identity cannot be located");
    const auto target_location = locate_origin(segments, *placement_origin);
    if (!target_location.has_value())
      return reject("target component identity cannot be located");
    if (!anchor_by_target_origin
             .emplace(anchor.target_origin, &anchor)
             .second) {
      return reject("multiple selectors claim the same target identity");
    }
    NaturalTargetPlacement placement{
        .target_segment = target_location->first,
        .target_offset = target_location->second,
        .natural_target = anchor.selector.fixed_target,
        .selector_register = anchor.selector.register_index,
    };
    if (selector_is_flexible(anchor.selector)) {
      flexible_placements.push_back(placement);
    } else {
      placements.push_back(placement);
    }
  }
  for (const NaturalTargetRequiredAbsoluteTarget& required :
       options.required_absolute_targets) {
    const auto target_location = locate_origin(segments, required.target_item);
    if (!target_location.has_value())
      return reject("absolute target component identity cannot be located");
    placements.push_back(NaturalTargetPlacement{
        .target_segment = target_location->first,
        .target_offset = target_location->second,
      .natural_target = required.target_address,
    });
  }
  // A configured hardware policy is not an execution edge. Only a reachable
  // empty-stack return pins its continuation; closed calls may otherwise move
  // the command that happened to occupy the unused policy address.
  const bool observes_empty_return =
      empty_return_may_be_observed(items, control_flow);
  if (observes_empty_return && control_flow.empty_return_target.has_value()) {
    const auto& continuation = *control_flow.empty_return_target;
    const bool already_pinned = std::any_of(
        options.required_absolute_targets.begin(), options.required_absolute_targets.end(),
        [&](const NaturalTargetRequiredAbsoluteTarget& target) {
          return target.target_item == continuation.item_index &&
                 target.target_address == continuation.address;
        });
    if (!already_pinned) {
      const auto location = locate_origin(segments, continuation.item_index);
      if (!location.has_value())
        return reject("empty-return continuation identity cannot be located");
      placements.push_back(NaturalTargetPlacement{
          .target_segment = location->first,
          .target_offset = location->second,
          .natural_target = continuation.address,
      });
    }
  }
  std::vector<SplitBridgeDonor> split_bridge_donors;
  const auto command_is_control_identity =
      [&](const std::size_t command_origin) {
        return observes_empty_return && control_flow.empty_return_target.has_value() &&
               control_flow.empty_return_target->item_index == command_origin;
      };
  for (const auto& [command_origin, targets] :
       control_flow.indirect_flow_targets) {
    if (command_origin >= items.size() || targets.size() != 1U ||
        command_is_control_identity(command_origin)) {
      continue;
    }
    const MachineItem& command = items.at(command_origin);
    if (command.kind != MachineItemKind::Op || command.opcode < 0x80 ||
        command.opcode > 0x8e || command.manual_interaction.has_value() ||
        targets.front().item_index == command_origin) {
      continue;
    }
    const auto command_location = locate_origin(segments, command_origin);
    if (!command_location.has_value() || command_location->second != 0 ||
        segments.at(command_location->first).cells.size() != 1U ||
        command_location->first == main_location->first) {
      continue;
    }
    split_bridge_donors.push_back(SplitBridgeDonor{
        .command_origin = command_origin,
        .target_origin = targets.front().item_index,
        .selector_register = command.opcode - 0x80,
    });
  }
  const int jump_fold_savings = std::accumulate(
      jump_folds.begin(), jump_folds.end(), 0,
      [](int cells, const TransparentFallthroughJumpFold& fold) {
        return cells + fallthrough_jump_fold_removed_cells(fold);
      });
  const int converted_flow_budget =
      static_cast<int>(rewrites.size()) -
      static_cast<int>(displaced_flows.size()) -
      2 * static_cast<int>(trampolines.size()) -
      split_bridge_cells(split_bridges) + jump_fold_savings;
  const bool transactional_absolute_layout =
      (releases_family || !options.required_absolute_targets.empty()) &&
      options.maximum_transactional_growth_cells > 0;
  const int maximum_padding =
      layout_only
          ? std::max(0, options.maximum_transactional_growth_cells) +
                jump_fold_savings
      : transactional_absolute_layout || releases_family
          ? converted_flow_budget + options.maximum_transactional_growth_cells
          : converted_flow_budget -
                (options.allow_size_neutral_flow_rebind ? 0 : 1);
  if (maximum_padding < 0)
    return reject("address-selector displacement cannot produce a smaller artifact");
  std::optional<NaturalTargetLayoutVariant> selected_layout;
  if (layout_only) {
    selected_layout = layout_order_with_optional_split(
        gap_layout_cache, segments, main_location->first, placements, options.maximum_subset_states,
        maximum_padding, next_synthetic_origin,
        official_program_step_limit(options.address_space_model), bounded_placements,
        options.maximum_bounded_target_address, split_bridge_donors,
        transactional_absolute_layout);
  } else if (flexible_placements.size() == 1U) {
    // A retunable selector does not require relocation.  Keeping its already
    // proved target is both the safest semantic choice and a much smaller
    // search than rebuilding the complete component DP once for every address
    // in the official window. If it is impossible, use the bounded fallback.
    // If it needs padding or a split bridge, compare a fully proved bounded
    // alternative below rather than mistaking first-feasible for cheapest.
    NaturalTargetPlacement preferred_flexible = flexible_placements.front();
    const int official_last =
        std::min(99, official_program_last_address(options.address_space_model));
    if (preferred_flexible.natural_target <= 0 ||
        preferred_flexible.natural_target > official_last) {
      preferred_flexible.natural_target =
          segment_cells(segments.at(main_location->first));
    }
    if (prefer_existing_flexible_target && preferred_flexible.natural_target > 0 &&
        preferred_flexible.natural_target <= official_last) {
      std::vector<NaturalTargetPlacement> preferred = placements;
      preferred.push_back(preferred_flexible);
      selected_layout = layout_order_with_optional_split(
          gap_layout_cache, segments, main_location->first, preferred,
          options.maximum_subset_states, maximum_padding,
          next_synthetic_origin,
          official_program_step_limit(options.address_space_model), bounded_placements,
          options.maximum_bounded_target_address, split_bridge_donors);
    }
    if (!selected_layout.has_value()) {
      std::vector<NaturalTargetPlacement> all_bounded = bounded_placements;
      all_bounded.push_back(flexible_placements.front());
      selected_layout = layout_order_with_optional_split(
          gap_layout_cache, segments, main_location->first, placements,
          options.maximum_subset_states, maximum_padding,
          next_synthetic_origin,
          official_program_step_limit(options.address_space_model), all_bounded,
          std::min(options.maximum_bounded_target_address,
                   std::min(99, official_program_last_address(
                                    options.address_space_model))),
          split_bridge_donors);
    }
  } else if (!flexible_placements.empty()) {
    // Flexible selectors have no equality constraint on their target address:
    // their preload is rebuilt after flattening.  Fixed anchors alone define
    // the component geometry, while every flexible result is independently
    // range-checked and decoded below.  This avoids an exponential cartesian
    // search over address tuples and permits unrelated flexible carriers to
    // participate in the same globally proved layout.
    std::vector<NaturalTargetPlacement> all_bounded = bounded_placements;
    all_bounded.insert(all_bounded.end(), flexible_placements.begin(),
                       flexible_placements.end());
    selected_layout = layout_order_with_optional_split(
        gap_layout_cache, segments, main_location->first, placements,
        options.maximum_subset_states, maximum_padding,
        next_synthetic_origin,
        official_program_step_limit(options.address_space_model), all_bounded,
        std::min(options.maximum_bounded_target_address,
                 std::min(99, official_program_last_address(options.address_space_model))),
        split_bridge_donors);
  } else {
    selected_layout = layout_order_with_optional_split(
        gap_layout_cache, segments, main_location->first, placements,
        options.maximum_subset_states, maximum_padding, next_synthetic_origin,
        official_program_step_limit(options.address_space_model), bounded_placements,
        options.maximum_bounded_target_address, split_bridge_donors);
  }
  // A newly feasible preferred address is not necessarily cheapest: its
  // split bridge or padding can cost more than rebinding the same selector.
  // Run the bounded alternative through this entire proof transaction, once.
  // A failed alternative leaves the preferred candidate untouched; geometry
  // alone is never enough to displace it.
  if (prefer_existing_flexible_target && flexible_placements.size() == 1U &&
      selected_layout.has_value() && selected_layout->layout_cost > 0) {
    auto alternative = try_candidate(
        gap_layout_cache, items, preloads, control_flow, options, references, flows, selectors,
        anchors, bounded_target_origins, original_trace, flow_effect_proof_context,
        original_external, attempt_jump_folds, preserved_jump_command,
        rejection_reasons, false);
    const int preferred_cells = selected_layout->order.padding_cells +
        std::accumulate(selected_layout->segments.begin(),
                        selected_layout->segments.end(), 0,
                        [](int cells, const Segment& segment) {
          return cells + segment_cells(segment);
        });
    if (alternative.has_value() &&
        static_cast<int>(std::count_if(
            alternative->items.begin(), alternative->items.end(),
            [](const MachineItem& item) {
              return item.kind != MachineItemKind::Label;
            })) < preferred_cells)
      return alternative;
  }
  if (!selected_layout.has_value()) {
    std::string geometry =
        "no fallthrough-closed component assignment reaches every natural target; main=" +
        std::to_string(segment_cells(segments.at(main_location->first))) +
        "; padding-cap=" + std::to_string(maximum_padding) + "; fixed=";
    std::set<std::size_t> fixed_segments;
    for (const NaturalTargetPlacement& placement : placements) {
      if (!fixed_segments.empty())
        geometry += ",";
      fixed_segments.insert(placement.target_segment);
      geometry += std::to_string(placement.natural_target) + "@" +
                  std::to_string(placement.target_offset) + "+" +
                  std::to_string(segment_cells(segments.at(placement.target_segment)));
    }
    if (!flexible_placements.empty()) {
      geometry += "; flexible=";
      bool first_flexible = true;
      for (const NaturalTargetPlacement& flexible : flexible_placements) {
        if (!first_flexible)
          geometry += ",";
        first_flexible = false;
        geometry += "@" + std::to_string(flexible.target_offset) + "+" +
                    std::to_string(segment_cells(segments.at(flexible.target_segment)));
        fixed_segments.insert(flexible.target_segment);
      }
    }
    geometry += "; free=";
    bool first_free = true;
    for (std::size_t segment = 0; segment < segments.size(); ++segment) {
      if (segment == main_location->first || fixed_segments.contains(segment))
        continue;
      if (!first_free)
        geometry += ",";
      first_free = false;
      geometry += std::to_string(segment_cells(segments.at(segment)));
    }
    return reject(std::move(geometry));
  }

  segments = std::move(selected_layout->segments);
  if (!selected_layout->bridges.empty()) {
    split_bridges.insert(split_bridges.end(), selected_layout->bridges.begin(),
                         selected_layout->bridges.end());
    next_synthetic_origin += static_cast<std::size_t>(
        split_bridge_cells(selected_layout->bridges));
  }

  CandidateArtifact candidate;
  candidate.items = flatten_segments(segments, selected_layout->order.segments,
                                     selected_layout->order.padding_before_segment,
                                     candidate.new_item_by_origin);
  const std::map<std::size_t, int> new_address_by_origin =
      origin_addresses(candidate.items, candidate.new_item_by_origin);
  const bool bounded_targets_proved =
      std::all_of(bounded_target_origins.begin(), bounded_target_origins.end(),
                  [&](const BoundedTarget& target) {
                    const auto target_address = new_address_by_origin.find(target.origin);
                    return target_address != new_address_by_origin.end() &&
                           target_address->second >= 0 &&
                           target_address->second <=
                               std::min(options.maximum_bounded_target_address,
                                        target.maximum_address);
                  });
  if (!bounded_targets_proved)
    return reject("flattened component order missed a bounded target deadline");
  const bool absolute_targets_proved =
      std::all_of(options.required_absolute_targets.begin(),
                  options.required_absolute_targets.end(),
                  [&](const NaturalTargetRequiredAbsoluteTarget& required) {
                    const auto target_address =
                        new_address_by_origin.find(required.target_item);
                    return target_address != new_address_by_origin.end() &&
                           target_address->second == required.target_address;
                  });
  if (!absolute_targets_proved)
    return reject("flattened component order missed an absolute target address");
  std::map<std::size_t, int> target_address_by_origin;
  for (const auto& [target_origin, anchor] : anchor_by_target_origin) {
    const std::optional<std::size_t> physical =
        physical_target_origin(*anchor, trampolines);
    if (!physical.has_value())
      return reject("flattened component order lost a trampoline target");
    const auto target_address = new_address_by_origin.find(*physical);
    if (target_address == new_address_by_origin.end())
      return reject("flattened component order lost a selected target");
    if (!selector_is_flexible(anchor->selector) &&
        target_address->second != anchor->selector.fixed_target) {
      return reject("flattened component order missed a natural target");
    }
    if (selector_is_flexible(anchor->selector) &&
        (target_address->second <= 0 ||
         target_address->second >
             official_program_last_address(options.address_space_model))) {
      return reject("rebound address selector target is outside the official window");
    }
    if (anchor->selector.rebindable_natural_fractional_prefix.has_value() &&
        target_address->second > 99) {
      return reject("rebound natural fractional selector exceeds two address digits");
    }
    target_address_by_origin.emplace(target_origin, target_address->second);
  }
  for (NaturalTargetFlowRewrite& rewrite : rewrites)
    rewrite.target_address = target_address_by_origin.at(rewrite.original_target_item);

  std::set<std::size_t> removed_operands;
  std::set<std::size_t> removed_indirect_flow_commands;
  for (const NaturalTargetFlowRewrite& rewrite : rewrites) {
    const auto flow_site = std::find_if(
        flows.begin(), flows.end(), [&](const DirectFlowSite& site) {
          return site.command == rewrite.original_command_item;
        });
    if (flow_site == flows.end())
      return reject("converted direct-flow identity was lost");
    removed_operands.insert(flow_site->operand);
  }
  for (const TransparentFallthroughJumpFold& fold : jump_folds) {
    if (fold.operand_origin.has_value())
      removed_operands.insert(*fold.operand_origin);
    else
      removed_indirect_flow_commands.insert(fold.command_origin);
  }
  if (!retarget_direct_references(candidate.items, references, removed_operands,
                                  candidate.new_item_by_origin, new_address_by_origin, options.address_space_model) ||
      !retarget_indirect_facts(candidate.items, control_flow,
                               candidate.new_item_by_origin, new_address_by_origin,
                               rewrites, displaced_flows, anchors, trampolines,
                               removed_indirect_flow_commands) ||
      !retarget_trampolines(candidate.items, candidate.new_item_by_origin,
                            new_address_by_origin, trampolines) ||
      !retarget_split_bridges(candidate.items, candidate.new_item_by_origin,
                              new_address_by_origin, split_bridges)) {
    return reject("direct or indirect target rebinding failed");
  }

  for (const NaturalTargetAnchorCandidate& anchor : anchors) {
    if (!anchor.selector.rebindable_late_bound_decimal_charge)
      continue;
    if (!anchor.runtime_target_label.has_value())
      return reject("late-bound runtime selector has no target label");
    bool marked = false;
    for (MachineItem& item : candidate.items) {
      if (!has_late_selector_register_role(item,
                                           anchor.selector.register_name)) {
        continue;
      }
      for (std::string& role : item.roles) {
        if (role_starts_with(role, kLateSelectorHighRolePrefix)) {
          role = make_late_bound_decimal_selector_role(
              LateBoundDecimalSelectorPart::High,
              *anchor.runtime_target_label);
          marked = true;
        } else if (role_starts_with(role, kLateSelectorLowRolePrefix)) {
          role = make_late_bound_decimal_selector_role(
              LateBoundDecimalSelectorPart::Low,
              *anchor.runtime_target_label);
          marked = true;
        }
      }
    }
    if (!marked)
      return reject("late-bound runtime selector has no marked charge");
  }
  if (options.late_bound_runtime_selector_phase) {
    const std::optional<std::vector<std::string>> late_target_labels =
        late_bound_decimal_selector_target_labels(candidate.items);
    if (!late_target_labels.has_value())
      return reject("late-bound runtime selector markers are malformed");
    if (!late_target_labels->empty()) {
    LateBoundDecimalSelectorOptions bind_options;
    bind_options.minimum_target_address = 0;
    bind_options.maximum_target_address = 99;
    LateBoundDecimalSelectorResult rebound =
        rebind_late_bound_decimal_selectors(candidate.items, bind_options);
    if (!rebound.diagnostics.empty() || rebound.applied == 0)
      return reject("late-bound runtime selector charge rebinding failed");
    candidate.items = std::move(rebound.items);
    }
  }

  std::map<std::size_t, int> original_address_by_origin;
  for (std::size_t origin = 0; origin < items.size(); ++origin)
    original_address_by_origin.emplace(origin, original_index.item_addresses.at(origin));
  candidate.preloads = preloads;
  std::vector<NaturalTargetPreloadRewrite> preload_rewrites;
  std::string preload_failure;
  if (!rebind_preloads(items, control_flow, original_address_by_origin,
                       new_address_by_origin, selectors, anchors,
                       displaced_flows, trampolines,
                       options.deferred_selector_reconciliations,
                       options.address_space_model, candidate.preloads,
                       preload_rewrites, &preload_failure)) {
    return reject("runtime preload rebinding proof failed: " + preload_failure);
  }

  PostLayoutControlFlowOptions final_options;
  final_options.address_space_model = options.address_space_model;
  final_options.maximum_execution_states =
      static_cast<std::size_t>(options.maximum_execution_states);
  final_options.main_entry = 0;
  if (control_flow.empty_return_target.has_value()) {
    if (observes_empty_return) {
      const auto rebound =
          new_address_by_origin.find(control_flow.empty_return_target->item_index);
      if (rebound == new_address_by_origin.end())
        return reject("empty-return target identity was lost");
      if (rebound->second != control_flow.empty_return_target->address)
        return reject("empty-return hardware continuation changed physical address");
    }
    final_options.empty_return_target = control_flow.empty_return_target->address;
  }
  const AuthoritativePostLayoutControlFlow final_flow =
      build_post_layout_control_flow(candidate.items, final_options);
  if (!final_flow.proved) {
    return reject("final control-flow proof failed" +
                  (final_flow.reasons.empty() ? std::string{}
                                              : ": " + final_flow.reasons.front()));
  }

  std::map<std::size_t, std::size_t> original_origin_by_item;
  for (std::size_t index = 0; index < items.size(); ++index)
    original_origin_by_item.emplace(index, index);
  std::map<std::size_t, std::size_t> rewritten_origin_by_item;
  for (const auto& [origin, item_index] : candidate.new_item_by_origin)
    rewritten_origin_by_item.emplace(item_index, origin);
  std::map<std::size_t, std::size_t> transparent_aliases;
  for (const TransparentTrampoline& trampoline : trampolines)
    transparent_aliases.emplace(trampoline.command_origin, trampoline.target_origin);
  for (const TransparentSplitBridge& bridge : split_bridges)
    transparent_aliases.emplace(bridge.command_origin, bridge.target_origin);
  const TraceGraph* comparison_original_trace = &original_trace;
  // Check writeback only after representation binding: a normalized
  // negative-order encoding preserves its word, while the numerically equal
  // plain decimal seed does not. Prematurely checking the seed would reject
  // the very representation/layout composition this transaction proves.
  for (const auto& rewrite : rewrites) {
    const auto preload = std::find_if(candidate.preloads.begin(), candidate.preloads.end(),
                                     [&](const auto& value) {
      return value.register_name == rewrite.selector_register;
    });
    if (preload == candidate.preloads.end())
      continue; // Dynamic decimal charges have their separate runtime proof.
    std::string failure;
    if (!selector_writeback_is_unobserved(items, control_flow,
                                          rewrite.original_command_item, *preload,
                                          options.address_space_model, &failure))
      return reject("selector-data-writeback: " + failure);
  }
  for (const auto& displaced : displaced_flows) {
    const int reg = encoded_register(items.at(displaced.command_origin).opcode);
    const auto preload = std::find_if(preloads.begin(), preloads.end(), [&](const auto& value) {
      return value.register_name == register_name(reg);
    });
    if (preload != preloads.end() &&
        !selector_writeback_is_unobserved(items, control_flow, displaced.command_origin,
                                          *preload, options.address_space_model))
      return reject("displaced selector writeback changes a later data observation");
  }
  std::optional<TraceGraph> canonical_original_trace;
  std::map<std::size_t, std::size_t> canonical_original_aliases;
  for (const TransparentSplitBridge& bridge : split_bridges) {
    if (bridge.reuses_existing_command)
      canonical_original_aliases.emplace(bridge.command_origin,
                                         bridge.target_origin);
  }
  for (const TransparentFallthroughJumpFold& fold : jump_folds)
    canonical_original_aliases.emplace(fold.command_origin, fold.target_origin);
  if (!canonical_original_aliases.empty()) {
    canonical_original_trace = build_trace_graph(
        items, control_flow, original_origin_by_item,
        options.address_space_model, options.maximum_execution_states,
        &canonical_original_aliases);
    if (!canonical_original_trace.has_value())
      return reject("transparent source trace could not be canonicalized");
    comparison_original_trace = &*canonical_original_trace;
  }
  const bool trampolines_proved = transparent_trampolines_proved(
      candidate.items, candidate.new_item_by_origin, new_address_by_origin,
      final_flow, trampolines);
  const bool split_bridges_proved = transparent_split_bridges_proved(
      candidate.items, candidate.new_item_by_origin, new_address_by_origin,
      final_flow, split_bridges);
  const std::optional<TraceGraph> rewritten_trace = build_trace_graph(
      candidate.items, final_flow, rewritten_origin_by_item,
      options.address_space_model, options.maximum_execution_states,
      &transparent_aliases);
  const std::optional<std::vector<ExternalIdentity>> rewritten_external =
      external_identities(final_flow, rewritten_origin_by_item);
  const std::optional<std::vector<NaturalTargetRuntimeSelectorProof>> runtime_selectors =
      prove_runtime_selectors(items, control_flow, candidate.items, final_flow,
                              rewritten_origin_by_item, candidate.preloads,
                              options.address_space_model, transparent_aliases,
                              options.late_bound_runtime_selector_phase);
  if (!rewritten_trace.has_value())
    return reject("rewritten identity trace is incomplete");
  if (!rewritten_external.has_value())
    return reject("rewritten external-entry ledger is incomplete");
  if (!runtime_selectors.has_value())
    return reject("runtime selector proof failed");
  if (*rewritten_trace != *comparison_original_trace)
    return reject("rewritten identity trace differs from the logical input");
  if (*rewritten_external != original_external)
    return reject("rewritten external-entry ledger differs from the logical input");

  NaturalTargetComponentLayoutPlan& plan = candidate.plan;
  if (!anchors.empty()) {
    plan.selector_origin = anchors.front().selector.origin;
    plan.selector_register = anchors.front().selector.register_name;
    plan.natural_target = target_address_by_origin.at(anchors.front().target_origin);
  }
  plan.input_cells = original_index.cells;
  plan.output_cells = index_artifact(candidate.items).cells;
  plan.removed_cells = plan.input_cells - plan.output_cells;
  plan.moved_segments =
      count_moved_segments(selected_layout->order.segments);
  plan.rebound_indirect_flows = static_cast<int>(displaced_flows.size());
  plan.transparent_trampolines = static_cast<int>(trampolines.size());
  plan.transparent_split_bridges = static_cast<int>(split_bridges.size());
  plan.reused_split_bridge_commands = static_cast<int>(std::count_if(
      split_bridges.begin(), split_bridges.end(),
      [](const TransparentSplitBridge& bridge) {
        return bridge.reuses_existing_command;
      }));
  plan.fallthrough_jump_folds = static_cast<int>(jump_folds.size());
  plan.flows = std::move(rewrites);
  plan.preloads = std::move(preload_rewrites);
  plan.runtime_selectors = *runtime_selectors;
  plan.final_control_flow = final_flow;
  plan.control_flow_equivalent = true;
  plan.call_return_equivalent = true;
  std::string converted_flow_failure;
  int x2_reconvergence_flows = 0;
  const bool converted_flow_effects_proved =
      layout_only || converted_flow_effects_equivalent(
                          items, anchors, plan.flows, displaced_flows,
                           *comparison_original_trace,
                           flow_effect_proof_context, options.released_flow_selector_registers,
                           &converted_flow_failure,
                          nullptr, &x2_reconvergence_flows);
  plan.x2_reconvergence_flows = x2_reconvergence_flows;
  plan.bounded_targets = static_cast<int>(bounded_target_origins.size());
  plan.bounded_targets_proved = bounded_targets_proved;
  plan.size_neutral_bounded_layout = bounded_only && !releases_family;
  plan.absolute_targets =
      static_cast<int>(options.required_absolute_targets.size());
  plan.absolute_targets_proved = absolute_targets_proved;
  plan.size_neutral_absolute_layout = absolute_only && !releases_family;
  plan.transactional_selector_target_layout = selector_target_only;
  plan.transactional_growth_cells = std::max(0, -plan.removed_cells);
  plan.size_neutral_selector_target_layout =
      selector_target_only && plan.removed_cells == 0;
  plan.deferred_selector_reconciliations =
      static_cast<int>(options.deferred_selector_reconciliations.size());
  plan.deferred_selector_reconciliations_proved =
      options.deferred_selector_reconciliations.empty() ||
      (absolute_targets_proved && runtime_selectors.has_value());
  plan.size_neutral_flow_rebind =
      !bounded_only && options.allow_size_neutral_flow_rebind &&
      plan.removed_cells == 0;
  std::set<std::size_t> transparently_removed_commands;
  for (const TransparentFallthroughJumpFold& fold : jump_folds)
    transparently_removed_commands.insert(fold.command_origin);
  std::string unchanged_command_failure;
  const bool unchanged_command_effects_proved = unchanged_command_effects_preserved(
      items, candidate.items, candidate.new_item_by_origin, plan.flows,
      displaced_flows, anchors, transparently_removed_commands,
      &unchanged_command_failure);
  plan.stack_and_x2_equivalent =
      trampolines_proved && split_bridges_proved &&
      converted_flow_effects_proved && unchanged_command_effects_proved;
  plan.indirect_memory_equivalent = indirect_memory_facts_equivalent(
      control_flow, final_flow, rewritten_origin_by_item);
  plan.data_projection_equivalent = true;
  plan.final_artifact_proved =
      final_flow.proved && bounded_targets_proved && absolute_targets_proved &&
      plan.deferred_selector_reconciliations_proved;
  const int jump_fold_removed_cells = std::accumulate(
      jump_folds.begin(), jump_folds.end(), 0,
      [](int cells, const TransparentFallthroughJumpFold& fold) {
        return cells + fallthrough_jump_fold_removed_cells(fold);
      });
  const int expected_removed_cells =
      static_cast<int>(plan.flows.size()) -
      static_cast<int>(displaced_flows.size()) -
      2 * static_cast<int>(trampolines.size()) -
      split_bridge_cells(split_bridges) -
      selected_layout->order.padding_cells + jump_fold_removed_cells;
  const bool size_goal_proved =
      layout_only
          ? plan.removed_cells >= -maximum_padding
      : transactional_absolute_layout || releases_family
          ? plan.removed_cells >= -options.maximum_transactional_growth_cells
          : plan.removed_cells > 0 || plan.size_neutral_flow_rebind;
  plan.proved = plan.removed_cells == expected_removed_cells &&
                size_goal_proved && plan.control_flow_equivalent &&
                plan.call_return_equivalent && plan.stack_and_x2_equivalent &&
                plan.indirect_memory_equivalent && plan.data_projection_equivalent &&
                plan.final_artifact_proved;
  if (!plan.proved) {
    std::string reason = "final proof failed";
    if (plan.removed_cells != expected_removed_cells) {
      reason += ": size-accounting=" + std::to_string(plan.removed_cells) +
                "/" + std::to_string(expected_removed_cells);
    }
    if (!bounded_only && !transactional_absolute_layout &&
        plan.removed_cells <= 0 && !plan.size_neutral_flow_rebind)
      reason += ": nonpositive-size-saving";
    if (layout_only && plan.removed_cells < -maximum_padding)
      reason += ": layout-only-growth-exceeded";
    if (!plan.stack_and_x2_equivalent) {
      reason += ": stack-or-X2";
      if (!trampolines_proved)
        reason += "/trampoline";
      if (!split_bridges_proved)
        reason += "/split-bridge";
      if (!converted_flow_effects_proved)
        reason += "/converted-flow(" + converted_flow_failure + ")";
      if (!unchanged_command_effects_proved) {
        reason += "/unchanged-command";
        if (!unchanged_command_failure.empty())
          reason += "(" + unchanged_command_failure + ")";
      }
    }
    if (!plan.indirect_memory_equivalent)
      reason += ": indirect-memory";
    if (!plan.final_artifact_proved)
      reason += ": final-artifact";
    return reject(std::move(reason));
  }
  return candidate;
}

// Jump folding needs the ordering and the anchor trial, not a second
// copy of the complete artifact (typed commands, relocation map and CFG).
struct CandidateRank {
  int removed_cells;
  int fallthrough_jump_folds;
  int x2_reconvergence_flows;
  NaturalTargetSelectorOrigin selector_origin;
  int transparent_trampolines;
  int transparent_split_bridges;
  int natural_target;
  std::string selector_register;

  explicit CandidateRank(const NaturalTargetComponentLayoutPlan& plan)
      : removed_cells(plan.removed_cells),
        fallthrough_jump_folds(plan.fallthrough_jump_folds),
        x2_reconvergence_flows(plan.x2_reconvergence_flows),
        selector_origin(plan.selector_origin),
        transparent_trampolines(plan.transparent_trampolines),
        transparent_split_bridges(plan.transparent_split_bridges),
        natural_target(plan.natural_target),
        selector_register(plan.selector_register) {}
};

bool better_rank(const CandidateRank& left, const CandidateRank& right) {
  if (left.removed_cells != right.removed_cells)
    return left.removed_cells > right.removed_cells;
  // At equal size, erasing a terminal jump is both faster and more
  // composable than merely exchanging selector families: the latter remains
  // available to a subsequent bounded round, while a different component
  // order can make the fallthrough opportunity disappear.
  if (left.fallthrough_jump_folds != right.fallthrough_jump_folds)
    return left.fallthrough_jump_folds >
           right.fallthrough_jump_folds;
  if (left.x2_reconvergence_flows != right.x2_reconvergence_flows)
    return left.x2_reconvergence_flows < right.x2_reconvergence_flows;
  if (left.selector_origin != right.selector_origin) {
    return left.selector_origin == NaturalTargetSelectorOrigin::ExistingPreload;
  }
  if (left.transparent_trampolines != right.transparent_trampolines)
    return left.transparent_trampolines < right.transparent_trampolines;
  if (left.transparent_split_bridges != right.transparent_split_bridges)
    return left.transparent_split_bridges < right.transparent_split_bridges;
  return std::tie(left.natural_target, left.selector_register) <
         std::tie(right.natural_target, right.selector_register);
}

bool better_candidate(const CandidateArtifact& left, const CandidateArtifact& right) {
  return better_rank(CandidateRank(left.plan), CandidateRank(right.plan));
}

} // namespace

std::vector<DeferredNaturalTargetSelectorAllocation>
deferred_selector_allocation_impl(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control_flow,
    const std::map<std::string, int>& encoded_selector_targets,
    const PostLayoutControlFlowOptions& control_options,
    const DeferredNaturalTargetSelectorAllocationOptions& options,bool diverse,
    bool existing_families_only = false, std::optional<int> release_home = std::nullopt) {
  std::vector<DeferredNaturalTargetSelectorAllocation> result;
  const auto model = control_options.address_space_model;
  if (!control_flow.proved || control_flow.address_space_model != model ||
      options.maximum_assignments == 0 || options.maximum_candidates == 0 ||
      options.maximum_growth_cells < 0 || items.size() > 640U ||
      has_executable_address_words(items))
    return result;
  // This is the ordinary logical space. Side-entry consumers need a separate
  // encoded-counter transport certificate, not just an equal physical target.
  if (std::any_of(items.begin(), items.end(), [&](const auto& item) {
        // A release-only transformation leaves every other direct operand
        // untouched. The trace below still checks side counters and saved
        // return domains. Never reinterpret an indirect encoded counter.
        return item.raw || (item.formal_opcode && !release_home) || item.indirect_flow_formal_targets ||
            (item.kind == MachineItemKind::Address &&
             !std::holds_alternative<std::string>(item.target));
      }))
    return result;
  bool unique = false;
  const auto preload_by_register = preload_index(preloads, unique);
  if (!unique) return result;
  const auto index = index_artifact(items);
  // A release never converts an existing direct operand. In particular a
  // protected formal helper elsewhere is not permission to change that
  // operand, but neither is it a reason to reject the whole transaction.
  const auto references = release_home
      ? std::optional<std::vector<DirectReference>>{std::in_place}
      : collect_direct_references(items, index, model, options.allow_descriptive_operand_origins);
  if (!references) return result;
  const auto direct = shortenable_direct_flows(*references, items);

  const bool typed_resume_transport =
      (existing_families_only || options.allow_typed_resume_conversion) &&
      prove_post_layout_input_boundaries(items,control_flow).proved;
  const auto protected_input=[&](const MachineItem& command){
    return command.manual_interaction && !(typed_resume_transport &&
        command.manual_interaction->kind==ManualInteractionAnchorKind::ContinuousResume);
  };
  struct Carrier {
    int reg = -1;
    std::size_t preload = 0;
    int encoded = -1;
    std::optional<std::size_t> old_target;
  };
  std::vector<Carrier> carriers;
  for (int reg = 7; reg <= 14; ++reg) {
    if (release_home && (*release_home != reg || register_has_nonflow_use(items, reg)))
      continue;
    const auto name = register_name(reg);
    const auto found = preload_by_register.find(name);
    if (found == preload_by_register.end() ||
        !is_literal_runtime_preload(preloads[found->second]) ||
        register_is_written(items, control_flow, reg))
      continue;
    const auto& preload = preloads[found->second];
    if (!has_proved_address_projection(preload.value)) continue;
    std::optional<IndirectAddressEvaluation> decoded;
    try {
      decoded = evaluate_indirect_address(name, preload.value,
                                           IndirectOperationKind::Flow, model);
    } catch (const std::exception&) {
      continue;
    }
    if (!decoded || !decoded->actual_flow_target || !decoded->formal_address ||
        decoded->formal_address->kind != FormalAddressKind::Official)
      continue;
    Carrier carrier{reg, found->second, *decoded->actual_flow_target, {}};
    bool valid = true;
    for (const auto source : indirect_flow_uses(items, reg)) {
      const auto target = target_origin_for_flow_use(control_flow, source);
      const auto origin = encoded_selector_targets.find(name);
      const auto& command = items[source];
      if (!target || (carrier.old_target && carrier.old_target != target) ||
          origin == encoded_selector_targets.end() || origin->second != carrier.encoded ||
          protected_input(command) || command.borrowed_entry_phase_selector ||
          is_proved_dynamic_selector_consumer(command) ||
          !command.indirect_flow_targets || command.indirect_flow_targets->empty() ||
          !std::all_of(command.indirect_flow_targets->begin(),
                       command.indirect_flow_targets->end(), [](const auto& target_value) {
                         return std::holds_alternative<std::string>(target_value);
                       }) ||
          !selector_writeback_is_unobserved(items, control_flow, source, preload, model)) {
        valid = false;
        break;
      }
      carrier.old_target = target;
    }
    if (valid && (!carrier.old_target &&
        register_has_nonflow_use(items, reg) &&
        !indirect_writeback_preserves_literal_word(*decoded, preload.value)))
      valid = false;
    if (valid) carriers.push_back(carrier);
  }
  // A single-carrier conversion already belongs to ordinary natural-target
  // layout. This lane searches coupled allocation choices without stealing
  // that older lane's finite candidate budget.
  if (release_home ? (carriers.size() != 1U || !carriers.front().old_target)
                   : carriers.size() < 2U) return result;

  struct Group {
    std::size_t target = 0;
    std::string label;
    int old_indirect = 0;
    int direct_count = 0;
  };
  std::vector<Group> groups;
  const auto add_group = [&](std::size_t target) -> std::optional<std::size_t> {
    const auto old = std::find_if(groups.begin(), groups.end(),
        [&](const auto& group) { return group.target == target; });
    if (old != groups.end()) return static_cast<std::size_t>(old - groups.begin());
    std::optional<std::string> label;
    for (const auto& [name, address] : index.label_addresses)
      if (address == index.item_addresses[target] && (!label || name < *label)) label = name;
    if (!label) return std::nullopt;
    groups.push_back({target, *label, 0, 0});
    return groups.size() - 1U;
  };
  for (const auto& carrier : carriers)
    if (carrier.old_target) {
      const auto group = add_group(*carrier.old_target);
      if (!group) return result;
      groups[*group].old_indirect +=
          static_cast<int>(indirect_flow_uses(items, carrier.reg).size());
    }
  std::map<std::size_t, DirectFlowSite> direct_by_command;
  for (const auto& site : direct) {
    if (release_home) break;
    if (protected_input(items[site.command]) || items[site.command].borrowed_entry_phase_selector)
      continue;
    const auto group = add_group(site.target);
    if (!group) continue;
    ++groups[*group].direct_count;
    direct_by_command.emplace(site.command, site);
  }
  if (groups.size() < (release_home ? 1U : 2U) || groups.size() > 16U) return result;
  std::map<int, std::size_t> carrier_by_register;
  for (std::size_t c = 0; c < carriers.size(); ++c)
    carrier_by_register.emplace(carriers[c].reg, c);
  std::map<std::size_t, std::size_t> group_by_target;
  for (std::size_t g = 0; g < groups.size(); ++g) group_by_target.emplace(groups[g].target, g);

  std::map<std::size_t, std::size_t> identity;
  for (std::size_t i = 0; i < items.size(); ++i) identity.emplace(i, i);
  const auto trace = build_trace_graph(items, control_flow, identity, model,
                                       static_cast<int>(control_options.maximum_execution_states));
  const auto external = external_identities(control_flow, identity);
  if (!trace || !external) return result;
  const auto effects = build_converted_flow_effect_proof_context(
      items, control_flow, *trace, detail::active_flow_proof_cache);

  struct Assignment {
    std::vector<int> group_by_carrier;
    int delta = 0;
  };
  std::vector<Assignment> assignments;
  std::vector<int> chosen(carriers.size(), -1);
  // There are at most 16 target groups and eight stable carriers. A
  // complete assignment fits eight five-bit fields (0 is released).
  // Admission still follows enumeration order; the set is membership only.
  std::unordered_set<std::uint64_t> seen_assignments;
  std::size_t work = 0;
  // Enumerate a bounded matching, not a sequence of pairwise greedy swaps.
  // Whole-family permutations run first; replacements by direct-only groups
  // and complete releases then use their own remaining assignment choices.
  const auto enumerate = [&](auto&& self, std::size_t at, bool incumbent_groups_only,
                              std::uint32_t occupied, std::uint64_t encoding) -> void {
    if ((!diverse && assignments.size() >= options.maximum_assignments) || ++work > 20000U) return;
    if (at == carriers.size()) {
      int delta = 0;
      for (std::size_t g = 0; g < groups.size(); ++g)
        delta += (occupied & (std::uint32_t{1} << g))
            ? -groups[g].direct_count : groups[g].old_indirect;
      bool same = true;
      for (std::size_t c = 0; c < carriers.size(); ++c)
        same = same && ((chosen[c] < 0 && !carriers[c].old_target) ||
            (chosen[c] >= 0 && carriers[c].old_target ==
                                      groups[static_cast<std::size_t>(chosen[c])].target));
      if (same || delta > options.maximum_growth_cells || !seen_assignments.insert(encoding).second)
        return;
      assignments.push_back({chosen, delta});
      return;
    }
    std::vector<int> choices;
    if (carriers[at].old_target)
      choices.push_back(static_cast<int>(group_by_target.at(*carriers[at].old_target)));
    for (std::size_t g = 0; g < groups.size(); ++g)
      if ((!incumbent_groups_only || groups[g].old_indirect > 0) &&
          std::find(choices.begin(), choices.end(), static_cast<int>(g)) == choices.end())
        choices.push_back(static_cast<int>(g));
    if (incumbent_groups_only && !carriers[at].old_target) choices.clear();
    if (!incumbent_groups_only || !carriers[at].old_target) choices.push_back(-1);
    for (int group : choices) {
      const auto bit = group >= 0 ? (std::uint32_t{1} << static_cast<unsigned>(group)) : 0U;
      if (occupied & bit) continue;
      chosen[at] = group;
      self(self, at + 1U, incumbent_groups_only, occupied | bit,
          (encoding << 5U) | static_cast<std::uint64_t>(group + 1));
      if ((!diverse && assignments.size() >= options.maximum_assignments) || work > 20000U) break;
    }
    chosen[at] = -1;
  };
  if (release_home) {
    const int cost = groups.front().old_indirect;
    if (cost <= 0 || cost > options.maximum_growth_cells) return result;
    assignments.push_back({{-1}, cost});
  } else {
    enumerate(enumerate, 0, true, 0, 0);
    if(!existing_families_only)enumerate(enumerate, 0, false, 0, 0);
  }
  std::stable_sort(assignments.begin(), assignments.end(),
      [](const auto& a, const auto& b) { return a.delta < b.delta; });

  if(diverse) {
    struct Tier {
      std::vector<std::vector<Assignment>> buckets;
      std::unordered_map<std::uint32_t, std::size_t> bucket_by_targets;
    };
    std::map<int, Tier> tiers;
    for(auto& assignment:assignments) {
      std::uint32_t targets = 0;
      for (int group : assignment.group_by_carrier)
        if (group >= 0) targets |= std::uint32_t{1} << static_cast<unsigned>(group);
      auto& tier = tiers[assignment.delta];
      const auto [at, fresh] = tier.bucket_by_targets.emplace(targets, tier.buckets.size());
      if (fresh) tier.buckets.emplace_back();
      tier.buckets[at->second].push_back(std::move(assignment));
    }
    assignments.clear();
    for(auto& [delta,tier]:tiers) {
      (void)delta;
      for(std::size_t depth=0;;++depth) {
        bool any=false;
        for(auto& bucket:tier.buckets)if(depth<bucket.size()) {
          any=true;assignments.push_back(std::move(bucket[depth]));
        }
        if(!any)break;
      }
    }
  }

  if(diverse && assignments.size()>options.maximum_assignments) assignments.resize(options.maximum_assignments);
  const auto prove_assignment = [&](const Assignment& assignment)
      -> std::optional<DeferredNaturalTargetSelectorAllocation> {
    std::map<std::size_t, const Carrier*> selected;
    std::vector<NaturalTargetAnchorCandidate> anchors;
    std::vector<int> released;
    for (std::size_t c = 0; c < carriers.size(); ++c) {
      released.push_back(carriers[c].reg);
      const int g = assignment.group_by_carrier[c];
      if (g < 0) continue;
      selected.emplace(groups[static_cast<std::size_t>(g)].target, &carriers[c]);
      anchors.push_back({.selector = {
            .register_index = carriers[c].reg,
            .register_name = register_name(carriers[c].reg),
            .value = preloads[carriers[c].preload].value,
            .fixed_target = carriers[c].encoded},
          .target_origin = groups[static_cast<std::size_t>(g)].target});
    }
    std::vector<NaturalTargetFlowRewrite> shortened;
    std::vector<DisplacedIndirectFlowRewrite> expanded;
    std::set<std::size_t> erased;
    std::map<std::size_t, std::pair<int, std::string>> replacements;
    bool valid = true;
    for (std::size_t source = 0; source < items.size(); ++source) {
      const auto& old = items[source];
      if (old.kind != MachineItemKind::Op) continue;
      std::optional<std::size_t> target;
      std::optional<int> direct_opcode;
      if (const auto site = direct_by_command.find(source); site != direct_by_command.end()) {
        target = site->second.target;
        direct_opcode = site->second.direct_opcode;
      } else if (is_indirect_flow(old.opcode) &&
                 carrier_by_register.contains(encoded_register(old.opcode))) {
        target = target_origin_for_flow_use(control_flow, source);
        direct_opcode = direct_opcode_for_indirect_flow(old.opcode);
      } else {
        continue;
      }
      if (!target || !direct_opcode || !group_by_target.contains(*target)) {
        valid = false;
        break;
      }
      const auto pick = selected.find(*target);
      const int next_opcode = pick == selected.end() ? *direct_opcode
          : *indirect_family_for_direct_flow(*direct_opcode) + pick->second->reg;
      if (next_opcode == old.opcode) continue;
      const auto& label = groups[group_by_target.at(*target)].label;
      replacements.emplace(source, std::pair{next_opcode, label});
      if (is_indirect_flow(old.opcode)) {
        if (pick == selected.end())
          expanded.push_back({source, items.size() + expanded.size(), *target, next_opcode});
        // Same-family R7..Re substitutions have identical conditional X2,
        // stack and number-entry transfers; only their separately proved
        // selector writebacks differ.
      } else {
        erased.insert(direct_by_command.at(source).operand);
        shortened.push_back({source, *target, register_name(pick->second->reg), old.opcode});
      }
    }
    if (!valid || replacements.empty()) return std::nullopt;
    const auto prove_effects = [&] {
      auto local_effects = effects; // Only the selected trace handle is mutable.
      return converted_flow_effects_equivalent(
          items, anchors, shortened, expanded, *trace, local_effects, released);
    };
    if (!release_home && !prove_effects()) return std::nullopt;
    DeferredNaturalTargetSelectorAllocation candidate;
    for (const auto& [target, carrier] : selected) {
      (void)target;
      candidate.encoded_selector_targets.emplace(register_name(carrier->reg), carrier->encoded);
    }
    std::map<std::size_t, std::size_t> origin_by_item;
    std::map<std::size_t, std::size_t> new_by_origin;
    for (std::size_t source = 0; source < items.size(); ++source) {
      if (erased.contains(source)) {
        if (source > 0 && items[source - 1U].kind == MachineItemKind::Label) valid = false;
        continue;
      }
      auto item = items[source];
      const auto change = replacements.find(source);
      if (change != replacements.end()) {
        item.opcode = change->second.first;
        item.mnemonic = opcode_by_code(item.opcode).name;
        item.logical_register_name.reset();
        item.indirect_flow_targets.reset();
        if (is_indirect_flow(item.opcode))
          item.indirect_flow_targets = std::vector<IrTarget>{change->second.second};
      }
      new_by_origin.emplace(source, candidate.items.size());
      origin_by_item.emplace(candidate.items.size(), source);
      candidate.items.push_back(std::move(item));
      if (change != replacements.end() && is_indirect_flow(items[source].opcode) &&
          !is_indirect_flow(change->second.first))
        candidate.items.push_back(MachineItem::address(change->second.second));
    }
    if (!valid) return std::nullopt;
    const auto final_flow = build_post_layout_control_flow(candidate.items, control_options);
    if (!final_flow.proved || (typed_resume_transport &&
        !prove_post_layout_input_boundaries(candidate.items,final_flow).proved)) return std::nullopt;
    if (release_home) {
      // Releasing an entire stable family can change X2 on a conditional
      // fallthrough. A recall saves the equal old X; a genuinely fresh digit
      // synchronizes X2. Establish that on BOTH graphs, without assuming
      // closed entry, borrowing a later conversion's effects or discarding a
      // return frame. The identity trace below is independently mandatory.
      const auto immediate_join = [&](const std::vector<MachineItem>& image,
                                       const AuthoritativePostLayoutControlFlow& graph,
                                       bool rewritten) {
        std::optional<std::vector<bool>> fresh;
        for (const auto& [old_index, replacement] : replacements) {
          const auto& before = opcode_by_code(items[old_index].opcode);
          const auto& after = opcode_by_code(replacement.first);
          if (direct_opcode_for_indirect_flow(items[old_index].opcode) != replacement.first ||
              before.stack_effect != after.stack_effect ||
              before.takes_address == after.takes_address) return false;
          if (!is_indirect_conditional(items[old_index].opcode)) {
            if (before.x2_effect != after.x2_effect) return false;
            continue;
          }
          if (!before.conditional_x2_effect || !after.conditional_x2_effect ||
              before.conditional_x2_effect->jump != after.conditional_x2_effect->jump)
            return false;
          if (before.conditional_x2_effect->fallthrough == after.conditional_x2_effect->fallthrough)
            continue;
          const auto command = rewritten ? new_by_origin.at(old_index) : old_index;
          bool reached = false;
          for (std::size_t s = 0; s < graph.execution_states.size(); ++s) {
            if (graph.execution_states[s].item_index != command) continue;
            bool fallthrough = false;
            for (const auto& edge : graph.execution_edges[s]) {
              if (edge.kind != PostLayoutExecutionEdgeKind::Fallthrough) continue;
              fallthrough = true;
              const auto& successor = graph.execution_states.at(edge.target_state);
              const auto& next = image.at(successor.item_index);
              if (next.kind != MachineItemKind::Op || next.raw || next.manual_interaction)
                return false;
              if (next.opcode >= 0x60 && next.opcode <= 0x6e) continue;
              if (next.opcode < 0 || next.opcode > 9) return false;
              if (!fresh) fresh = analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(
                  image, graph, 100000);
              if (!fresh || !fresh->at(edge.target_state)) return false;
            }
            if (!fallthrough) return false;
            reached = true;
          }
          if (!reached) return false;
        }
        return true;
      };
      // For a full release both proofs are sufficient independently.
      // Prefer the local one; fall back to the full proof on either miss.
      if (!(immediate_join(items, control_flow, false) &&
            immediate_join(candidate.items, final_flow, true)) && !prove_effects())
        return std::nullopt;
    }
    for (const auto& [source, change] : replacements) {
      const auto final_source = new_by_origin.at(source);
      if (is_indirect_flow(change.first)) {
        const auto& carrier = carriers[carrier_by_register.at(encoded_register(change.first))];
        if (!selector_writeback_is_unobserved(candidate.items, final_flow, final_source,
                                               preloads[carrier.preload], model)) {
          valid = false;
          break;
        }
      }
    }
    if (!valid || !indirect_memory_facts_equivalent(control_flow, final_flow, origin_by_item) ||
        !trace_graph_matches(candidate.items, final_flow, origin_by_item, model, *trace) ||
        external_identities(final_flow, origin_by_item) != external)
      return std::nullopt;
    candidate.changed_flows = static_cast<int>(replacements.size());
    candidate.cell_delta = machine_cell_count(candidate.items) - index.cells;
    if (candidate.cell_delta != assignment.delta) return std::nullopt;
    return candidate;
  };
  const auto workers = detail::layout_worker_count();
  for (std::size_t first = 0; first < assignments.size() &&
       result.size() < options.maximum_candidates;) {
    // At most as many simultaneous proofs as remaining output slots, so
    // no proof is started beyond the frontier the serial loop would visit.
    const auto count = std::min({static_cast<std::size_t>(workers),
        assignments.size() - first, options.maximum_candidates - result.size()});
    if (count == 1U) {
      if (auto candidate = prove_assignment(assignments[first]))
        result.push_back(std::move(*candidate));
    } else {
      std::vector<std::optional<DeferredNaturalTargetSelectorAllocation>> batch(count);
      detail::evaluate_layout_jobs(count, [&](std::size_t at) {
        batch[at] = prove_assignment(assignments[first + at]);
      }, workers);
      for (auto& candidate : batch)
        if (candidate) result.push_back(std::move(*candidate));
    }
    first += count;
  }
  return result;
}

std::optional<DeferredNaturalTargetSelectorAllocation> release_natural_target_flow_home(
    const std::vector<MachineItem>& items, const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& flow,
    const std::map<std::string, int>& encoded, const PostLayoutControlFlowOptions& options,
    int reg, int maximum_growth) {
  if (reg < 7 || reg > 14 || maximum_growth <= 0) return std::nullopt;
  auto result = deferred_selector_allocation_impl(items, preloads, flow, encoded, options,
      {.maximum_assignments=1, .maximum_candidates=1, .maximum_growth_cells=maximum_growth},
      false, false, reg);
  if (result.empty()) return std::nullopt;
  return std::move(result.front());
}

std::vector<DeferredNaturalTargetSelectorAllocation>
deferred_natural_target_selector_allocations(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control_flow,
    const std::map<std::string, int>& encoded_selector_targets,
    const PostLayoutControlFlowOptions& control_options,
    const DeferredNaturalTargetSelectorAllocationOptions& options) {return deferred_selector_allocation_impl(items,preloads,control_flow,encoded_selector_targets,control_options,options,false);}
std::vector<DeferredNaturalTargetSelectorAllocation>
balanced_deferred_natural_target_selector_allocations(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control_flow,
    const std::map<std::string, int>& encoded_selector_targets,
    const PostLayoutControlFlowOptions& control_options,
    const DeferredNaturalTargetSelectorAllocationOptions& options) {return deferred_selector_allocation_impl(items,preloads,control_flow,encoded_selector_targets,control_options,options,true);}


std::vector<DeferredNaturalTargetSelectorAllocation>
permuted_deferred_natural_target_selector_allocations(
    const std::vector<MachineItem>& items,const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& flow,const std::map<std::string,int>& encoded,
    const PostLayoutControlFlowOptions& control,const DeferredNaturalTargetSelectorAllocationOptions& options) {
  return deferred_selector_allocation_impl(items,preloads,flow,encoded,control,options,false,true);
}

std::optional<std::string> rebind_proved_natural_fractional_selector_preload(
    const std::vector<MachineItem>& items, const PreloadReport& preload,
    int old_target, int new_target, AddressSpaceModel model) {
  if (!is_literal_runtime_preload(preload) ||
      !preload.retunable_natural_fractional_prefix.has_value()) {
    return std::nullopt;
  }
  int register_index_value = -1;
  try {
    register_index_value = register_index(register_from_text(preload.register_name));
  } catch (const std::exception&) {
    return std::nullopt;
  }
  const std::optional<std::string> family =
      proved_natural_fractional_selector_family(
          items, register_index_value, preload.value,
          *preload.retunable_natural_fractional_prefix);
  if (!family.has_value() ||
      !preload_value_targets(preload.register_name, preload.value, old_target, model)) {
    return std::nullopt;
  }
  const std::optional<std::string> rebound =
      natural_fractional_selector_family_value(*family, new_target);
  if (!rebound.has_value() ||
      !preload_value_targets(preload.register_name, *rebound, new_target, model)) {
    return std::nullopt;
  }
  return rebound;
}


namespace {
// A ROM logical operation consumes seven mantissa nibbles, not the
// exponent or the leading digit. Construct an exact positive decimal
// representative with the requested integer address suffix. This is not a
// numeric equivalence: each observation of the word has to be proved below.
std::optional<std::string> logical_payload_address_word(std::string_view old, int target) {
  // The caller has proved old is an eight-digit positive integer.
  // Prefer changing only the scale. Change the leading digit only when
  // the address includes it. Never round a mantissa to make an address fit.
  for (bool change_leading : {false, true}) {
    for (std::size_t width = 1; width <= (change_leading ? 2U : old.size()); ++width) {
      int lead = old.front() - '0';
      if (change_leading) {
        lead = width == 1 ? target : target / 10;
        if (lead < 1 || lead > 9) continue;
      }
      const int address = width == 1 ? lead : old[width - 1] - '0' +
          10 * (width == 2 ? lead : old[width - 2] - '0');
      if (address != target) continue;
      std::string candidate(old);
      candidate.front() = static_cast<char>('0' + lead);
      if (width < candidate.size()) {
        candidate.insert(width, 1, '.');
        while (candidate.back() == '0') candidate.pop_back();
        if (candidate.back() == '.') candidate.pop_back();
      }
      return candidate;
    }
  }
  return std::nullopt;
}

// On R7..Re even a "stable" call can right-align the integral part of a
// positive-order fractional word. A logical read after that operation sees
// a DIFFERENT mantissa. Admit a split lifetime only when every data read
// precedes every flow use along execution paths (including subsequent turns).
bool mask_read_phase_ends_before_addressing(
    const std::vector<MachineItem>& items, int reg,
    const AuthoritativePostLayoutControlFlow& flow) {
  const auto addresses = [&](const MachineItem& it) {
    return it.kind == MachineItemKind::Op && is_indirect_flow(it.opcode) &&
           encoded_register(it.opcode) == reg;
  };
  // Cheap sufficient negative filter, not an ordering proof. Keep cold
  // section permutations with interleaved uses on the old bit-proof path.
  bool started = false;
  for (const auto& it : items) {
    if (started && direct_recall_of(it, reg)) return false;
    started |= addresses(it);
  }
  if (!started) return false;
  std::vector<bool> seen(flow.execution_states.size());
  std::vector<std::size_t> todo;
  const auto put = [&](std::size_t s) {
    if (!seen[s]) { seen[s] = true; todo.push_back(s); }
  };
  for (std::size_t s = 0; s < flow.execution_states.size(); ++s)
    if (addresses(items[flow.execution_states[s].item_index]))
      for (auto k : flow.execution_successors[s]) put(k);
  if (todo.empty()) return false;
  while (!todo.empty()) {
    const auto s = todo.back();
    todo.pop_back();
    if (direct_recall_of(items[flow.execution_states[s].item_index], reg)) return false;
    for (auto k : flow.execution_successors[s]) put(k);
  }
  return true;
}

std::optional<std::string> rebind_masked_selector_preload(
    const std::vector<MachineItem>& items, const PreloadReport& preload,
    const AuthoritativePostLayoutControlFlow& flow, int new_target,
    AddressSpaceModel model, const std::vector<PreloadReport>* runtime_preloads,
    bool phase_only = false) {
  const auto& old = preload.value;
  if ((!runtime_preloads && !phase_only) || old.size() != 8U || old.front() < '1' || old.front() > '9' ||
      !std::all_of(old.begin(), old.end(), [](char c) { return c >= '0' && c <= '9'; }) ||
      new_target < 0 || new_target > 99)
    return std::nullopt;
  const int reg = register_index(preload.register_name);
  const auto same_payload = phase_only ? logical_payload_address_word(old, new_target) : std::nullopt;
  if (phase_only && (!same_payload || !mask_read_phase_ends_before_addressing(items, reg, flow)))
    return std::nullopt;
  std::string value = same_payload.value_or(old);
  if (!same_payload) {
    value[6] = static_cast<char>('0' + new_target / 10);
    value[7] = static_cast<char>('0' + new_target % 10);
  }
  const auto old_word = evaluate_indirect_address(preload.register_name, old,
      IndirectOperationKind::Flow, model);
  const auto new_word = evaluate_indirect_address(preload.register_name, value,
      IndirectOperationKind::Flow, model);
  if (!old_word || !new_word || new_word->actual_flow_target != new_target ||
      !indirect_writeback_preserves_literal_word(*old_word, old))
    return std::nullopt;
  if (same_payload) {
    if (!new_word->result_value || !new_word->formal_address ||
        new_word->formal_address->kind != FormalAddressKind::Official) return std::nullopt;
    const auto again = evaluate_indirect_address(preload.register_name, *new_word->result_value,
        IndirectOperationKind::Flow, model);
    if (!again || !again->formal_address || again->formal_address->opcode != new_word->formal_address->opcode ||
        !indirect_writeback_preserves_literal_value(*again, *new_word->result_value)) return std::nullopt;
  } else if (!indirect_writeback_preserves_literal_word(*new_word, value)) return std::nullopt;
  std::vector<std::size_t> reads;
  for (std::size_t at = 0; at < items.size(); ++at) {
    const auto& item = items[at];
    if (item.kind != MachineItemKind::Op)
      continue;
    if (item.raw || indirect_memory_uses_register(item, reg))
      return std::nullopt;
    if (!direct_recall_of(item, reg))
      continue;
    const auto logical = next_cell_item(items, at);
    const auto overwrite = logical ? next_cell_item(items, *logical) : std::nullopt;
    // A bitwise result alone is insufficient: AND saves its old X (the
    // changed mask) in physical X1. Fractional-part immediately kills that
    // difference, using the already equal result and preserving hidden X2.
    if (item.manual_interaction || !logical || !overwrite ||
        items[*logical].kind != MachineItemKind::Op || items[*logical].raw ||
        items[*logical].opcode < 0x37 || items[*logical].opcode > (same_payload ? 0x39 : 0x37) ||
        items[*overwrite].kind != MachineItemKind::Op || items[*overwrite].opcode != 0x35 ||
        items[*overwrite].raw || items[*logical].manual_interaction || items[*overwrite].manual_interaction ||
        opcode_by_code(items[*logical].opcode).x2_effect != X2Effect::Preserves ||
        opcode_by_code(0x35).x2_effect != X2Effect::Preserves)
      return std::nullopt;
    bool reached = false;
    for (std::size_t state = 0; state < flow.execution_states.size(); ++state) {
      if (flow.execution_states[state].item_index != at)
        continue;
      reached = true;
      const auto& next = flow.execution_successors[state];
      if (next.size() != 1U || flow.execution_states[next[0]].item_index != *logical)
        return std::nullopt;
      const auto& following = flow.execution_successors[next[0]];
      if (following.size() != 1U ||
          flow.execution_states[following[0]].item_index != *overwrite)
        return std::nullopt;
    }
    if (!reached)
      return std::nullopt;
    reads.push_back(at);
  }
  if (reads.empty())
    return std::nullopt;
  if (same_payload) return value;
  std::uint32_t changed = 0;
  for (std::size_t i = 1; i < old.size(); ++i)
    changed = (changed << 4U) | static_cast<std::uint32_t>((old[i] - '0') ^ (value[i] - '0'));
  // Other R7..Re words may be rebound in the same layout transaction. Do not
  // prove one changed mask using zero bits of another independently changed
  // mask: two individually harmless rewrites need not compose. Forget every
  // layout-allocatable preload, including this selector, in the bit proof.
  std::vector<PreloadReport> invariant_preloads;
  for (const auto& candidate : *runtime_preloads)
    if (candidate.register_name.size() == 1U &&
        candidate.register_name[0] >= '0' && candidate.register_name[0] <= '6' &&
        candidate.value.size() == 8U && candidate.value[0] >= '1' &&
        candidate.value[0] <= '9' &&
        std::all_of(candidate.value.begin(), candidate.value.end(),
                    [](char c) { return c >= '0' && c <= '9'; }))
      invariant_preloads.push_back(candidate);
  // With no known seed or clear command this lattice remains top everywhere.
  // Avoid rebuilding a fixed point for each speculative target in that case.
  if (invariant_preloads.empty() &&
      std::none_of(items.begin(), items.end(), [](const auto& item) {
        return item.kind == MachineItemKind::Op && !item.raw && item.opcode == 0x0d;
      }))
    return std::nullopt;
  const auto proof = prove_post_layout_mantissa_bits(items, invariant_preloads, flow, reads);
  if (proof.exhausted)
    return std::nullopt;
  for (const auto read : reads) {
    const auto bits = proof.x_possible_bits.find(read);
    if (bits == proof.x_possible_bits.end() || (bits->second & changed) != 0)
      return std::nullopt;
  }
  return value;
}

constexpr std::string_view kPhaseMask = "phase-mask:";

bool phase_selector_targets(const DeliveredSelectorLayout& layout, int reg, int target) {
  if (!layout.flow.proved || register_is_written(layout.items, layout.flow, reg)) return false;
  bool seen = false;
  for (std::size_t i = 0; i < layout.items.size(); ++i) {
    const auto& it = layout.items[i];
    if (it.kind != MachineItemKind::Op || !is_indirect_flow(it.opcode) ||
        encoded_register(it.opcode) != reg) continue;
    const auto targets = layout.flow.indirect_flow_targets.find(i);
    if (it.raw || it.indirect_flow_formal_targets || targets == layout.flow.indirect_flow_targets.end() ||
        targets->second.size() != 1U || targets->second.front().address != target) return false;
    seen = true;
  }
  return seen;
}

bool phase_mask_delivered(const DeliveredSelectorLayout& layout, const PreloadReport& word) {
  if (!word.retunable_natural_fractional_prefix ||
      !word.retunable_natural_fractional_prefix->starts_with(kPhaseMask) ||
      !is_literal_runtime_preload(word) || word.register_name.size() != 1U ||
      std::string_view("789abcde").find(word.register_name) == std::string_view::npos) return false;
  auto origin = word;
  origin.value = word.retunable_natural_fractional_prefix->substr(kPhaseMask.size());
  if (!word.lowered_data_value || *word.lowered_data_value != origin.value) return false;
  origin.retunable_natural_fractional_prefix.reset();
  const auto model = layout.flow.address_space_model;
  const auto address = evaluate_indirect_address(word.register_name, word.value, IndirectOperationKind::Flow, model);
  if (!address || !address->actual_flow_target ||
      !phase_selector_targets(layout, register_index(word.register_name), *address->actual_flow_target))
    return false;
  const auto exact = rebind_masked_selector_preload(layout.items, origin, layout.flow,
      *address->actual_flow_target, model, nullptr, true);
  return exact && *exact == word.value;
}
} // namespace

std::optional<PreloadReport> phase_split_logical_selector(const DeliveredSelectorLayout& before,
    const PreloadReport& word, const DeliveredSelectorLayout& after, int old_target, int new_target) {
  const auto model = before.flow.address_space_model;
  if (old_target == new_target || !before.flow.proved || !after.flow.proved ||
      model != after.flow.address_space_model || word.retunable_natural_fractional_prefix ||
      !is_literal_runtime_preload(word) || word.register_name.size() != 1U ||
      std::string_view("789abcde").find(word.register_name) == std::string_view::npos ||
      word.value.size() != 8U || !word.lowered_data_value || *word.lowered_data_value != word.value ||
      !preload_value_targets(word.register_name, word.value, old_target, model) ||
      !phase_selector_targets(before, register_index(word.register_name), old_target)) return {};
  const auto value = rebind_masked_selector_preload(before.items, word, before.flow, new_target,
      model, nullptr, true);
  if (!value) return {};
  auto candidate = word;
  candidate.value = *value;
  candidate.retunable_natural_fractional_prefix = std::string(kPhaseMask) + word.value;
  return phase_mask_delivered(after, candidate) ? std::optional{std::move(candidate)} : std::nullopt;
}

bool phase_mask_preloads_proved(const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads, AddressSpaceModel model) {
  std::shared_ptr<const AuthoritativePostLayoutControlFlow> flow;
  for (const auto& word : preloads) {
    if (!word.retunable_natural_fractional_prefix ||
        !word.retunable_natural_fractional_prefix->starts_with(kPhaseMask)) continue;
    if (!flow) flow = shared_post_layout_control_flow(items, {.address_space_model=model, .empty_return_target=1});
    if (!flow || !phase_mask_delivered({items, *flow}, word)) return false;
  }
  return true;
}

std::optional<std::string> rebind_stable_preloaded_indirect_flow_selector(
    const std::vector<MachineItem>& items, const PreloadReport& preload,
    const AuthoritativePostLayoutControlFlow& control_flow, int old_target,
    int new_target, AddressSpaceModel model,
    const std::vector<PreloadReport>* runtime_preloads) {
  if (!control_flow.proved || control_flow.address_space_model != model)
    return std::nullopt;
  int reg = -1;
  try {
    reg = register_index(register_from_text(preload.register_name));
  } catch (const std::exception&) {
    return std::nullopt;
  }
  if (reg < 0 || reg > 0x0e ||
      indirect_selector_mutation(preload.register_name) !=
          IndirectSelectorMutation::Stable ||
      register_is_written(items, control_flow, reg) ||
      !is_literal_runtime_preload(preload) ||
      !preload_value_targets(preload.register_name, preload.value, old_target,
                             model)) {
    return std::nullopt;
  }
  if (old_target == new_target)
    return preload.value;
  const bool discarded_data_only =
      old_target >= 0 && old_target <= 99 && new_target >= 0 && new_target <= 99 &&
      preload.value == std::to_string(old_target) &&
      prove_discarded_indirect_selector_reads_unobserved(items, control_flow, reg);
  if (!register_has_nonflow_use(items, reg) || discarded_data_only) {
    if (new_target < 0 || new_target > official_program_last_address(model))
      return std::nullopt;
    // A decimal 100 selects 00, not A0. Preloaded address-only words can use
    // canonical BCD counters in the entire official window; runtime decimal
    // charges and data-bearing words do not inherit this wider codec.
    const std::string address_value = new_target <= 99
        ? std::to_string(new_target) : format_official_address(new_target, model);
    if (preload_value_targets(preload.register_name, address_value, new_target,
                              model)) {
      return address_value;
    }
    return std::nullopt;
  }
  const NonFlowUseProjection projection =
      prove_fractional_nonflow_projection(items, reg);
  if (projection.proved && projection.has_fractional_recall) {
    const auto rebound = rebind_stable_decimal_value(preload.value, new_target);
    if (rebound.has_value() &&
        fractional_projection_survives_rebind(preload.value, *rebound) &&
        preload_value_targets(preload.register_name, *rebound, new_target, model)) {
      return rebound;
    }
  }
  if (const auto masked = rebind_masked_selector_preload(
          items, preload, control_flow, new_target, model, runtime_preloads))
    return masked;
  return rebind_proved_natural_fractional_selector_preload(
      items, preload, old_target, new_target, model);
}

PreloadedIndirectFlowCellErasurePlan
plan_preloaded_indirect_flow_cell_erasure(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control_flow,
    std::size_t erased_item_index, int erased_address,
    AddressSpaceModel model, const DeliveredSelectorLayout* delivered) {
  PreloadedIndirectFlowCellErasurePlan result;
  result.preloads = preloads;
  const auto reject = [&](std::string reason) {
    result.reasons.push_back(std::move(reason));
    return result;
  };
  if (!control_flow.proved)
    return reject("cell-erasure selector proof requires authoritative control flow");
  if (erased_item_index >= items.size() ||
      items.at(erased_item_index).kind == MachineItemKind::Label) {
    return reject("cell-erasure selector proof has no executable erased item");
  }
  int address = 0;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    if (item_index == erased_item_index && address != erased_address)
      return reject("erased item does not occupy the claimed physical address");
    if (items.at(item_index).kind != MachineItemKind::Label)
      ++address;
  }

  bool unique_preloads = false;
  const std::map<std::string, std::size_t> preload_by_register =
      preload_index(result.preloads, unique_preloads);
  if (!unique_preloads)
    return reject("cell-erasure selector preloads are not unique by register");

  struct RequiredRebind {
    int old_target = -1;
    int new_target = -1;
  };
  std::map<int, RequiredRebind> required_by_register;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const MachineItem& item = items.at(item_index);
    if (item.kind != MachineItemKind::Op || !is_indirect_flow(item.opcode))
      continue;
    const auto targets = control_flow.indirect_flow_targets.find(item_index);
    if (targets == control_flow.indirect_flow_targets.end() ||
        targets->second.empty()) {
      return reject("an indirect command has no typed target before cell erasure");
    }
    std::vector<int> original_addresses;
    std::vector<int> rebound_addresses;
    bool target_moves = false;
    for (const PostLayoutCommandIdentity& target : targets->second) {
      if (target.item_index == erased_item_index || target.address == erased_address)
        return reject("an indirect command targets the erased cell");
      original_addresses.push_back(target.address);
      rebound_addresses.push_back(target.address > erased_address
                                       ? target.address - 1
                                       : target.address);
      target_moves = target_moves || target.address > erased_address;
    }
    result.original_targets[item_index] = std::move(original_addresses);
    result.rebound_targets[item_index] = std::move(rebound_addresses);
    if (!target_moves)
      continue;
    // Late-bound decimal consumers carry exact target identities, while their
    // phase-local selector charges are materialized only after final layout.
    // Moving all identities here is therefore sufficient; the existing final
    // binder will derive each delivered decimal value from the new address.
    if (is_late_bound_selector_consumer(item))
      continue;
    if (targets->second.size() != 1U) {
      std::string detail = "a moving indirect command at item " +
                           std::to_string(item_index) + " through R" +
                           register_name(encoded_register(item.opcode)) +
                           " has typed targets";
      for (const PostLayoutCommandIdentity& target : targets->second)
        detail += " " + std::to_string(target.address);
      return reject(std::move(detail));
    }
    const PostLayoutCommandIdentity& target = targets->second.front();
    const int rebound_address = target.address - 1;

    const int reg = encoded_register(item.opcode);
    const RequiredRebind required{target.address, rebound_address};
    const auto [existing, inserted] = required_by_register.emplace(reg, required);
    if (!inserted && (existing->second.old_target != required.old_target ||
                      existing->second.new_target != required.new_target)) {
      return reject("one stable selector register would require multiple targets after erasure");
    }
  }

  for (const auto& [reg, required] : required_by_register) {
    const std::string name = register_name(reg);
    const auto preload = preload_by_register.find(name);
    if (name.empty() || preload == preload_by_register.end()) {
      return reject("cell-erasure selector has no literal runtime preload");
    }
    PreloadReport& report = result.preloads.at(preload->second);
    const std::string old_value = report.value;
    std::optional<std::string> rebound =
        rebind_stable_preloaded_indirect_flow_selector(
            items, report, control_flow, required.old_target,
            required.new_target, model, &preloads);
    if (!rebound && delivered) {
      if (auto split = phase_split_logical_selector({items, control_flow}, report, *delivered,
              required.old_target, required.new_target)) {
        report = std::move(*split);
        rebound = report.value;
      }
    }
    if (!rebound.has_value()) {
      return reject("cell-erasure selector cannot preserve its non-flow value while retargeting");
    }
    if (*rebound == old_value)
      continue;
    report.value = *rebound;
    result.preload_rewrites.push_back(NaturalTargetPreloadRewrite{
        .register_name = name,
        .old_value = old_value,
        .new_value = *rebound,
        .fractional_projection_only = report.retunable_natural_fractional_prefix.has_value() &&
            !report.retunable_natural_fractional_prefix->starts_with(kPhaseMask),
    });
  }

  result.proved = true;
  return result;
}

std::optional<std::vector<MachineItem>> normalize_natural_target_overflow_formals(
    const std::vector<MachineItem>& items, AddressSpaceModel model) {
  const std::optional<OverflowTargetNormalization> normalized =
      normalize_overflow_formals(items, model);
  if (!normalized.has_value())
    return std::nullopt;
  return normalized->items;
}

static NaturalTargetComponentLayoutResult compute_natural_target_component_layout(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control_flow,
    const NaturalTargetComponentLayoutOptions& options) {
  NaturalTargetComponentLayoutResult result{
      .items = items,
      .preloads = preloads,
  };
  LayoutOrderCache gap_layout_cache{
      .maximum_entries = options.memoize_layout_geometry
                             ? options.maximum_subset_states : 0U,
  };
  result.plan.input_cells = index_artifact(items).cells;
  result.plan.output_cells = result.plan.input_cells;

  if (!control_flow.proved) {
    add_reason(result.plan, "input post-layout control flow is not authoritative");
    return result;
  }
  const std::optional<OverflowTargetNormalization> normalized =
      normalize_overflow_formals(items, options.address_space_model);
  if (!normalized.has_value()) {
    add_reason(result.plan, "overflow label formal operands cannot be normalized safely");
    return result;
  }
  const std::vector<MachineItem>& logical_items = normalized->items;
  const AuthoritativePostLayoutControlFlow* logical_flow = &control_flow;
  std::optional<AuthoritativePostLayoutControlFlow> rebuilt_logical_flow;
  if (normalized->changed) {
    PostLayoutControlFlowOptions logical_flow_options;
    logical_flow_options.address_space_model = options.address_space_model;
    logical_flow_options.maximum_execution_states =
        static_cast<std::size_t>(options.maximum_execution_states);
    if (control_flow.empty_return_target.has_value())
      logical_flow_options.empty_return_target = control_flow.empty_return_target->address;
    rebuilt_logical_flow =
        build_post_layout_control_flow(logical_items, logical_flow_options);
    if (!rebuilt_logical_flow->proved) {
      add_reason(result.plan, "logical overflow-label control flow is not authoritative");
      return result;
    }
    logical_flow = &*rebuilt_logical_flow;
  }
  if (options.maximum_execution_states <= 0 || options.maximum_subset_states == 0U) {
    add_reason(result.plan, "proof search cap is not positive");
    return result;
  }
  if (!options.released_flow_selector_registers.empty() &&
      options.maximum_transactional_growth_cells < 0) {
    add_reason(result.plan, "selector release has an exhausted growth allowance");
    return result;
  }
  if (options.require_size_neutral_absolute_layout &&
      (!options.allow_size_neutral_absolute_layout ||
       options.required_absolute_targets.empty())) {
    add_reason(result.plan,
               "required neutral absolute layout has no enabled absolute target");
    return result;
  }
  const ArtifactIndex index = index_artifact(logical_items);
  std::map<std::size_t, int> bounded_target_limits;
  // An atomic erasure can displace an immutable data selector while moving
  // its address-only or certified fractional companions freely. Their decimal
  // rebindings still have a two-digit target domain. Include that domain in
  // placement, rather than selecting an unencodable order and abandoning the
  // whole reconciliation when the final runtime proof rejects it.
  // A provisional runtime charge can extend past 99 before erasure. That
  // does not widen the independently decoded domain of a preloaded selector.
  if ((options.constrain_rebindable_selector_targets ||
       !options.deferred_selector_reconciliations.empty()) &&
      options.maximum_bounded_target_address >= 0) {
    const int decimal_companion_maximum = std::min(99, options.maximum_bounded_target_address);
    std::set<int> examined_registers;
    for (const auto& [source_item, targets] : control_flow.indirect_flow_targets) {
      if (targets.size() != 1U || source_item >= items.size())
        continue;
      const int reg = encoded_register(items.at(source_item).opcode);
      if (reg < 0 || reg > 0x0e || !examined_registers.insert(reg).second)
        continue;
      const std::string name = register_name(reg);
      const auto preload = std::find_if(
          preloads.begin(), preloads.end(),
          [&](const PreloadReport& value) { return value.register_name == name; });
      if (preload == preloads.end())
        continue;
      const auto& target = targets.front();
      int companion_maximum=decimal_companion_maximum;
      const int official_maximum=std::min(official_program_last_address(options.address_space_model),options.maximum_bounded_target_address);
      if(official_maximum>99 && rebind_stable_preloaded_indirect_flow_selector(
          items,*preload,control_flow,target.address,official_maximum,
          options.address_space_model,&preloads))companion_maximum=official_maximum;
      // A fractional family need not represent 00: removing its trailing
      // zeros can change the address exposed by the delivered mantissa.
      // Probe the bounded address domain, not one arbitrary sentinel, before
      // deciding that a companion selector is fixed.
      bool rebindable = false;
      for (int probe_target = 0;
           probe_target <= companion_maximum; ++probe_target) {
        if (probe_target == target.address)
          continue;
        if (rebind_stable_preloaded_indirect_flow_selector(
                items, *preload, control_flow, target.address, probe_target,
                options.address_space_model)) {
          rebindable = true;
          break;
        }
      }
      if (rebindable)
        bounded_target_limits.emplace(target.item_index, companion_maximum);
    }
  }
  if (!options.required_bounded_target_labels.empty()) {
    if (options.maximum_bounded_target_address < 0) {
      add_reason(result.plan, "bounded target address limit is negative");
      return result;
    }
    std::set<std::string> duplicate_labels;
    std::set<std::string> seen_labels;
    for (const MachineItem& item : logical_items) {
      if (item.kind == MachineItemKind::Label && !seen_labels.insert(item.name).second)
        duplicate_labels.insert(item.name);
    }
    for (const std::string& label : options.required_bounded_target_labels) {
      const auto label_address = index.label_addresses.find(label);
      if (label.empty() || duplicate_labels.contains(label) ||
          label_address == index.label_addresses.end()) {
        add_reason(result.plan, "bounded target label is missing or duplicated: " + label);
        return result;
      }
      const auto cell_item = index.cell_items.find(label_address->second);
      if (cell_item == index.cell_items.end()) {
        add_reason(result.plan, "bounded target label has no executable cell: " + label);
        return result;
      }
      const auto [bound, inserted] = bounded_target_limits.emplace(
          cell_item->second, options.maximum_bounded_target_address);
      if (!inserted)
        bound->second = std::min(bound->second, options.maximum_bounded_target_address);
    }
  }
  std::vector<BoundedTarget> bounded_target_origins;
  for (const auto& [origin, maximum] : bounded_target_limits)
    bounded_target_origins.push_back({origin, maximum});
  const std::optional<std::vector<DirectReference>> references =
      collect_direct_references(logical_items, index, options.address_space_model);
  if (!references.has_value()) {
    add_reason(result.plan, "direct command identities cannot be resolved exactly");
    return result;
  }
  const std::vector<DirectFlowSite> flows =
      shortenable_direct_flows(*references, logical_items);
  std::vector<std::size_t> direct_jump_fold_seeds;
  for (const DirectReference& reference : *references) {
    if (reference.command < logical_items.size() &&
        logical_items.at(reference.command).kind == MachineItemKind::Op &&
        logical_items.at(reference.command).opcode == kJumpOpcode) {
      direct_jump_fold_seeds.push_back(reference.command);
    }
  }
  std::sort(direct_jump_fold_seeds.begin(), direct_jump_fold_seeds.end());
  direct_jump_fold_seeds.erase(
      std::unique(direct_jump_fold_seeds.begin(), direct_jump_fold_seeds.end()),
      direct_jump_fold_seeds.end());
  const bool has_displaced_jump_fold_seed =
      std::any_of(logical_flow->indirect_flow_targets.begin(),
                  logical_flow->indirect_flow_targets.end(),
                  [&](const auto& entry) {
                    const std::size_t command = entry.first;
                    return command < logical_items.size() &&
                           logical_items.at(command).kind == MachineItemKind::Op &&
                           direct_opcode_for_indirect_flow(
                               logical_items.at(command).opcode) == kJumpOpcode;
                  });
  const bool has_jump_fold_seed = !direct_jump_fold_seeds.empty() ||
                                  has_displaced_jump_fold_seed;
  std::set<std::size_t> absolute_target_items;
  for (const NaturalTargetRequiredAbsoluteTarget& required :
       options.required_absolute_targets) {
    if (required.target_item >= logical_items.size() ||
        logical_items.at(required.target_item).kind != MachineItemKind::Op ||
        required.target_address < 0 ||
        required.target_address >
            official_program_last_address(options.address_space_model) ||
        !absolute_target_items.insert(required.target_item).second) {
      add_reason(result.plan,
                 "required absolute targets are invalid or duplicated");
      return result;
    }
  }
  std::set<std::size_t> deferred_selector_sources;
  for (const NaturalTargetDeferredSelectorReconciliation& reconciliation :
       options.deferred_selector_reconciliations) {
    const auto absolute = std::find_if(
        options.required_absolute_targets.begin(),
        options.required_absolute_targets.end(),
        [&](const NaturalTargetRequiredAbsoluteTarget& required) {
          return required.target_item == reconciliation.target_item &&
                 required.target_address ==
                     reconciliation.final_target_address;
        });
    const std::optional<int> source_selector =
        reconciliation.source_item < logical_items.size()
            ? std::optional<int>{
                  encoded_register(
                      logical_items.at(reconciliation.source_item).opcode)}
            : std::nullopt;
    const auto selector_target = std::find_if(
        options.required_selector_targets.begin(),
        options.required_selector_targets.end(),
        [&](const NaturalTargetRequiredSelectorTarget& required) {
          if (required.target_item != reconciliation.target_item ||
              !source_selector.has_value()) {
            return false;
          }
          try {
            return register_index(register_from_text(required.register_name)) ==
                   *source_selector;
          } catch (const std::exception&) {
            return false;
          }
        });
    const auto typed = logical_flow->indirect_flow_targets.find(
        reconciliation.source_item);
    if (reconciliation.source_item >= logical_items.size() ||
        reconciliation.target_item >= logical_items.size() ||
        logical_items.at(reconciliation.source_item).kind != MachineItemKind::Op ||
        !is_indirect_flow(logical_items.at(reconciliation.source_item).opcode) ||
        logical_items.at(reconciliation.target_item).kind != MachineItemKind::Op ||
        reconciliation.final_target_address < 0 ||
        reconciliation.final_target_address >
            official_program_last_address(options.address_space_model) ||
        !deferred_selector_sources.insert(reconciliation.source_item).second ||
        (absolute == options.required_absolute_targets.end() &&
         selector_target == options.required_selector_targets.end()) ||
        typed == logical_flow->indirect_flow_targets.end() ||
        typed->second.size() != 1U ||
        typed->second.front().item_index != reconciliation.target_item) {
      add_reason(result.plan,
                 "deferred selector reconciliation contract is incomplete or invalid");
      return result;
    }
  }
  if (flows.empty() && bounded_target_origins.empty() &&
      options.required_absolute_targets.empty() &&
      options.required_selector_targets.empty() &&
      options.released_flow_selector_registers.empty()) {
    add_reason(result.plan, "artifact contains no direct flow to shorten");
    return result;
  }

  std::map<std::size_t, int> required_selector_by_flow;
  std::map<std::size_t, int> required_selector_by_target;
  for (const NaturalTargetRequiredFlowSelector& required :
       options.required_flow_selectors) {
    int selector = -1;
    try {
      selector = register_index(register_from_text(required.register_name));
    } catch (const std::exception&) {
      add_reason(result.plan, "required flow selector has an invalid register");
      return result;
    }
    const auto flow_site = std::find_if(
        flows.begin(), flows.end(), [&](const DirectFlowSite& flow) {
          return flow.command == required.command_item;
        });
    if (selector < 7 || selector > 0x0e || flow_site == flows.end()) {
      add_reason(result.plan,
                 "required flow selector does not name a shortenable direct flow");
      return result;
    }
    const auto [flow_binding, flow_inserted] =
        required_selector_by_flow.emplace(required.command_item, selector);
    const auto [target_binding, target_inserted] =
        required_selector_by_target.emplace(flow_site->target, selector);
    if ((!flow_inserted && flow_binding->second != selector) ||
        (!target_inserted && target_binding->second != selector)) {
      add_reason(result.plan, "required flow selector bindings conflict");
      return result;
    }
  }

  std::map<std::size_t, std::size_t> original_origin_by_item;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index)
    original_origin_by_item.emplace(item_index, item_index);
  const std::optional<TraceGraph> original_trace = build_trace_graph(
      logical_items, *logical_flow, original_origin_by_item, options.address_space_model,
      options.maximum_execution_states);
  const std::optional<std::vector<ExternalIdentity>> original_external =
      external_identities(*logical_flow, original_origin_by_item);
  if (!original_trace.has_value() || !original_external.has_value()) {
    add_reason(result.plan, "input identity trace or external-entry ledger is incomplete");
    return result;
  }
  ConvertedFlowEffectProofContext flow_effect_proof_context =
      build_converted_flow_effect_proof_context(logical_items, *logical_flow,
                                                *original_trace, options.flow_proof_cache
                                                    ? options.flow_proof_cache : detail::active_flow_proof_cache,
                                                options.memoize_flow_effects);
  if (options.eager_symbolic_flow_analysis)
    ensure_symbolic_flow_entries(*flow_effect_proof_context.original_source, flow_effect_proof_context);

  std::vector<SelectorCandidate> selectors = selector_candidates(
      logical_items, preloads, *logical_flow, options);

  std::set<int> released_registers;
  bool unique_preloads = false;
  const auto preload_by_register = preload_index(preloads, unique_preloads);
  for (const int reg : options.released_flow_selector_registers) {
    if (reg < 7 || reg > 14 || !unique_preloads ||
        !released_registers.insert(reg).second ||
        register_is_written(logical_items, *logical_flow, reg) ||
        std::any_of(required_selector_by_flow.begin(), required_selector_by_flow.end(),
                    [&](const auto& binding) { return binding.second == reg; })) {
      add_reason(result.plan, "selector release requires unique, unwritten stable families");
      return result;
    }
    const auto preload = preload_by_register.find(register_name(reg));
    if (preload == preload_by_register.end() ||
        !is_literal_runtime_preload(preloads.at(preload->second))) {
      add_reason(result.plan, "selector release requires a delivered literal preload");
      return result;
    }
    const auto uses = indirect_flow_uses(logical_items, reg);
    std::optional<std::size_t> target;
    for (const std::size_t use : uses) {
      const auto found = logical_flow->indirect_flow_targets.find(use);
      if (logical_items.at(use).raw || is_proved_dynamic_selector_consumer(logical_items.at(use)) ||
          found == logical_flow->indirect_flow_targets.end() || found->second.size() != 1U ||
          (target && *target != found->second.front().item_index) ||
          !preload_value_targets(register_name(reg), preloads.at(preload->second).value,
                                 found->second.front().address, options.address_space_model)) {
        add_reason(result.plan, "selector release has an incomplete or stale target family");
        return result;
      }
      target = found->second.front().item_index;
    }
    if (!target) {
      add_reason(result.plan, "selector release has no flow consumers");
      return result;
    }
  }
  selectors.erase(std::remove_if(selectors.begin(), selectors.end(), [&](const auto& selector) {
                    return released_registers.contains(selector.register_index);
                  }), selectors.end());

  std::vector<NaturalTargetAnchorCandidate> required_target_anchors;
  std::map<int, std::size_t> required_target_by_selector;
  std::set<std::size_t> required_target_identities;
  for (const NaturalTargetRequiredSelectorTarget& required :
       options.required_selector_targets) {
    int selector_index = -1;
    try {
      selector_index = register_index(register_from_text(required.register_name));
    } catch (const std::exception&) {
      add_reason(result.plan, "required selector target has an invalid register");
      return result;
    }
    if (selector_index < 7 || selector_index > 0x0e ||
        required.target_item >= logical_items.size() ||
        logical_items.at(required.target_item).kind != MachineItemKind::Op ||
        !required_target_identities.insert(required.target_item).second ||
        !required_target_by_selector
             .emplace(selector_index, required.target_item)
             .second) {
      add_reason(result.plan,
                 "required selector targets are invalid, duplicated, or conflicting");
      return result;
    }
    auto selector = std::find_if(
        selectors.begin(), selectors.end(), [&](const SelectorCandidate& candidate) {
          return candidate.register_index == selector_index &&
                 selector_is_flexible(candidate) &&
                 selector_existing_uses_match_target(
                     candidate, required.target_item, logical_items, *logical_flow);
        });
    if (selector == selectors.end()) {
      selector = std::find_if(
          selectors.begin(), selectors.end(), [&](const SelectorCandidate& candidate) {
            return candidate.register_index == selector_index &&
                   candidate.fixed_target > 0 &&
                   selector_existing_uses_match_target(
                       candidate, required.target_item, logical_items,
                       *logical_flow);
          });
    }
    if (selector == selectors.end()) {
      add_reason(result.plan,
                 "required selector target has no stable selector candidate");
      return result;
    }
    required_target_anchors.push_back(NaturalTargetAnchorCandidate{
        .selector = *selector,
        .target_origin = required.target_item,
        .flow_sites = 0,
    });
  }

  // Existing stable indirect flows are hard layout constraints even when the
  // current transaction does not convert another direct flow through their
  // selector. Previously those targets were checked only after placement,
  // causing the search to enumerate layouts that necessarily failed preload
  // rebinding. Carry them as zero-flow anchors in every trial instead.
  std::vector<NaturalTargetAnchorCandidate> preservation_anchors;
  std::set<int> preserved_registers;
  std::set<int> flexible_registers;
  for (const SelectorCandidate& selector : selectors) {
    if (selector_is_flexible(selector))
      flexible_registers.insert(selector.register_index);
  }
  for (const SelectorCandidate& selector : selectors) {
    if (selector_is_flexible(selector) || selector.fixed_target < 0 ||
        flexible_registers.contains(selector.register_index) ||
        prove_fractional_nonflow_projection(logical_items,
                                            selector.register_index)
            .proved ||
        preserved_registers.contains(selector.register_index)) {
      continue;
    }
    const std::vector<std::size_t> uses =
        indirect_flow_uses(logical_items, selector.register_index);
    if (uses.empty())
      continue;
    std::optional<std::size_t> target_origin;
    bool exact_target = true;
    for (const std::size_t use : uses) {
      if (is_late_bound_selector_consumer(logical_items.at(use)))
        continue;
      const std::optional<std::size_t> target =
          target_origin_for_flow_use(*logical_flow, use);
      if (!target.has_value() ||
          (target_origin.has_value() && *target_origin != *target)) {
        exact_target = false;
        break;
      }
      target_origin = target;
    }
    if (!exact_target || !target_origin.has_value() ||
        index.item_addresses.at(*target_origin) != selector.fixed_target) {
      continue;
    }
    preservation_anchors.push_back(NaturalTargetAnchorCandidate{
        .selector = selector,
        .target_origin = *target_origin,
        .flow_sites = 0,
    });
    preserved_registers.insert(selector.register_index);
  }

  std::set<std::size_t> flow_targets;
  std::map<std::size_t, int> flow_sites_by_target;
  for (const DirectFlowSite& flow_site : flows)
    ++flow_sites_by_target[flow_site.target];
  for (const auto& [target, count] : flow_sites_by_target) {
    (void)count;
    flow_targets.insert(target);
  }

  std::map<int, std::vector<NaturalTargetAnchorCandidate>> options_by_selector;
  for (const SelectorCandidate& selector : selectors) {
    if (selector.rebindable_late_bound_decimal_charge !=
        options.late_bound_runtime_selector_phase) {
      continue;
    }
    if (!selector_is_flexible(selector) && selector.fixed_target <= 0)
      continue;
    for (const std::size_t target : flow_targets) {
      const auto required_target =
          required_target_by_selector.find(selector.register_index);
      if (required_target != required_target_by_selector.end() &&
          required_target->second != target) {
        continue;
      }
      const auto required = required_selector_by_target.find(target);
      if (required != required_selector_by_target.end() &&
          required->second != selector.register_index) {
        continue;
      }
      if (!selector_existing_uses_match_target(selector, target, logical_items, *logical_flow))
        continue;
      const std::optional<int> displaced_flow_uses =
          displaced_selector_uses_for_target(selector, target, logical_items,
                                             *logical_flow);
      if (!displaced_flow_uses.has_value())
        continue;
      if (*displaced_flow_uses > 0 &&
          (options.allow_size_neutral_flow_rebind
               ? flow_sites_by_target.at(target) < *displaced_flow_uses
               : flow_sites_by_target.at(target) <= *displaced_flow_uses)) {
        continue;
      }
      std::optional<std::string> runtime_target_label;
      if (selector.rebindable_late_bound_decimal_charge) {
        for (const DirectFlowSite& flow_site : flows) {
          if (flow_site.target != target ||
              flow_site.operand >= logical_items.size()) {
            continue;
          }
          const MachineItem& operand = logical_items.at(flow_site.operand);
          if (operand.kind != MachineItemKind::Address)
            continue;
          if (const auto* label = std::get_if<std::string>(&operand.target)) {
            runtime_target_label = *label;
            break;
          }
        }
        if (!runtime_target_label.has_value())
          continue;
      }
      options_by_selector[selector.register_index].push_back(
          NaturalTargetAnchorCandidate{
              .selector = selector,
              .target_origin = target,
              .flow_sites = flow_sites_by_target.at(target),
              .displaced_flow_uses = *displaced_flow_uses,
              .runtime_target_label = std::move(runtime_target_label),
          });
    }
  }

  std::vector<std::vector<NaturalTargetAnchorCandidate>> selector_groups;
  for (auto& [register_index, group] : options_by_selector) {
    (void)register_index;
    std::sort(group.begin(), group.end(), [](const auto& left, const auto& right) {
      const int left_savings =
          left.flow_sites - left.displaced_flow_uses;
      const int right_savings =
          right.flow_sites - right.displaced_flow_uses;
      if (left_savings != right_savings)
        return left_savings > right_savings;
      return std::tie(left.selector.fixed_target, left.target_origin) <
             std::tie(right.selector.fixed_target, right.target_origin);
    });
    selector_groups.push_back(std::move(group));
  }

  const auto score = [](const std::vector<NaturalTargetAnchorCandidate>& anchors) {
    int total = 0;
    for (const NaturalTargetAnchorCandidate& anchor : anchors)
      total += anchor.flow_sites - anchor.displaced_flow_uses -
               (anchor.via_trampoline ? 2 : 0) -
               (anchor.split_prefix_cells > 0 ? 2 : 0);
    return total;
  };
  struct CombinationChoice {
    std::optional<NaturalTargetAnchorCandidate> anchor;
    int score = 0;
  };
  std::vector<std::vector<CombinationChoice>> choices_by_selector;
  choices_by_selector.reserve(selector_groups.size());
  for (const std::vector<NaturalTargetAnchorCandidate>& group : selector_groups) {
    std::vector<CombinationChoice> choices;
    choices.reserve(group.size() + 1U);
    for (const NaturalTargetAnchorCandidate& anchor : group) {
      choices.push_back(CombinationChoice{
          .anchor = anchor,
          .score = score(std::vector<NaturalTargetAnchorCandidate>{anchor}),
      });
    }
    choices.push_back(CombinationChoice{});
    std::stable_sort(choices.begin(), choices.end(), [](const CombinationChoice& left,
                                                        const CombinationChoice& right) {
      if (left.score != right.score)
        return left.score > right.score;
      if (left.anchor.has_value() != right.anchor.has_value())
        return left.anchor.has_value();
      if (!left.anchor.has_value())
        return false;
      return std::tie(left.anchor->selector.fixed_target,
                      left.anchor->target_origin) <
             std::tie(right.anchor->selector.fixed_target,
                      right.anchor->target_origin);
    });
    choices_by_selector.push_back(std::move(choices));
  }

  struct CombinationSearchState {
    int score = 0;
    std::vector<std::size_t> choices;
  };
  const auto lower_priority = [](const CombinationSearchState& left,
                                 const CombinationSearchState& right) {
    if (left.score != right.score)
      return left.score < right.score;
    return left.choices > right.choices;
  };
  std::priority_queue<CombinationSearchState,
                      std::vector<CombinationSearchState>,
                      decltype(lower_priority)>
      pending(lower_priority);
  CombinationSearchState initial;
  initial.choices.resize(choices_by_selector.size(), 0U);
  for (std::size_t group = 0; group < choices_by_selector.size(); ++group)
    initial.score += choices_by_selector.at(group).front().score;
  pending.push(initial);
  std::set<std::vector<std::size_t>> visited;
  visited.insert(initial.choices);

  std::vector<std::vector<NaturalTargetAnchorCandidate>> combinations;
  std::set<std::vector<std::size_t>> emitted_choice_states;
  const auto append_combination = [&](const CombinationSearchState& state) {
    std::vector<NaturalTargetAnchorCandidate> anchors;
    std::set<std::size_t> used_targets;
    for (std::size_t group = 0; group < state.choices.size(); ++group) {
      const CombinationChoice& choice =
          choices_by_selector.at(group).at(state.choices.at(group));
      if (!choice.anchor.has_value())
        continue;
      if (!used_targets.insert(choice.anchor->target_origin).second)
        return false;
      anchors.push_back(*choice.anchor);
    }
    if (options.maximum_anchors > 0U && anchors.size() > options.maximum_anchors)
      return false;
    if (anchors.empty() || !emitted_choice_states.insert(state.choices).second)
      return false;
    combinations.push_back(std::move(anchors));
    return true;
  };

  const std::size_t maximum_combinations =
      options.maximum_anchor_combinations > 0U
          ? options.maximum_anchor_combinations
          : options.maximum_subset_states;
  const std::size_t maximum_expanded_states =
      maximum_combinations > std::numeric_limits<std::size_t>::max() / 32U
          ? std::numeric_limits<std::size_t>::max()
          : maximum_combinations * 32U;

  std::size_t expanded_states = 0;
  std::size_t searched_combinations = 0;
  while (!options.require_size_neutral_absolute_layout && !pending.empty() &&
         searched_combinations < maximum_combinations &&
         expanded_states < maximum_expanded_states) {
    CombinationSearchState state = pending.top();
    pending.pop();
    ++expanded_states;
    if (append_combination(state))
      ++searched_combinations;

    for (std::size_t group = 0; group < state.choices.size(); ++group) {
      const std::size_t current = state.choices.at(group);
      if (current + 1U >= choices_by_selector.at(group).size())
        continue;
      CombinationSearchState next = state;
      next.score -= choices_by_selector.at(group).at(current).score;
      ++next.choices.at(group);
      next.score += choices_by_selector.at(group).at(next.choices.at(group)).score;
      if (visited.insert(next.choices).second)
        pending.push(std::move(next));
    }
  }
  const bool combination_search_capped =
      !options.require_size_neutral_absolute_layout && !pending.empty();
  if (combination_search_capped)
    add_reason(result.plan, "best-first multi-anchor search reached its proof-search cap");

  std::stable_sort(combinations.begin(), combinations.end(), [&](const auto& left,
                                                                  const auto& right) {
    const int left_score = score(left);
    const int right_score = score(right);
    if (left_score != right_score)
      return left_score > right_score;
    if (left.size() != right.size())
      return left.size() > right.size();
    for (std::size_t candidate_index = 0; candidate_index < left.size();
         ++candidate_index) {
      const auto left_key =
          std::tie(left.at(candidate_index).selector.register_index,
                   left.at(candidate_index).selector.fixed_target,
                   left.at(candidate_index).via_trampoline,
                   left.at(candidate_index).split_prefix_cells,
                   left.at(candidate_index).target_origin);
      const auto right_key =
          std::tie(right.at(candidate_index).selector.register_index,
                   right.at(candidate_index).selector.fixed_target,
                   right.at(candidate_index).via_trampoline,
                   right.at(candidate_index).split_prefix_cells,
                   right.at(candidate_index).target_origin);
      if (left_key != right_key)
        return left_key < right_key;
    }
    return false;
  });

  std::optional<CandidateArtifact> best;
  struct JumpFoldFrontierEntry {
    CandidateRank rank;
    std::vector<NaturalTargetAnchorCandidate> anchors;
  };
  std::vector<JumpFoldFrontierEntry> jump_fold_frontier;
  std::vector<std::string> jump_fold_rejections;
  std::size_t transparent_jump_attempts = 0;
  bool transparent_jump_search_capped = false;
  const auto with_preservation_anchors =
      [&](const std::vector<NaturalTargetAnchorCandidate>& trial)
      -> std::optional<std::vector<NaturalTargetAnchorCandidate>> {
    std::vector<NaturalTargetAnchorCandidate> complete = trial;
    for (const NaturalTargetAnchorCandidate& required : required_target_anchors) {
      const auto same_selector = std::find_if(
          complete.begin(), complete.end(), [&](const auto& anchor) {
            return anchor.selector.register_index ==
                   required.selector.register_index;
          });
      const auto same_target = std::find_if(
          complete.begin(), complete.end(), [&](const auto& anchor) {
            return anchor.target_origin == required.target_origin;
          });
      if ((same_selector != complete.end() &&
           same_selector->target_origin != required.target_origin) ||
          (same_target != complete.end() &&
           same_target->selector.register_index !=
               required.selector.register_index)) {
        return std::nullopt;
      }
      if (same_selector == complete.end())
        complete.push_back(required);
    }
    for (const NaturalTargetAnchorCandidate& preserved : preservation_anchors) {
      const auto selected = std::find_if(
          complete.begin(), complete.end(), [&](const auto& anchor) {
            return anchor.selector.register_index ==
                   preserved.selector.register_index;
          });
      if (selected != complete.end()) {
        if (selected->target_origin == preserved.target_origin)
          continue;
        if (selector_is_flexible(selected->selector))
          continue;
        return std::nullopt;
      }
      complete.push_back(preserved);
    }
    return complete;
  };
  const auto consider_trial = [&](const std::vector<NaturalTargetAnchorCandidate>& trial,
                                  bool charges_search_cap) {
    if (charges_search_cap &&
        transparent_jump_attempts >= options.maximum_subset_states) {
      transparent_jump_search_capped = true;
      return;
    }
    if (best.has_value() && score(trial) < best->plan.removed_cells)
      return;
    for (const auto& [target, selector] : required_selector_by_target) {
      const auto required = std::find_if(
          trial.begin(), trial.end(), [&](const NaturalTargetAnchorCandidate& anchor) {
            return anchor.target_origin == target &&
                   anchor.selector.register_index == selector;
          });
      if (required == trial.end())
        return;
    }
    if (charges_search_cap)
      ++transparent_jump_attempts;
    const std::optional<std::vector<NaturalTargetAnchorCandidate>> complete_trial =
        with_preservation_anchors(trial);
    if (!complete_trial.has_value())
      return;
    const auto candidate_proves_required_flows =
        [&](const std::optional<CandidateArtifact>& candidate) {
      const bool required_flows_proved =
          candidate.has_value() &&
          std::all_of(required_selector_by_flow.begin(),
                      required_selector_by_flow.end(),
                      [&](const auto& binding) {
                        return std::any_of(
                            candidate->plan.flows.begin(),
                            candidate->plan.flows.end(),
                            [&](const NaturalTargetFlowRewrite& flow) {
                              return flow.original_command_item == binding.first &&
                                     flow.selector_register ==
                                         register_name(binding.second);
                            });
                      });
      return required_flows_proved;
    };
    std::optional<CandidateArtifact> candidate = try_candidate(
        gap_layout_cache, logical_items, preloads, *logical_flow, options, *references, flows,
        selectors, *complete_trial, bounded_target_origins, *original_trace,
        flow_effect_proof_context, *original_external, false, std::nullopt,
        &result.plan.reasons);
    if (candidate_proves_required_flows(candidate)) {
      if (has_jump_fold_seed) {
        jump_fold_frontier.push_back(JumpFoldFrontierEntry{
            .rank = CandidateRank(candidate->plan),
            .anchors = *complete_trial,
        });
      }
      if (!best.has_value() || better_candidate(*candidate, *best)) {
        best = std::move(candidate);
      }
    }
  };
  for (const auto& anchors : combinations) {
    if (options.require_size_neutral_absolute_layout)
      break;
    if (best.has_value() && score(anchors) < best->plan.removed_cells)
      break;
    consider_trial(anchors, false);

    std::set<std::tuple<std::size_t, int>> split_variants;
    for (std::size_t lower = 0; lower < anchors.size(); ++lower) {
      const NaturalTargetAnchorCandidate& split_anchor = anchors.at(lower);
      if (selector_is_flexible(split_anchor.selector) || split_anchor.flow_sites < 2 ||
          split_anchor.selector.fixed_target < 0) {
        continue;
      }
      for (std::size_t upper = 0; upper < anchors.size(); ++upper) {
        if (lower == upper || selector_is_flexible(anchors.at(upper).selector) ||
            anchors.at(upper).selector.fixed_target <=
                split_anchor.selector.fixed_target + 2) {
          continue;
        }
        const int prefix = anchors.at(upper).selector.fixed_target -
                           split_anchor.selector.fixed_target - 2;
        if (!split_variants.emplace(lower, prefix).second)
          continue;
        std::vector<NaturalTargetAnchorCandidate> split_trial = anchors;
        split_trial.at(lower).split_prefix_cells = prefix;
        consider_trial(split_trial, true);
      }
    }

    std::vector<std::size_t> trampoline_eligible;
    for (std::size_t anchor_index = 0; anchor_index < anchors.size(); ++anchor_index) {
      const NaturalTargetAnchorCandidate& anchor = anchors.at(anchor_index);
      if (!selector_is_flexible(anchor.selector) && anchor.flow_sites >= 2 &&
          anchor.selector.fixed_target >= 0 &&
          anchor.selector.fixed_target + 1 <=
              official_program_last_address(options.address_space_model)) {
        trampoline_eligible.push_back(anchor_index);
      }
    }
    const std::size_t variant_count = std::size_t{1} << trampoline_eligible.size();
    for (std::size_t mask = 1; mask < variant_count; ++mask) {
      std::vector<NaturalTargetAnchorCandidate> trial = anchors;
      for (std::size_t bit = 0; bit < trampoline_eligible.size(); ++bit) {
        if ((mask & (std::size_t{1} << bit)) != 0U)
          trial.at(trampoline_eligible.at(bit)).via_trampoline = true;
      }
      consider_trial(trial, true);
      if (transparent_jump_search_capped)
        break;
    }
  }
  // A bounded-only layout never removes cells, so every proved natural-target
  // layout ranks ahead of it.  Keep this potentially exponential permutation
  // search as a true fallback instead of paying for a result that cannot win.
  if (!best.has_value() &&
      ((options.allow_size_neutral_bounded_layout &&
        !bounded_target_origins.empty()) ||
       (options.allow_size_neutral_absolute_layout &&
        !options.required_absolute_targets.empty()) ||
        (options.allow_size_neutral_selector_target_layout &&
         !options.required_selector_targets.empty()) ||
        !options.released_flow_selector_registers.empty())) {
    consider_trial({}, false);
  }
  // A transparent terminal `BP <target>` pair is independently profitable:
  // chaining the target component erases two cells even when no direct flow
  // can or should be converted through a selector. Historically this exact
  // proof was reachable only from a successful selector-layout candidate.
  // Run each jump as its own bounded transaction so unrelated jumps cannot
  // make a valid fold disappear through ordering or local selector choices.
  if (options.allow_standalone_fallthrough_jump_fold &&
      options.required_flow_selectors.empty() && has_jump_fold_seed) {
    const std::optional<std::vector<NaturalTargetAnchorCandidate>> complete_trial =
        with_preservation_anchors({});
    if (complete_trial.has_value()) {
      for (const std::size_t command : direct_jump_fold_seeds) {
        std::optional<CandidateArtifact> candidate = try_candidate(
            gap_layout_cache, logical_items, preloads, *logical_flow, options, *references, flows,
            selectors, *complete_trial, bounded_target_origins, *original_trace,
            flow_effect_proof_context, *original_external, true, command,
            &result.plan.reasons);
        if (candidate.has_value() &&
            candidate->plan.fallthrough_jump_folds > 0 &&
            (!best.has_value() || better_candidate(*candidate, *best))) {
          best = std::move(candidate);
        }
      }
      if (has_displaced_jump_fold_seed) {
        std::optional<CandidateArtifact> candidate = try_candidate(
            gap_layout_cache, logical_items, preloads, *logical_flow, options, *references, flows,
            selectors, *complete_trial, bounded_target_origins, *original_trace,
            flow_effect_proof_context, *original_external, true, std::nullopt,
            &result.plan.reasons);
        if (candidate.has_value() &&
            candidate->plan.fallthrough_jump_folds > 0 &&
            (!best.has_value() || better_candidate(*candidate, *best))) {
          best = std::move(candidate);
        }
      }
      // Preserve every historical trial. A conflicting stitch must not veto
      // a different stable indirect tail in the complete artifact.
      if (options.isolate_stable_tail_folds) {
        for (const auto& [command, targets] : logical_flow->indirect_flow_targets) {
          if (command >= logical_items.size() || targets.size() != 1U ||
              logical_items[command].kind != MachineItemKind::Op ||
              logical_items[command].opcode < 0x87 || logical_items[command].opcode > 0x8e)
            continue;
          auto candidate = try_candidate(
              gap_layout_cache, logical_items, preloads, *logical_flow, options, *references, flows,
              selectors, *complete_trial, bounded_target_origins, *original_trace,
              flow_effect_proof_context, *original_external, true, command, &result.plan.reasons);
          if (candidate && candidate->plan.fallthrough_jump_folds > 0 &&
              (!best || better_candidate(*candidate, *best))) {
            best = std::move(candidate);
          }
        }
      }
    }
  }
  if (best.has_value() && has_jump_fold_seed) {
    std::stable_sort(
        jump_fold_frontier.begin(), jump_fold_frontier.end(),
        [](const JumpFoldFrontierEntry& left,
           const JumpFoldFrontierEntry& right) {
          return better_rank(left.rank, right.rank);
        });
    // Base size alone is not a sufficient fold predictor: preserving a
    // two-cell jump can change fixed-address padding after the target is
    // chained. Keep a bounded but broad exact frontier inside the existing
    // optimistic two-cell gate so a locally tied layout is not discarded
    // before its post-fold geometry is proved.
    constexpr std::size_t kJumpFoldFrontierWidth = 32;
    if (jump_fold_frontier.size() > kJumpFoldFrontierWidth)
      jump_fold_frontier.erase(jump_fold_frontier.begin() + kJumpFoldFrontierWidth,
                               jump_fold_frontier.end());
    for (const JumpFoldFrontierEntry& frontier : jump_fold_frontier) {
      // A transparent БП fold removes at most its command and operand.  Do not
      // spend another exact layout proof on a base that cannot beat the
      // incumbent even under that optimistic bound.
      if (frontier.rank.removed_cells + 2 <=
          best->plan.removed_cells) {
        continue;
      }
      std::vector<std::optional<std::size_t>> fold_requests;
      fold_requests.reserve(direct_jump_fold_seeds.size() +
                            (has_displaced_jump_fold_seed ? 1U : 0U));
      for (const std::size_t command : direct_jump_fold_seeds)
        fold_requests.emplace_back(command);
      if (has_displaced_jump_fold_seed)
        fold_requests.emplace_back(std::nullopt);

      for (const std::optional<std::size_t> preserved_jump : fold_requests) {
        std::vector<std::string> attempt_rejections;
        std::optional<CandidateArtifact> candidate = try_candidate(
            gap_layout_cache, logical_items, preloads, *logical_flow, options, *references, flows,
            selectors, frontier.anchors, bounded_target_origins, *original_trace,
            flow_effect_proof_context, *original_external, true, preserved_jump,
            &attempt_rejections);
        const bool required_flows_proved =
            candidate.has_value() &&
            std::all_of(required_selector_by_flow.begin(),
                        required_selector_by_flow.end(),
                        [&](const auto& binding) {
                          if (!candidate->new_item_by_origin.contains(binding.first))
                            return true;
                          return std::any_of(
                              candidate->plan.flows.begin(),
                              candidate->plan.flows.end(),
                              [&](const NaturalTargetFlowRewrite& flow) {
                                return flow.original_command_item == binding.first &&
                                       flow.selector_register ==
                                           register_name(binding.second);
                              });
                        });
        if (required_flows_proved && better_candidate(*candidate, *best)) {
          best = std::move(candidate);
        } else if (jump_fold_rejections.size() < 12U) {
          std::string detail = "fallthrough jump candidate";
          if (preserved_jump.has_value())
            detail += " command=" + std::to_string(*preserved_jump);
          else
            detail += " displaced-indirect";
          if (!candidate.has_value()) {
            detail += attempt_rejections.empty()
                          ? ": rejected without a diagnostic"
                          : ": " + attempt_rejections.back();
          } else if (!required_flows_proved) {
            detail += ": required selector-flow composition was not preserved";
          } else {
            detail += ": proved but did not beat the incumbent (removed=" +
                      std::to_string(candidate->plan.removed_cells) +
                      ", incumbent=" +
                      std::to_string(best->plan.removed_cells) + ")";
          }
          jump_fold_rejections.push_back(std::move(detail));
        }
      }
    }
  }
  if (best.has_value() && best->plan.fallthrough_jump_folds == 0 &&
      !jump_fold_rejections.empty()) {
    result.plan.reasons.insert(result.plan.reasons.begin(),
                               jump_fold_rejections.begin(),
                               jump_fold_rejections.end());
  }
  const bool has_late_runtime_selector = std::any_of(
      selectors.begin(), selectors.end(), [](const SelectorCandidate& selector) {
        return selector.rebindable_late_bound_decimal_charge;
      });
  const bool standard_composition =
      options.required_flow_selectors.empty() &&
      options.released_flow_selector_registers.empty() &&
      options.required_selector_targets.empty() &&
      options.required_absolute_targets.empty() &&
      options.deferred_selector_reconciliations.empty() &&
      !options.allow_size_neutral_flow_rebind &&
      !options.allow_size_neutral_selector_target_layout &&
      !options.allow_size_neutral_absolute_layout &&
      options.maximum_transactional_growth_cells == 0;
  if (options.enable_late_bound_runtime_selector_composition &&
      !options.late_bound_runtime_selector_phase &&
      has_late_runtime_selector && standard_composition) {
    NaturalTargetComponentLayoutOptions runtime_options = options;
    runtime_options.enable_late_bound_runtime_selector_composition = false;
    runtime_options.late_bound_runtime_selector_phase = true;
    runtime_options.required_bounded_target_labels.clear();
    runtime_options.allow_size_neutral_bounded_layout = false;
    runtime_options.maximum_anchors = 1;
    runtime_options.maximum_subset_states =
        std::min<std::size_t>(runtime_options.maximum_subset_states, 64U);

    std::vector<MachineItem> runtime_items =
        best.has_value() ? best->items : logical_items;
    LateBoundDecimalSelectorOptions runtime_bind_options;
    runtime_bind_options.minimum_target_address = 0;
    runtime_bind_options.maximum_target_address = 99;
    LateBoundDecimalSelectorResult runtime_bound =
        rebind_late_bound_decimal_selectors(runtime_items,
                                            runtime_bind_options);
    if (!runtime_bound.diagnostics.empty() || runtime_bound.applied == 0)
      runtime_items.clear();
    else
      runtime_items = std::move(runtime_bound.items);
    const std::vector<PreloadReport>& runtime_preloads =
        best.has_value() ? best->preloads : preloads;
    const AuthoritativePostLayoutControlFlow& runtime_flow =
        best.has_value() ? best->plan.final_control_flow : *logical_flow;
    NaturalTargetComponentLayoutResult runtime;
    if (!runtime_items.empty()) {
      runtime = optimize_natural_target_component_layout(
          runtime_items, runtime_preloads, runtime_flow, runtime_options);
    }
    if (runtime.plan.proved && runtime.removed_cells > 0) {
      if (best.has_value()) {
        NaturalTargetComponentLayoutPlan base_plan = best->plan;
        runtime.plan.input_cells = base_plan.input_cells;
        runtime.plan.removed_cells += base_plan.removed_cells;
        runtime.plan.moved_segments += base_plan.moved_segments;
        runtime.plan.rebound_indirect_flows +=
            base_plan.rebound_indirect_flows;
        runtime.plan.transparent_trampolines +=
            base_plan.transparent_trampolines;
        runtime.plan.transparent_split_bridges +=
            base_plan.transparent_split_bridges;
        runtime.plan.reused_split_bridge_commands +=
            base_plan.reused_split_bridge_commands;
        runtime.plan.fallthrough_jump_folds +=
            base_plan.fallthrough_jump_folds;
        runtime.plan.x2_reconvergence_flows +=
            base_plan.x2_reconvergence_flows;
        runtime.plan.terminal_shared_return_folds +=
            base_plan.terminal_shared_return_folds;
        runtime.plan.flows.insert(runtime.plan.flows.begin(),
                                  base_plan.flows.begin(),
                                  base_plan.flows.end());
        runtime.plan.preloads.insert(runtime.plan.preloads.begin(),
                                     base_plan.preloads.begin(),
                                     base_plan.preloads.end());
        runtime.plan.reasons.insert(runtime.plan.reasons.end(),
                                    base_plan.reasons.begin(),
                                    base_plan.reasons.end());
        runtime.applied += static_cast<int>(base_plan.flows.size());
      } else {
        runtime.plan.input_cells = index.cells;
      }
      runtime.plan.output_cells = index_artifact(runtime.items).cells;
      runtime.removed_cells = runtime.plan.removed_cells;
      return runtime;
    }
  }
  if (transparent_jump_search_capped)
    add_reason(result.plan, "transparent-jump proof search reached its cap");
  if (!best.has_value()) {
    add_reason(result.plan,
               "no stable selector and fallthrough-closed component layout passed every proof");
    return result;
  }
  std::vector<std::string> search_reasons = std::move(result.plan.reasons);
  result.items = std::move(best->items);
  result.preloads = std::move(best->preloads);
  result.plan = std::move(best->plan);
  for (std::string& reason : search_reasons) {
    if (result.plan.reasons.size() >= options.maximum_rejection_reasons)
      break;
    add_reason(result.plan, std::move(reason));
  }
  result.applied =
      (!options.released_flow_selector_registers.empty() ||
       result.plan.size_neutral_bounded_layout ||
       result.plan.size_neutral_absolute_layout ||
       result.plan.transactional_selector_target_layout)
                       ? std::max(1, result.plan.moved_segments)
                       : std::max(static_cast<int>(result.plan.flows.size()),
                                  result.plan.fallthrough_jump_folds);
  result.removed_cells = result.plan.removed_cells;
  return result;
}

NaturalTargetComponentLayoutResult optimize_natural_target_component_layout(
    const std::vector<MachineItem>& items,
    const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& control_flow,
    const NaturalTargetComponentLayoutOptions& options) {
  const auto compute = [&] {
    return compute_natural_target_component_layout(items, preloads, control_flow, options);
  };
  // Passing the active owner explicitly is equivalent to inheriting it.
  // Never publish into a different session or retain a cache in its own key.
  const auto cache = detail::active_flow_proof_cache;
  if (!cache || (options.flow_proof_cache && options.flow_proof_cache != cache) ||
      !options.memoize_layout_geometry ||
      !options.memoize_flow_effects || options.eager_symbolic_flow_analysis ||
      !control_flow.proved || items.size() > 512U || control_flow.execution_states.size() > 2048U ||
      cache->stats.capacity == 0U)
    return compute();

  std::optional<NaturalTargetComponentLayoutOptions> normalized;
  if (options.flow_proof_cache) {
    normalized.emplace(options);
    normalized->flow_proof_cache.reset();
  }
  const auto& key_options = normalized ? *normalized : options;
  using Layout = NaturalTargetFlowProofCache::Layout;
  std::size_t signature = control_flow.execution_states.size();
  for (const auto& item : items)
    signature = signature * 16777619U + static_cast<std::size_t>(item.opcode);
  const auto matches = [&](const std::shared_ptr<const Layout>& entry) {
    return entry->signature == signature && entry->options == key_options &&
        same_layout_search_preloads(entry->input.preloads, preloads) &&
        same_layout_search_items(entry->input.items, items) && entry->flow == control_flow;
  };
  std::shared_ptr<const Layout> hit;
  {
    const std::lock_guard lock(cache->mutex);
    auto& layouts = cache->layouts;
    const auto found = std::find_if(layouts.rbegin(), layouts.rend(), matches);
    if (found != layouts.rend()) {
      hit = *found;
      std::rotate(found.base() - 1, found.base(), layouts.end());
      ++cache->stats.layout_hits;
    }
  }
  if (hit) return hit->result;

  // A search may start nested work; never hold a cache lock or wait for
  // another search during computation. Only completed outcomes can escape.
  auto result = compute();
  if (result.plan.final_control_flow.execution_states.size() <= 2048U) {
    auto entry = std::make_shared<const Layout>(Layout{
        signature, {items, preloads, {}}, control_flow, key_options, result});
    std::shared_ptr<const Layout> retired;
    const std::lock_guard lock(cache->mutex);
    auto& layouts = cache->layouts;
    if (std::none_of(layouts.rbegin(), layouts.rend(), matches)) {
      if (layouts.size() >= cache->stats.capacity) {
        retired = std::move(layouts.front());
        layouts.pop_front();
      }
      layouts.push_back(std::move(entry));
    }
  }
  return result;
}

std::vector<SelectorVacancySeed> prepare_selector_vacancy_layout_seeds(
    const std::vector<MachineItem>& items, const std::vector<PreloadReport>& preloads,
    const AuthoritativePostLayoutControlFlow& flow,
    const PostLayoutControlFlowOptions& control, bool allow_rf,
    const std::set<std::string>& reserved) {
  if (!flow.proved || flow.address_space_model != control.address_space_model ||
      has_executable_address_words(items) ||
      std::any_of(items.begin(), items.end(), [](const auto& item) { return item.raw; }))
    return {};
  bool unique = false;
  const auto owners = preload_index(preloads, unique);
  if (!unique) return {};

  constexpr std::string_view names = "0123456789abcdef";
  struct Footprint {
    std::vector<std::size_t> direct;
    std::vector<std::size_t> selectors;
    bool indirectly_addressed = false;
    bool written = false;
  };
  std::array<Footprint, 16> uses;
  std::set<std::size_t> operands;
  for (const auto& state : flow.execution_states)
    if (state.operand_item_index) operands.insert(*state.operand_item_index);
  for (std::size_t index = 0; index < items.size(); ++index) {
    const auto& item = items[index];
    if (item.kind != MachineItemKind::Op) continue;
    const auto r = static_cast<std::size_t>(item.opcode & 15);
    const int family = item.opcode & 0xf0;
    if (family == 0x40 || family == 0x60) {
      uses[r].direct.push_back(index);
      uses[r].written |= family == 0x40;
    } else if (is_indirect_flow(item.opcode) || is_indirect_memory(item.opcode)) {
      uses[r].selectors.push_back(index);
      if (is_indirect_memory(item.opcode)) {
        const auto targets = flow.indirect_memory_targets.find(index);
        if (targets == flow.indirect_memory_targets.end() || targets->second.empty())
          return {};
        for (const int target : targets->second) {
          if (target < 0 || target >= static_cast<int>(uses.size())) return {};
          uses[static_cast<std::size_t>(target)].indirectly_addressed = true;
        }
      }
    }
  }
  const auto name = [&](std::size_t r) { return std::string(1, names[r]); };
  const auto unused = [&](std::size_t r) {
    const auto key = name(r);
    const auto& use = uses[r];
    return use.direct.empty() && use.selectors.empty() && !use.indirectly_addressed &&
        !owners.contains(key) && !reserved.contains(key);
  };
  std::vector<SelectorVacancySeed> seeds;
  for (std::size_t r = 7; r < 15; ++r) {
    if (!unused(r)) continue;
    // All unused stable homes have the same transfer and writeback class.
    // Keep one representative, independently of the options with RF.
    seeds.push_back({.items = items, .preloads = preloads, .vacant = name(r)});
    break;
  }
  if (!allow_rf || control.address_space_model != AddressSpaceModel::Mk61SMiniExpanded ||
      !unused(15))
    return seeds;

  for (std::size_t r = 7; r < 15; ++r) {
    const auto key = name(r);
    const auto& use = uses[r];
    const auto owner = owners.find(key);
    if (use.direct.empty() || use.indirectly_addressed || reserved.contains(key) ||
        std::any_of(use.direct.begin(), use.direct.end(), [&](const auto index) {
          return operands.contains(index) || items[index].manual_interaction ||
              items[index].borrowed_entry_phase_selector;
        }))
      continue;
    const bool split = !use.selectors.empty();
    const bool temporary = owner == owners.end();
    if (temporary) {
      if (split || !use.written ||
          !temporary_selector_entry_is_dead(items, control, flow, static_cast<int>(r)))
        continue;
    } else if (!is_literal_runtime_preload(preloads[owner->second])) {
      continue;
    } else if (split) {
      const auto& preload = preloads[owner->second];
      // A stable selector can still rewrite its word. Copying data out of
      // such a register is legal only for an exact stored-word fixed point.
      if (use.written ||
          std::any_of(use.selectors.begin(), use.selectors.end(), [&](const auto index) {
            const auto& item = items[index];
            return !is_indirect_flow(item.opcode) ||
                !flow.indirect_flow_targets.contains(index) ||
                item.borrowed_entry_phase_selector ||
                is_proved_dynamic_selector_consumer(item);
          }))
        continue;
      try {
        const auto decoded = evaluate_indirect_address(
            key, preload.value, IndirectOperationKind::Flow, control.address_space_model);
        if (!decoded || !indirect_writeback_preserves_literal_word(*decoded, preload.value))
          continue;
      } catch (const std::exception&) {
        continue;
      }
    } else if (preloads[owner->second].retunable_natural_fractional_prefix) {
      continue;
    }

    SelectorVacancySeed seed{.items = items, .preloads = preloads,
        .vacant = split ? std::nullopt : std::optional{key},
        .data_moved_to_rf = key, .split_data_and_selector = split,
        .moved_temporary = temporary};
    for (const auto index : use.direct) {
      auto& item = seed.items[index];
      item.opcode = (item.opcode & 0xf0) | 15;
      item.mnemonic = opcode_by_code(item.opcode).name;
    }
    if (build_post_layout_control_flow(seed.items, control) != flow) continue;
    if (split) {
      auto copy = preloads[owner->second];
      copy.register_name = "f";
      copy.retunable_natural_fractional_prefix.reset();
      seed.preloads.insert(seed.preloads.begin(), std::move(copy));
    } else if (!temporary) {
      seed.preloads[owner->second].register_name = "f";
    }
    seeds.push_back(std::move(seed));
  }
  return seeds;
}

NaturalTargetComponentLayoutResult close_selector_vacancy_layout(
    const SelectorVacancySeed& seed, const AuthoritativePostLayoutControlFlow& flow,
    NaturalTargetComponentLayoutOptions options) {
  if (!flow.proved || (!seed.vacant && !seed.split_data_and_selector)) return {};

  // The new setup word is not allowed to change a live startup stack value.
  const auto entries = resolve_post_layout_external_entry_contexts(flow);
  if (!entries) return {};
  std::vector<std::size_t> main;
  for (std::size_t i = 0; i < entries->main.size(); ++i)
    if (entries->main[i]) main.push_back(i);
  if (main.empty() || !prove_post_layout_stack_state_equality(
          seed.items, flow, main, {{false, false, false, false}, false, false},
          {.transport_closed_entry_through_control = true,
           .use_indirect_store_entry_facts = true}))
    return {};

  const auto normalized = normalize_natural_target_overflow_formals(
      seed.items, options.address_space_model);
  if (!normalized) return {};
  const auto references = collect_direct_references(
      *normalized, index_artifact(*normalized), options.address_space_model);
  if (!references) return {};
  // These constraints were formerly consulted only when rebinding the
  // finished layout. Feed the same mandatory identities into placement.
  for (const auto& reference : *references) {
    if (!reference.preserved_formal_opcode) continue;
    const NaturalTargetRequiredAbsoluteTarget pin{
        .target_item = reference.target,
        .target_address = formal_address_info(
            *reference.preserved_formal_opcode, options.address_space_model).actual};
    if (std::find(options.required_absolute_targets.begin(),
                  options.required_absolute_targets.end(), pin) ==
        options.required_absolute_targets.end())
      options.required_absolute_targets.push_back(pin);
  }
  auto words = seed.preloads;
  if (seed.vacant) {
    // This is only a seed for an address-only family, never published. The
    // solver rebuilds and decodes the actual word in the final geometry.
    words.insert(words.begin(), PreloadReport{.register_name = *seed.vacant, .value = "1"});
  }
  options.reallocate_released_address_only_selectors = true;
  auto result = optimize_natural_target_component_layout(seed.items, words, flow, options);
  if (!result.plan.proved || result.applied <= 0) return {};
  if (seed.vacant && std::none_of(result.plan.flows.begin(), result.plan.flows.end(),
          [&](const auto& rewrite) { return rewrite.selector_register == *seed.vacant; }))
    return {};
  return result;
}

} // namespace mkpro::core
