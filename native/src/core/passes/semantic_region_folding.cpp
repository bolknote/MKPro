#include "mkpro/core/stable_register_value_flow.hpp"
#include "mkpro/core/detail/cell_provenance.hpp"
#include "mkpro/core/joint_constraint_origins.hpp"
#include "mkpro/core/passes/semantic_region_folding.hpp"
#include "mkpro/core/closed_numeric_layout.hpp"

#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/natural_target_component_layout.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <unordered_map>
#include <queue>
#include <functional>
#include <numeric>
#include <set>
#include <tuple>
#include <utility>

namespace mkpro::core::passes {
namespace {

struct Component {
  std::size_t begin = 0;
  std::size_t end = 0;
  int cells = 0;
};

struct GaplessPackingInput {
  struct Slot {
    int width;
    std::optional<int> start;
    std::pair<int, int> bounds;

    bool operator==(const Slot&) const = default;
  };
  std::vector<Slot> slots;
  std::size_t maximum_work;

  bool operator==(const GaplessPackingInput&) const = default;
};

struct GaplessPacking {
  std::vector<std::size_t> order;
  std::size_t work = 0;
  bool placed = false;
};

// A relaxation: each gap may borrow any subset of the unpinned widths,
// even widths also used in another gap. Only reject when even that is
// impossible, or the sum of the independent minimum pad costs is too high.
bool anchored_gaps_can_fit(const std::vector<Component>& parts,
    const std::vector<std::optional<int>>& starts,
    const std::vector<std::pair<int, int>>& bounds, int padding_limit) {
  std::array<std::size_t, 24> anchors{};
  std::size_t anchor_count = 0;
  int free_cells = 0;
  for (std::size_t part = 0; part < parts.size(); ++part) {
    if (starts[part] &&
        (*starts[part] < bounds[part].first || *starts[part] > bounds[part].second))
      return false;
    if (starts[part] && parts[part].cells != 0)
      anchors[anchor_count++] = part;
    else
      free_cells += parts[part].cells;
  }
  if (anchor_count < 2U) return true;
  std::sort(anchors.begin(), anchors.begin() + static_cast<std::ptrdiff_t>(anchor_count),
      [&](auto a, auto b) { return *starts[a] < *starts[b]; });
  // Exact subset sums for gaps up to 63 cells. Larger gaps still get
  // total-width and overlap checks. No heuristic result rejects a layout.
  std::uint64_t widths = 1U;
  for (std::size_t part = 0; part < parts.size(); ++part)
    if (!starts[part] && parts[part].cells < 64)
      widths |= widths << parts[part].cells;
  std::int64_t end = 0, padding_needed = 0;
  for (std::size_t index = 0; index < anchor_count; ++index) {
    const auto part = anchors[index];
    const std::int64_t start = *starts[part], gap = start - end;
    if (gap < 0) return false;
    if (gap < 64) {
      const auto allowed = gap == 63 ? widths
          : widths & ((std::uint64_t{1} << (gap + 1)) - 1U);
      padding_needed += gap - (static_cast<std::int64_t>(std::bit_width(allowed)) - 1);
    } else {
      padding_needed += std::max<std::int64_t>(0, gap - free_cells);
    }
    if (padding_needed > padding_limit) return false;
    end = start + parts[part].cells;
  }
  return true;
}

GaplessPacking pack_gapless_regions(const std::vector<Component>& parts,
    const std::vector<std::optional<int>>& starts, const std::vector<std::pair<int, int>>& bounds,
    std::size_t maximum_work) {
  GaplessPackingInput input{.maximum_work = maximum_work};
  input.slots.reserve(parts.size());
  std::size_t hash = maximum_work;
  const auto mix = [&](int value) { hash = hash * 16777619U ^ static_cast<std::size_t>(value); };
  for (std::size_t i = 0; i < parts.size(); ++i) {
    input.slots.push_back({parts[i].cells, starts[i], bounds[i]});
    mix(parts[i].cells);
    mix(starts[i].value_or(-1));
    mix(bounds[i].first);
    mix(bounds[i].second);
  }
  struct Entry { GaplessPackingInput input; GaplessPacking result; };
  // Only placement is shared. The caller still relowers and verifies the
  // complete output. Store the exact work count too: a failed gapless
  // search owns that much of the subsequent padding search's budget.
  static thread_local std::array<std::optional<Entry>, 256> memo;
  auto& cached = memo[hash % memo.size()];
  if (cached && cached->input == input) return cached->result;

  GaplessPacking result;
  result.order.reserve(parts.size());
  struct FailedPrefix {
    std::uint32_t used = 0xffffffffU;
    std::size_t work = 0;
  };
  std::array<FailedPrefix, 128> failed;
  const auto place = [&](auto&& self, std::uint32_t used, int address) -> bool {
    const auto before = result.work++;
    if (before >= maximum_work)
      return false;
    if (result.order.size() == parts.size())
      return true;
    // In a gapless prefix, the set of used components determines its
    // end. The remaining DFS order is independent of the prefix order.
    // Replay the exact logical cost of a completely explored failure.
    // Near the limit the old traversal may be cut off inside that branch;
    // use it verbatim instead of buying another search slot.
    auto& failure = failed[(used ^ (used >> 7U) ^ (used >> 14U)) % failed.size()];
    if (failure.used == used && failure.work < maximum_work - before) {
      result.work = before + failure.work;
      return false;
    }
    std::optional<std::size_t> due;
    int deadline = 1000000;
    for (std::size_t i = 0; i < parts.size(); ++i) {
      if ((used & (std::uint32_t{1} << i)) || !starts[i])
        continue;
      if (*starts[i] < address)
        return false;
      if (*starts[i] == address) {
        if (due && parts[i].cells != 0 && parts[*due].cells != 0)
          return false;
        due = i;
      } else {
        deadline = std::min(deadline, *starts[i]);
      }
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
      const auto bit = std::uint32_t{1} << i;
      if ((used & bit) || (due && i != *due) || (starts[i] && *starts[i] != address) ||
          address < bounds[i].first || address > bounds[i].second ||
          address + parts[i].cells > deadline)
        continue;
      result.order.push_back(i);
      if (self(self, used | bit, address + parts[i].cells))
        return true;
      result.order.pop_back();
      if (result.work >= maximum_work)
        return false;
    }
    if (result.work < maximum_work)
      failure = {used, result.work - before};
    return false;
  };
  result.placed = place(place, 0, 0);
  cached = Entry{std::move(input), result};
  return result;
}

bool relaxed_region_order_may_fit(const std::vector<Component>& parts,
    const std::vector<std::optional<int>>& starts,
    const std::vector<std::pair<int, int>>& bounds, int padding_limit,
    std::size_t maximum_states) {
  if (maximum_states == 0U) return true;
  GaplessPackingInput input{.maximum_work = maximum_states};
  input.slots.reserve(parts.size());
  std::size_t hash = maximum_states ^ static_cast<std::size_t>(padding_limit);
  const auto mix = [&](int value) { hash = hash * 16777619U ^ static_cast<std::size_t>(value); };
  for (std::size_t i = 0; i < parts.size(); ++i) {
    // Zero-width labels can commute with their neighbours in the real
    // packer; dropping them is a safe relaxation, not a placement witness.
    if (parts[i].cells == 0) continue;
    const auto window = starts[i] ? std::pair{*starts[i], *starts[i]} : bounds[i];
    input.slots.push_back({parts[i].cells, std::nullopt, window});
    mix(parts[i].cells);
    mix(window.first);
    mix(window.second);
  }
  struct Entry { GaplessPackingInput input; int padding; bool may_fit; };
  static thread_local std::array<std::optional<Entry>, 256> memo;
  auto& cached = memo[hash % memo.size()];
  if (cached && cached->padding == padding_limit && cached->input == input)
    return cached->may_fit;

  std::vector<std::size_t> order(input.slots.size());
  std::iota(order.begin(), order.end(), 0U);
  std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) {
    return input.slots[a].bounds.second < input.slots[b].bounds.second;
  });
  const auto all = (std::uint32_t{1} << order.size()) - 1U;
  std::unordered_map<std::uint32_t, std::int64_t> earliest_end;
  earliest_end.reserve(std::min(maximum_states, order.size() * 4U));
  std::size_t work = 0;
  const auto fit = [&](auto&& self, std::uint32_t placed, std::int64_t end, int width) -> bool {
    if (placed == all) return true;
    // At a fixed subset the occupied width is fixed. A smaller end has
    // consumed less padding and can reproduce any later placement by
    // waiting until the same address. Padding is allowed at every seam in
    // this relaxation; the real packer still checks whether it is legal.
    const auto [at, inserted] = earliest_end.try_emplace(placed, end);
    if (!inserted) {
      if (at->second <= end) return false;
      at->second = end;
    }
    if (work++ >= maximum_states) return true;
    for (const auto i : order) {
      const auto bit = std::uint32_t{1} << i;
      if (placed & bit) continue;
      // A missed deadline for any remaining component is irreversible.
      if (end > input.slots[i].bounds.second) return false;
      break; // remaining components are in ascending deadline order
    }
    for (const auto i : order) {
      const auto bit = std::uint32_t{1} << i;
      if (placed & bit) continue;
      const auto& slot = input.slots[i];
      const auto start = std::max<std::int64_t>(end, slot.bounds.first);
      if (start > slot.bounds.second || start - width > padding_limit) continue;
      if (self(self, placed | bit, start + slot.width, width + slot.width)) return true;
    }
    return false;
  };
  const bool result = fit(fit, 0, 0, 0);
  cached = Entry{std::move(input), padding_limit, result};
  return result;
}

bool ends_chain(const IrOp& op) {
  return op.kind == IrKind::Return || op.kind == IrKind::Jump ||
         op.kind == IrKind::IndirectJump ||
         (op.kind == IrKind::Stop && op.meta.stop_disposition == StopDisposition::Terminal);
}

struct PaddedPacking {
  std::vector<std::size_t> order;
  std::vector<int> padding_before;
  std::size_t work = 0;
};

std::optional<PaddedPacking> pack_padded_regions(const std::vector<Component>& parts,
    const std::vector<std::optional<int>>& starts, const std::vector<std::pair<int, int>>& bounds,
    const std::vector<IrOp>& ops, std::size_t work, std::size_t maximum_work, int padding_limit) {
  struct Key {
    GaplessPackingInput geometry;
    std::uint32_t closed_after = 0;
    int padding_limit = 0;
    bool operator==(const Key&) const = default;
  };
  Key key{.geometry = {.maximum_work = maximum_work - work}, .padding_limit = padding_limit};
  key.geometry.slots.reserve(parts.size());
  std::size_t hash = key.geometry.maximum_work;
  const auto mix = [&](std::size_t value) { hash = hash * 16777619U ^ value; };
  for (std::size_t part = 0; part < parts.size(); ++part) {
    key.geometry.slots.push_back({parts[part].cells, starts[part], bounds[part]});
    mix(static_cast<std::size_t>(parts[part].cells));
    mix(static_cast<std::size_t>(starts[part].value_or(-1)));
    mix(static_cast<std::size_t>(bounds[part].first));
    mix(static_cast<std::size_t>(bounds[part].second));
    if (parts[part].cells != 0 && ends_chain(ops[parts[part].end - 1U]))
      key.closed_after |= std::uint32_t{1} << part;
  }
  mix(key.closed_after);
  mix(static_cast<std::size_t>(padding_limit));
  struct Entry { Key key; std::optional<PaddedPacking> result; };
  static thread_local std::array<std::optional<Entry>, 256> memo;
  auto& cached = memo[hash % memo.size()];
  if (cached && cached->key == key) return cached->result;
  // Indexes in the queue are discovery-order ties. Cache this same abstract
  // search, not an arbitrary feasible packing or any verification outcome.
  const auto compute = [&]() -> std::optional<PaddedPacking> {
    struct State{std::uint32_t mask=0;int address=0,padding=0;
      std::size_t parent=0;int part=-2;bool closed=true;};
    std::vector<State> states(1);
    const auto key_for = [](const State& state) {
      return (static_cast<std::uint64_t>(state.mask) << 33U) |
          (static_cast<std::uint64_t>(state.padding) << 1U) |
          static_cast<std::uint64_t>(state.closed);
    };
    std::unordered_map<std::uint64_t, std::size_t> visited{{key_for(states.front()), 0}};
    using QueueEntry=std::pair<int,std::size_t>;
    std::priority_queue<QueueEntry,std::vector<QueueEntry>,std::greater<QueueEntry>> queue;queue.emplace(0,0);
    const auto all=(std::uint32_t{1}<<parts.size())-1U;
    std::optional<std::size_t> answer;
    const auto enqueue=[&](State next){
      const std::size_t index=states.size();
      if(!visited.emplace(key_for(next),index).second)return;
      states.push_back(next);queue.emplace(next.padding,index);
    };
    std::size_t padding_work = 0;
    while(!queue.empty() && padding_work < key.geometry.maximum_work){
      const auto id=queue.top().second;queue.pop();++padding_work;const State current=states[id];
      if(current.mask==all){answer=id;break;}
      std::optional<std::size_t> due;int deadline=1000000;bool valid=true;
      for(std::size_t i=0;i<parts.size();++i){
        if((current.mask&(std::uint32_t{1}<<i)) || !starts[i])continue;
        if(*starts[i]<current.address){valid=false;break;}
        if(*starts[i]==current.address){
          if(due && parts[i].cells!=0 && parts[*due].cells!=0){valid=false;break;}
          due=i;
        }else deadline=std::min(deadline,*starts[i]);
      }
      if(!valid)continue;
      for(std::size_t i=0;i<parts.size();++i){
        const auto bit=std::uint32_t{1}<<i;
        if((current.mask&bit) || (due && *due!=i) ||
            (starts[i] && *starts[i]!=current.address) ||
            current.address<bounds[i].first || current.address>bounds[i].second ||
            current.address+parts[i].cells>deadline || (!current.closed && parts[i].cells!=0))continue;
        const bool closed=parts[i].cells==0?current.closed:(key.closed_after & bit) != 0U;
        enqueue({current.mask|bit,current.address+parts[i].cells,current.padding,id,static_cast<int>(i),closed});
      }
      if(!due && current.mask!=0U && current.closed && current.padding<padding_limit && current.address<deadline)
        enqueue({current.mask,current.address+1,current.padding+1,id,-1,true});
    }

    if (!answer) return std::nullopt;
    std::vector<int> actions;
    for (auto id = *answer; id != 0; id = states[id].parent)
      actions.push_back(states[id].part);
    PaddedPacking result{.padding_before = std::vector<int>(parts.size()), .work = padding_work};
    int pad = 0;
    for (auto at = actions.rbegin(); at != actions.rend(); ++at) {
      if (*at < 0) {
        ++pad;
      } else {
        const auto part = static_cast<std::size_t>(*at);
        result.padding_before[part] = std::exchange(pad, 0);
        result.order.push_back(part);
      }
    }
    if (pad != 0 || result.order.size() != parts.size()) return std::nullopt;
    return result;
  };
  auto result = compute();
  cached = Entry{std::move(key), result};
  return result;
}

bool symbolic(const std::vector<IrOp>& ops, bool preserve_compiler_selector_charges = false,
              bool preserve_formal_execution_frames = false,
              bool closed_numeric_layout = false) {
  if (ops.empty() || ops.size() > 640U)
    return false;
  for (const auto& op : ops) {
    if ((op.meta.raw && !closed_numeric_layout) || op.meta.logical_register_analysis ||
        op.kind == IrKind::OrphanAddress ||
        (op.target_meta.formal_opcode && !preserve_formal_execution_frames) ||
        op.meta.indirect_flow_formal_targets)
      return false;
    if ((op.kind == IrKind::Call || op.kind == IrKind::Jump ||
         op.kind == IrKind::CondJump || op.kind == IrKind::Loop) &&
        !std::holds_alternative<std::string>(op.target))
      return false;
    if (op.meta.indirect_flow_targets)
      for (const auto& target : *op.meta.indirect_flow_targets)
        if (!std::holds_alternative<std::string>(target))
          return false;
    for (const auto& role : op.meta.roles)
      if (role == kResumableErrorPaddingRole || role == "exec" ||
          (!preserve_compiler_selector_charges && role.starts_with("late-decimal-selector-")) ||
          role.starts_with("finalization-cell-origin:"))
        return false;
  }
  return true;
}

std::vector<Component> components(const std::vector<IrOp>& ops) {
  std::vector<Component> result;
  Component current;
  for (std::size_t i = 0; i < ops.size(); ++i) {
    current.cells += cells_per_op(ops[i]);
    if (ends_chain(ops[i])) {
      current.end = i + 1U;
      result.push_back(current);
      current = Component{i + 1U, i + 1U, 0};
    }
  }
  if (current.begin != ops.size()) {
    current.end = ops.size();
    result.push_back(current);
  }
  return result;
}

bool observation(const IrOp& op) {
  return op.kind == IrKind::Stop || op.meta.manual_interaction.has_value();
}

PostLayoutControlFlowOptions flow_options(const PassContext& context) {
  PostLayoutControlFlowOptions result;
  result.address_space_model = address_space_model_for_feature_profile(
      effective_optimizer_feature_profile(context.options));
  return result;
}

std::vector<std::size_t> machine_indexes(const std::vector<IrOp>& ops) {
  std::vector<std::size_t> result;
  std::size_t index = 0;
  for (const auto& op : ops) {
    result.push_back(index);
    index += op.kind == IrKind::Label ? 1U : static_cast<std::size_t>(cells_per_op(op));
  }
  return result;
}

bool relocated(const std::vector<IrOp>& before, const std::vector<IrOp>& after,
               const std::vector<std::size_t>& mapping, const PassContext& context,
               const PostLayoutControlFlowOptions* control_options = nullptr,
               bool defer_indirect_entries = false,
               std::optional<std::size_t> bridge = std::nullopt) {
  const auto input = lower_ir_to_machine(before);
  const auto output = lower_ir_to_machine(after);
  const auto old_machine = machine_indexes(before);
  const auto new_machine = machine_indexes(after);
  std::vector<std::optional<std::size_t>> items(input.size());
  for (std::size_t i = 0; i < before.size(); ++i) {
    if (mapping[i] >= after.size())
      return false;
    const std::size_t count = before[i].kind == IrKind::Label
        ? 1U : static_cast<std::size_t>(cells_per_op(before[i]));
    for (std::size_t cell = 0; cell < count; ++cell)
      items[old_machine[i] + cell] = new_machine[mapping[i]] + cell;
  }
  const auto options = control_options ? *control_options : flow_options(context);
  const auto old_flow_owner = shared_post_layout_control_flow(input, options);
  const auto new_flow_owner = shared_post_layout_control_flow(output, options);
  const auto& old_flow = *old_flow_owner;
  const auto& new_flow = *new_flow_owner;
  if (!old_flow.proved || !new_flow.proved) {
    if (std::getenv("MKPRO_NATIVE_TRACE_REGION_LAYOUT")) {
      for (const auto& reason : old_flow.reasons) std::cerr << "[region-layout] source CFG: " << reason << '\n';
      for (const auto& reason : new_flow.reasons) std::cerr << "[region-layout] result CFG: " << reason << '\n';
    }
    return false;
  }

  PostLayoutExecutionRelocationOptions transport;
  if (bridge)
    transport.inserted_transparent_jump_items.push_back(new_machine.at(*bridge));
  if (defer_indirect_entries) {
    using Endpoint=std::pair<std::size_t,std::size_t>;
    std::map<Endpoint,std::set<std::optional<int>>> entries;
    for (std::size_t state=0;state<new_flow.execution_states.size();++state)
      for (const auto& edge:new_flow.execution_edges[state])
        if (edge.kind==PostLayoutExecutionEdgeKind::IndirectTarget)
          entries[{new_flow.execution_states[state].item_index,
                   new_flow.execution_states[edge.target_state].item_index}]
              .insert(edge.indirect_formal_opcode);
    for (std::size_t state=0;state<old_flow.execution_states.size();++state) {
      const auto source=old_flow.execution_states[state].item_index;
      for (const auto& edge:old_flow.execution_edges[state]) {
        if (edge.kind!=PostLayoutExecutionEdgeKind::IndirectTarget ||
            !edge.indirect_formal_opcode) continue;
        const auto target=old_flow.execution_states[edge.target_state].item_index;
        if (!items[source] || !items[target]) return false;
        const auto found=entries.find({*items[source],*items[target]});
        if (found==entries.end() || found->second.size()!=1U ||
            !*found->second.begin()) return false;
        const int counter=**found->second.begin();
        auto& remap=transport.indirect_entry_remap[source];
        const auto [at,inserted]=remap.emplace(*edge.indirect_formal_opcode,counter);
        if (!inserted && at->second!=counter) return false;
      }
    }
  }
  const auto proof = prove_post_layout_execution_relocation(input, output, old_flow, new_flow, items,transport);
  if (!proof.proved && std::getenv("MKPRO_NATIVE_TRACE_REGION_LAYOUT"))
    for (const auto& reason : proof.reasons) std::cerr << "[region-layout] transport: " << reason << '\n';
  return proof.proved;
}

auto effect_fields(const IrOp& op) {
  return std::tie(op.kind, op.register_name, op.condition, op.counter, op.opcode,
                  op.semantic, op.meta.raw, op.meta.roles, op.meta.stop_disposition,
                  op.meta.indirect_flow_formal_targets, op.meta.indirect_memory_targets,
                  op.meta.logical_register_name, op.meta.logical_indirect_memory_targets,
                  op.meta.logical_register_analysis, op.meta.discarded_indirect_recall_value,
                  op.meta.borrowed_entry_phase_selector, op.meta.tactic,
                  op.target_meta.roles, op.target_meta.formal_opcode);
}

std::map<std::string, int> positions(const std::vector<IrOp>& ops) {
  std::map<std::string, int> result;
  int address = 0;
  for (const auto& op : ops) {
    if (op.kind == IrKind::Label)
      result.emplace(op.name, address);
    address += cells_per_op(op);
  }
  return result;
}

bool fixed_indirect_targets(const std::vector<IrOp>& before, const std::vector<IrOp>& after) {
  const auto old_positions = positions(before);
  const auto new_positions = positions(after);
  for (const auto& op : before)
    if (op.meta.indirect_flow_targets)
      for (const auto& target : *op.meta.indirect_flow_targets) {
        const auto* label = std::get_if<std::string>(&target);
        if (!label || !old_positions.contains(*label) || !new_positions.contains(*label) ||
            old_positions.at(*label) != new_positions.at(*label))
          return false;
      }
  return true;
}

} // namespace

bool unprojected_symbolic_region_target_may_fit(
    const std::vector<IrOp>& ops, const std::string& label,
    int minimum_address, int maximum_address, int maximum_padding_cells) {
  constexpr std::size_t kDecimalStarts = 100;
  if (minimum_address < 0 || maximum_address >= static_cast<int>(kDecimalStarts) ||
      maximum_address < minimum_address || maximum_padding_cells < 0) return true;
  const auto parts = components(ops);
  std::optional<std::size_t> target;
  int target_offset = 0, original_start = 0;
  std::optional<int> fixed_start;
  for (std::size_t part = 0; part < parts.size(); ++part) {
    bool manual = false;
    int offset = 0;
    for (std::size_t i = parts[part].begin; i < parts[part].end; ++i) {
      const auto& op = ops[i];
      if (op.kind == IrKind::Label && op.name == label) {
        if (target) return true; // Let the full solver reject a malformed image.
        target = part;
        target_offset = offset;
      }
      manual |= op.meta.manual_interaction.has_value();
      offset += cells_per_op(op);
    }
    if (target == part && (part == 0U || manual)) fixed_start = original_start;
    original_start += parts[part].cells;
  }
  if (!target || parts[*target].cells == 0) return true;
  const int low = std::max(0, minimum_address - target_offset);
  const int high = maximum_address - target_offset;
  if (high < low) return false;
  if (fixed_start) return *fixed_start >= low && *fixed_start <= high;

  const int root_width = parts.front().cells;
  if (root_width > high) return false;
  std::bitset<kDecimalStarts> starts;
  starts.set(static_cast<std::size_t>(root_width));
  for (std::size_t part = 1; part < parts.size(); ++part)
    if (part != *target) starts |= starts << static_cast<std::size_t>(parts[part].cells);
  for (int start = std::max(0, low - std::min(maximum_padding_cells, low)); start <= high; ++start)
    if (starts.test(static_cast<std::size_t>(start))) return true;
  return false;
}

bool symbolic_region_constraints_may_fit(
    const std::vector<IrOp>& ops, const std::vector<int>& projected_widths,
    const std::map<std::string, int>& required_targets, const std::string& target,
    int minimum_address, int maximum_address, int padding_limit,
    std::optional<int> exclusive_cells, const RelaxedSymbolicRegionConstraints* relaxation) {
  auto parts = components(ops);
  if (parts.empty() || parts.size() > 24U || minimum_address < 0 ||
      minimum_address > maximum_address || maximum_address > 99 || padding_limit < 0 ||
      (!projected_widths.empty() && projected_widths.size() != ops.size()))
    return true;
  std::map<std::string_view, std::pair<std::size_t, int>, std::less<>> labels;
  std::vector<std::optional<int>> starts(parts.size());
  std::vector<bool> manual_parts(parts.size(), false);
  starts[0] = 0;
  int original = 0, cells = 0;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    auto& part = parts[i];
    part.cells = 0;
    for (std::size_t at = part.begin; at < part.end; ++at) {
      const auto& op = ops[at];
      if (op.kind == IrKind::Label && !labels.emplace(op.name, std::pair{i, part.cells}).second)
        return true;
      const int width = projected_widths.empty() ? cells_per_op(op) : projected_widths[at];
      if (width < 0 || width > 8 || (op.kind == IrKind::Label && width != 0)) return true;
      part.cells += width;
    }
    if (std::any_of(ops.begin() + static_cast<std::ptrdiff_t>(part.begin),
                    ops.begin() + static_cast<std::ptrdiff_t>(part.end),
                    [](const auto& op) { return op.meta.manual_interaction.has_value(); })) {
      manual_parts[i] = true;
      starts[i] = original;
    }
    for (std::size_t at = part.begin; at < part.end; ++at)
      original += cells_per_op(ops[at]);
    cells += part.cells;
  }
  if (exclusive_cells) {
    if (cells >= *exclusive_cells) return false;
    padding_limit = std::min(padding_limit, *exclusive_cells - cells - 1);
  }
  for (const auto& [label, address] : required_targets) {
    const auto found = labels.find(label);
    if (found == labels.end()) return false;
    const auto [part, offset] = found->second;
    if (address < offset || (starts[part] && *starts[part] != address - offset))
      return false;
    starts[part] = address - offset;
  }
  const auto found = labels.find(target);
  if (found == labels.end()) return false;
  const auto [part, offset] = found->second;
  const auto range = std::pair{std::max(0, minimum_address - offset), maximum_address - offset};
  if (range.first > range.second) return false;
  // Only this literal's encoding range is necessary. Other selectors may
  // use the wider official fallback; leave them unrestricted here.
  std::vector<std::pair<int, int>> bounds(parts.size(), {0, 1000000});
  bounds[part] = range;
  if (relaxation) {
    for (const auto& [name, window] : relaxation->target_bounds) {
      const auto at = labels.find(name);
      if (at == labels.end()) continue;
      if (window.first < 0 || window.first > window.second) return true;
      const auto [owner, offset_at] = at->second;
      bounds[owner].first = std::max(bounds[owner].first, window.first - offset_at);
      bounds[owner].second = std::min(bounds[owner].second, window.second - offset_at);
      if (bounds[owner].first > bounds[owner].second) return false;
    }
    if (relaxation->address_space_model) {
      for (const auto& op : ops) {
        if (!op.target_meta.formal_opcode) continue;
        const auto* name = std::get_if<std::string>(&op.target);
        if (!name || *op.target_meta.formal_opcode < 0 || *op.target_meta.formal_opcode > 255)
          return true;
        const auto at = labels.find(*name);
        if (at == labels.end()) return true;
        const auto [owner, offset_at] = at->second;
        // The actual layout first installs formal anchors, then pins manual
        // components. Use the latter anchor by itself when they coincide.
        if (manual_parts[owner]) continue;
        const int fixed = formal_address_info(*op.target_meta.formal_opcode,
            *relaxation->address_space_model).actual - offset_at;
        if (fixed < 0 || (starts[owner] && *starts[owner] != fixed)) return false;
        starts[owner] = fixed;
      }
    }
  }
  if (!anchored_gaps_can_fit(parts, starts, bounds, padding_limit)) return false;
  if (relaxation)
    return relaxed_region_order_may_fit(parts, starts, bounds, padding_limit,
        relaxation->maximum_order_states);
  if (starts[part] || parts[part].cells == 0) return true;
  for (int start = range.first; start <= range.second; ++start) {
    bool free = true;
    for (std::size_t i = 0; i < parts.size(); ++i) {
      if (!starts[i] || parts[i].cells == 0) continue;
      const auto end = static_cast<std::int64_t>(*starts[i]) + parts[i].cells;
      if (start < end && start + parts[part].cells > *starts[i]) {
        free = false;
        break;
      }
    }
    if (free) return true;
  }
  return false;
}

// Try one direct bridge only after the normal placement has lost its saving
// to alignment. Splitting a movable chain keeps the prefix's entry constraints;
// a constrained suffix is not free space. Charge every DFS to the same budget.
static std::optional<SymbolicRegionLayout> bridge_anchored_gap(
    const std::vector<IrOp>& ops, const std::vector<Component>& parts,
    const std::vector<std::optional<int>>& starts, const std::vector<std::pair<int, int>>& bounds,
    const SymbolicRegionProjection& projection, const PassContext& context,
    const PostLayoutControlFlowOptions* control, std::size_t& work, std::size_t maximum_work) {
  if (parts.size() >= 24U || projection.numeric_layout_certificate) return std::nullopt;
  std::set<std::string> labels;
  for (std::size_t i = 0; i < ops.size(); ++i) {
    if (projection.cell_widths[i] != cells_per_op(ops[i]) || ops[i].target_meta.formal_opcode)
      return std::nullopt;
    if (ops[i].kind == IrKind::Label) labels.insert(ops[i].name);
  }
  std::string continuation = "__region_continuation";
  while (labels.contains(continuation)) continuation += '_';
  auto split = parts;
  split.emplace_back();
  auto anchored = starts;
  anchored.push_back(std::nullopt);
  auto ranges = bounds;
  ranges.emplace_back(0, 1000000);
  for (std::size_t part = 0; part < parts.size(); ++part) {
    if (starts[part]) continue;
    const auto& chain = parts[part];
    std::size_t last_constrained = chain.begin;
    for (std::size_t i = chain.begin; i < chain.end; ++i)
      if (ops[i].kind == IrKind::Label && projection.target_bounds.contains(ops[i].name))
        last_constrained = i;
    int prefix = 0;
    for (std::size_t cut = chain.begin + 1U; cut < chain.end; ++cut) {
      const auto& previous = ops[cut - 1U];
      prefix += cells_per_op(previous);
      // Do not separate a label from its instruction, split number entry,
      // or insert a transfer in the return continuation of a call.
      if (cut <= last_constrained || prefix >= chain.cells ||
          cells_per_op(previous) != 1 || previous.opcode < 0x10 ||
          previous.meta.indirect_flow_targets || previous.meta.manual_interaction)
        continue;
      if (work >= maximum_work) return std::nullopt;
      ++work;
      split[part] = Component{chain.begin, cut, prefix + 2};
      split.back() = Component{cut, chain.end, chain.cells - prefix};
      if (!anchored_gaps_can_fit(split, anchored, ranges, 0)) continue;
      const auto packing = pack_gapless_regions(split, anchored, ranges, maximum_work - work);
      work += packing.work;
      if (!packing.placed) continue;

      SymbolicRegionLayout image;
      image.work = work;
      image.changed = true;
      image.inserted_bridge = true;
      std::vector<std::size_t> mapping(ops.size());
      std::optional<std::size_t> bridge;
      for (const auto block : packing.order) {
        if (block == parts.size()) {
          IrOp label;
          label.kind = IrKind::Label;
          label.name = continuation;
          image.projected_targets.emplace(continuation, image.projected_cells);
          image.ops.push_back(std::move(label));
        }
        for (auto i = split[block].begin; i < split[block].end; ++i) {
          mapping[i] = image.ops.size();
          if (ops[i].kind == IrKind::Label)
            image.projected_targets.emplace(ops[i].name, image.projected_cells);
          image.ops.push_back(ops[i]);
          image.projected_cells += cells_per_op(ops[i]);
        }
        if (block == part) {
          IrOp jump;
          jump.kind = IrKind::Jump;
          jump.opcode = 0x51;
          jump.meta.mnemonic = opcode_by_code(jump.opcode).name;
          jump.target = continuation;
          bridge = image.ops.size();
          image.ops.push_back(std::move(jump));
          image.projected_cells += 2;
        }
      }
      if (bridge && relocated(ops, image.ops, mapping, context, control,
                              projection.defer_indirect_entries, bridge))
        return image;
    }
    split[part] = chain;
  }
  return std::nullopt;
}

std::optional<SymbolicRegionLayout> layout_symbolic_regions(
    const std::vector<IrOp>& ops, const std::map<std::string, int>& required_targets,
    const PassContext& context, std::size_t maximum_work,
    const PostLayoutControlFlowOptions* control_options,
    bool preserve_compiler_selector_charges,
    const SymbolicRegionProjection* projection) {
  bool closed_numeric_layout = false;
  if (projection && projection->numeric_layout_certificate) {
    if (!projection->numeric_layout_preloads ||
        !projection->numeric_layout_certificate->matches(lower_ir_to_machine(ops),
            *projection->numeric_layout_preloads,
            address_space_model_for_feature_profile(effective_optimizer_feature_profile(context.options)),
            context.options.ordinary_decimal_keyboard_input))
      return std::nullopt;
    closed_numeric_layout = true;
  }
  if (!symbolic(ops, preserve_compiler_selector_charges,
                projection && projection->preserve_formal_execution_frames,
                closed_numeric_layout)) {
    if (std::getenv("MKPRO_NATIVE_TRACE_REGION_LAYOUT"))
      std::cerr << "[region-layout] ineligible symbolic image\n";
    return std::nullopt;
  }
  auto parts = components(ops);
  if (parts.empty() || parts.size() > 24U)
    return std::nullopt;
  std::vector<int> widths;
  for (const auto& op : ops) widths.push_back(cells_per_op(op));
  if (projection) {
    if (projection->cell_widths.size() != ops.size())
      return std::nullopt;
    for (std::size_t i = 0; i < ops.size(); ++i) {
      const int width = projection->cell_widths[i];
      if (width < 0 || width > 8 || (ops[i].kind == IrKind::Label && width != 0))
        return std::nullopt;
    }
    widths = projection->cell_widths;
    for (auto& part : parts) {
      part.cells = 0;
      for (std::size_t i = part.begin; i < part.end; ++i) part.cells += widths[i];
    }
  }
  std::map<std::string, std::pair<std::size_t, int>> labels;
  for (std::size_t part = 0; part < parts.size(); ++part) {
    int offset = 0;
    for (std::size_t i = parts[part].begin; i < parts[part].end; ++i) {
      if (ops[i].kind == IrKind::Label && !labels.emplace(ops[i].name, std::pair{part, offset}).second)
        return std::nullopt;
      offset += widths[i];
    }
  }
  std::vector<std::optional<int>> starts(parts.size());
  starts[0] = 0; // The externally entered root is never moved.
  // An encoded operand names a concrete physical entry even when its counter
  // is canonical. Derive its component equation from projected offsets;
  // freeing ordinary continuations must not accidentally retarget that byte.
  for (const auto& op : ops) if (op.target_meta.formal_opcode) {
    const auto* target = std::get_if<std::string>(&op.target);
    if (!target || !labels.contains(*target) || *op.target_meta.formal_opcode<0 ||
        *op.target_meta.formal_opcode>255) return std::nullopt;
    const auto [part,offset] = labels.at(*target);
    const int actual = formal_address_info(*op.target_meta.formal_opcode,
        control_options ? control_options->address_space_model : flow_options(context).address_space_model).actual;
    const int start = actual-offset;
    if (start<0 || (starts[part] && *starts[part]!=start)) return std::nullopt;
    starts[part]=start;
  }
  // A manual protocol is a local layout anchor, not a ban on optimizing
  // unrelated procedures. Keep its entire physical fallthrough component in
  // place; the matched-context transport proof still checks every external
  // entry and continuation after all other components have been placed.
  int original_address = 0;
  for (std::size_t part = 0; part < parts.size(); ++part) {
    for (std::size_t i = parts[part].begin; i < parts[part].end; ++i)
      if (ops[i].meta.manual_interaction)
        starts[part] = original_address;
    for (std::size_t i = parts[part].begin; i < parts[part].end; ++i)
      original_address += cells_per_op(ops[i]);
  }
  if (projection && projection->preserve_formal_execution_frames &&
      std::any_of(ops.begin(), ops.end(), [](const auto& op) {
        return op.target_meta.formal_opcode.has_value();
      })) {
    const auto source = lower_ir_to_machine(ops);
    const auto control_owner = shared_post_layout_control_flow(source,
        control_options ? *control_options : flow_options(context));
    const auto& control = *control_owner;
    if (!control.proved) return std::nullopt;
    const auto machine = machine_indexes(ops);
    std::map<std::size_t, std::size_t> part_by_item;
    for (std::size_t part = 0; part < parts.size(); ++part)
      for (std::size_t i = parts[part].begin; i < parts[part].end; ++i)
        for (std::size_t cell = 0; cell < (ops[i].kind == IrKind::Label ? 1U :
              static_cast<std::size_t>(cells_per_op(ops[i]))); ++cell)
          part_by_item.emplace(machine[i] + cell, part);
    std::set<std::size_t> frozen;
    for (const auto& state : control.execution_states)
      if (state.formal_opcode && (!projection->relocate_canonical_formal_frames ||
          has_noncanonical_post_layout_counter(state, control.address_space_model))) {
      const auto found = part_by_item.find(state.item_index);
      if (found == part_by_item.end()) return std::nullopt;
      frozen.insert(found->second);
    }
    int original_start = 0;
    for (std::size_t part = 0; part < parts.size(); ++part) {
      if (frozen.contains(part)) {
        if (starts[part] && *starts[part] != original_start) return std::nullopt;
        starts[part] = original_start;
        for (std::size_t i = parts[part].begin; i < parts[part].end; ++i)
          if (widths[i] != cells_per_op(ops[i])) return std::nullopt;
      }
      for (std::size_t i = parts[part].begin; i < parts[part].end; ++i)
        original_start += cells_per_op(ops[i]);
    }
  }
  std::vector<std::pair<int, int>> bounds(parts.size(), {0, 1000000});
  if (projection) {
    for (const auto& [label, bound] : projection->target_bounds) {
      const auto found = labels.find(label);
      if (found == labels.end() || bound.first < 0 || bound.first > bound.second)
        return std::nullopt;
      const auto [part, offset] = found->second;
      bounds[part].first = std::max(bounds[part].first, bound.first - offset);
      bounds[part].second = std::min(bounds[part].second, bound.second - offset);
      if (bounds[part].first > bounds[part].second)
        return std::nullopt;
    }
  }
  for (const auto& [label, address] : required_targets) {
    const auto found = labels.find(label);
    if (found == labels.end())
      return std::nullopt;
    const auto [part, offset] = found->second;
    const int start = address - offset;
    if (start < 0 || (starts[part] && *starts[part] != start))
      return std::nullopt;
    starts[part] = start;
  }
  if (!anchored_gaps_can_fit(parts, starts, bounds,
          projection ? std::max(0, projection->maximum_padding_cells) : 0))
    return std::nullopt;
  auto packed = pack_gapless_regions(parts, starts, bounds, maximum_work);
  auto order = std::move(packed.order);
  auto work = packed.work;
  std::vector<int> padding_before(parts.size(),0);
  if (!packed.placed) {
    if (std::getenv("MKPRO_NATIVE_TRACE_REGION_LAYOUT")) {
      std::cerr << "[region-layout] no gapless placement";
      for (std::size_t i=0;i<parts.size();++i)
        std::cerr << " part=" << i << " cells=" << parts[i].cells
                  << " start=" << starts[i].value_or(-1);
      std::cerr << '\n';
    }
    const int padding_limit=projection?projection->maximum_padding_cells:0;
    if(padding_limit<=0 || work>=maximum_work || parts.size()>24U)return std::nullopt;
    // An absolute empty-return root is an entry contract too. Padding may
    // never turn physical 01 into an unobserved gap instead of its command.
    const auto options=control_options?*control_options:flow_options(context);
    const auto flow_owner=shared_post_layout_control_flow(lower_ir_to_machine(ops),options);
    const auto& flow=*flow_owner;
    if(!flow.proved)return std::nullopt;
    if(flow.empty_return_target){
      const auto indexes=machine_indexes(ops);bool found=false;
      for(std::size_t part=0;part<parts.size();++part){int offset=0;
        for(std::size_t i=parts[part].begin;i<parts[part].end;++i){
          if(indexes[i]==flow.empty_return_target->item_index){
            const int start=flow.empty_return_target->address-offset;
            if(start<0 || (starts[part] && *starts[part]!=start))return std::nullopt;
            starts[part]=start;found=true;
          }
          offset+=widths[i];
        }
      }
      if(!found)return std::nullopt;
    }
    auto padded = pack_padded_regions(parts, starts, bounds, ops, work, maximum_work, padding_limit);
    if (!padded) return std::nullopt;
    order = std::move(padded->order);
    padding_before = std::move(padded->padding_before);
    work += padded->work;
  }
  if (projection && projection->bridge_result_limit > 0) {
    const int padding = std::accumulate(padding_before.begin(), padding_before.end(), 0);
    const int unpadded = std::accumulate(widths.begin(), widths.end(), 0);
    if (unpadded + padding >= projection->bridge_result_limit &&
        unpadded + 2 < projection->bridge_result_limit) {
      if (auto bridged = bridge_anchored_gap(ops, parts, starts, bounds, *projection,
                                              context, control_options, work, maximum_work))
        return bridged;
    }
  }
  SymbolicRegionLayout result;
  result.work = work;
  std::vector<std::size_t> mapping(ops.size());
  for (const auto part : order) {
    for(int n=0;n<padding_before[part];++n){
      IrOp nop;nop.kind=IrKind::Plain;nop.opcode=0x54;nop.meta.mnemonic=opcode_by_code(0x54).name;
      result.ops.push_back(std::move(nop));++result.projected_cells;result.changed=true;
    }
    for (std::size_t i = parts[part].begin; i < parts[part].end; ++i) {
      mapping[i] = result.ops.size();
      result.changed = result.changed || mapping[i] != i;
      if (ops[i].kind == IrKind::Label)
        result.projected_targets.emplace(ops[i].name, result.projected_cells);
      result.projected_cells += widths[i];
      result.ops.push_back(ops[i]);
    }
  }
  if (!relocated(ops, result.ops, mapping, context, control_options,
                 projection && projection->defer_indirect_entries))
    return std::nullopt;
  return result;
}



std::vector<PassResult> deferred_stack_producer_erasure_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const PostLayoutControlFlowOptions& control_options,
    const std::map<std::string, int>& encoded_target_origins,
    const DeferredStackProducerLimits& limits) {
  std::vector<PassResult> result;
  if (!symbolic(ops, true) || limits.maximum_candidates == 0 ||
      limits.maximum_erased_cells == 0 || limits.maximum_proof_attempts == 0)
    return result;
  struct Node {
    std::vector<MachineItem> items;
    std::size_t erased = 0;
  };
  std::vector<Node> nodes{{lower_ir_to_machine(ops), 0}};
  std::size_t attempts = 0;
  for (std::size_t parent = 0; parent < nodes.size(); ++parent) {
    // Appending children can reallocate nodes; keep this proof's input stable.
    const auto input = nodes[parent].items;
    const auto erased = nodes[parent].erased;
    if (erased >= limits.maximum_erased_cells) continue;
    std::shared_ptr<const AuthoritativePostLayoutControlFlow> flow_owner, selected_flow;
    for (std::size_t at = 0; at < input.size(); ++at) {
      const auto& producer = input[at];
      const bool enter = producer.opcode == 0x0e;
      if (producer.kind != MachineItemKind::Op || producer.raw ||
          producer.manual_interaction || producer.procedure_boundary ||
          (!producer.roles.empty() && (!limits.allow_fresh_literal_replacement ||
            !std::all_of(producer.roles.begin(),producer.roles.end(),detail::is_cell_origin_provenance))) ||
          !producer.semantic_call_origins.empty() ||
          (!enter && (producer.opcode < 0x60 || producer.opcode > 0x6e)))
        continue;
      std::size_t retained = at + 1U;
      while (retained < input.size() && input[retained].kind == MachineItemKind::Label)
        ++retained;
      if (retained >= input.size()) continue;
      const auto& closer = input[retained];
      if (closer.kind != MachineItemKind::Op ||
          !((closer.opcode >= 0x60 && closer.opcode <= 0x6e) ||
            (enter && closer.opcode >= 0x40 && closer.opcode <= 0x4e) ||
            (limits.allow_fresh_literal_replacement && closer.opcode >= 0 && closer.opcode <= 9)))
        continue;
      if (!flow_owner) {
        // Only a syntactically eligible pair needs a data-flow proof.
        flow_owner = shared_post_layout_control_flow(input, control_options);
        if (!flow_owner->proved) break;
        const auto product = shared_deferred_selector_consistent_execution_graph(
            input, flow_owner, encoded_target_origins, control_options.maximum_execution_states);
        if (product->proved)
          selected_flow = shared_post_layout_projected_flow(flow_owner, product);
        // A failed refinement uses the complete conservative graph, not a
        // partial product or a second refinement with stale selector digits.
        if (!selected_flow) selected_flow = flow_owner;
      }
      if (attempts++ >= limits.maximum_proof_attempts) return result;
      if (!prove_post_layout_stack_producer_erasure(
              input, *selected_flow, at, {.refine_runtime_selectors = false,
                  .transport_closed_entry_through_control=limits.allow_fresh_literal_replacement,
                  .use_indirect_store_entry_facts=limits.allow_fresh_literal_replacement,
                  .allow_fresh_literal_replacement=limits.allow_fresh_literal_replacement}))
        continue;
      auto next = input;
      next.erase(next.begin() + static_cast<std::ptrdiff_t>(at));
      const auto next_flow_owner = shared_post_layout_control_flow(next, control_options);
      const auto& next_flow = *next_flow_owner;
      std::vector<std::optional<std::size_t>> relocation(input.size());
      for (std::size_t i = 0; i < input.size(); ++i)
        relocation[i] = i < at ? i : i - 1U;
      // A return to the erased cell now resumes at its retained successor.
      // The labelled CFG walk proves that alias in every caller context.
      relocation[at] = retained - 1U;
      if (!prove_post_layout_execution_relocation(
              input, next, *flow_owner, next_flow, relocation,
              {.erased_stack_producer_item = at}).proved)
        continue;
      if (std::any_of(nodes.begin(), nodes.end(), [&](const Node& node) {
            return node.items.size() == next.size() &&
                std::equal(node.items.begin(), node.items.end(), next.begin(), machine_items_equal);
          }))
        continue;
      PassResult candidate;
      candidate.ops = raise_machine_to_ir(
          next, effective_optimizer_feature_profile(context.options));
      candidate.applied = static_cast<int>(erased + 1U);
      candidate.optimizations.push_back({"joint-dead-stack-layout",
          "Retained " + std::to_string(erased + 1U) +
          " separately data/CFG-certified stack producer erasures before selector, "
          "region and shared-tail placement; final encoded targets remain obligations."});
      result.push_back(std::move(candidate));
      nodes.push_back({std::move(next), erased + 1U});
      if (result.size() >= limits.maximum_candidates) return result;
    }
  }
  return result;
}

namespace {
std::vector<int> exchange_physical_addresses(const std::vector<MachineItem>& items) {
  std::vector<int> addresses;
  addresses.reserve(items.size());
  int pc = 0;
  for (const auto& item : items) {
    addresses.push_back(pc);
    if (item.kind != MachineItemKind::Label) ++pc;
  }
  return addresses;
}

// Formal operands encode physical cells, not freely relocatable labels. Also
// protect the fetch window and suspended return frames, not just its entry.
// The ordinary rooted relocation proof still has to accept the entire output.
std::optional<std::map<std::size_t,int>> exchange_formal_footprint(
    const std::vector<MachineItem>& items, const AuthoritativePostLayoutControlFlow& flow) {
  std::map<std::size_t,int> fixed;
  if (std::none_of(items.begin(), items.end(), [](const auto& i) { return i.formal_opcode.has_value(); }))
    return fixed;
  const auto addresses = exchange_physical_addresses(items);
  std::vector<std::size_t> at;
  std::map<std::string,int> labels;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (items[i].kind == MachineItemKind::Label) labels.emplace(items[i].name, addresses[i]);
    else at.push_back(i);
  }
  std::vector<std::size_t> pending;
  const auto pin = [&](int pc) {
    if (pc < 0 || static_cast<std::size_t>(pc) >= at.size()) return false;
    const auto i = at[static_cast<std::size_t>(pc)];
    if (fixed.emplace(i, pc).second) pending.push_back(i);
    return true;
  };
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto formal = items[i].formal_opcode;
    if (!formal) continue;
    if (items[i].kind != MachineItemKind::Address || *formal < 0 || *formal > 255) return std::nullopt;
    const auto* label = std::get_if<std::string>(&items[i].target);
    const auto pc = formal_address_info(*formal, flow.address_space_model).actual;
    if (!label || !labels.contains(*label) || labels.at(*label) != pc ||
        !pin(pc) || !pin(addresses[i]) || !pin(addresses[i] - 1)) return std::nullopt;
  }
  for (const auto& s : flow.execution_states) {
    if (has_noncanonical_post_layout_counter(s, flow.address_space_model)) {
      if (!pin(s.address)) return std::nullopt;
      if (s.operand_item_index && !pin(addresses.at(*s.operand_item_index))) return std::nullopt;
    }
    for (const auto frame : s.formal_return_stack) {
      if (!frame) continue;
      const auto target = formal_address_info(*frame, flow.address_space_model);
      if ((target.kind != FormalAddressKind::Official ||
           *frame != official_address_to_opcode(target.actual, flow.address_space_model)) &&
          !pin(target.actual)) return std::nullopt;
    }
  }
  // An operand in a pinned window may itself be fetched as an opcode. Keep
  // its encoded destination fixed even when the ordinary CFG could retarget it.
  while (!pending.empty()) {
    const auto i = pending.back();
    pending.pop_back();
    if (items[i].kind != MachineItemKind::Address) continue;
    const auto* label = std::get_if<std::string>(&items[i].target);
    if (!label || !labels.contains(*label) || !pin(labels.at(*label))) return std::nullopt;
  }
  return fixed;
}
} // namespace

std::vector<PassResult> conditional_region_exchange_candidates(
    const std::vector<IrOp>& ops, const PassContext& context,
    const PostLayoutControlFlowOptions& control_options,
    std::size_t maximum_candidates) {
  std::vector<PassResult> result;
  if (maximum_candidates == 0 || !symbolic(ops, true, true) ||
      control_options.address_space_model != flow_options(context).address_space_model)
    return result;
  const auto parts = components(ops);
  if (parts.size() < 2U || parts.size() > 24U) return result;
  std::map<std::string, std::size_t> labels;
  for (std::size_t i = 0; i < ops.size(); ++i)
    if (ops[i].kind == IrKind::Label && !labels.emplace(ops[i].name, i).second)
      return result;
  const auto input = lower_ir_to_machine(ops);
  const auto input_flow = build_post_layout_control_flow(input, control_options);
  if (!input_flow.proved) return result;
  const auto old_machine = machine_indexes(ops);
  const auto fixed = exchange_formal_footprint(input, input_flow);
  if (!fixed) return result;
  for (std::size_t part = 0; part < parts.size(); ++part) {
    for (std::size_t source = parts[part].begin; source < parts[part].end; ++source) {
      const auto& condition = ops[source];
      if (condition.kind != IrKind::CondJump || condition.meta.manual_interaction ||
          fixed->contains(old_machine[source]) || fixed->contains(old_machine[source] + 1U) ||
          source + 1U == parts[part].end)
        continue;
      int inverse = -1;
      std::string predicate;
      switch (condition.opcode) {
      case 0x57: inverse = 0x5e; predicate = "==0"; break;
      case 0x5e: inverse = 0x57; predicate = "!=0"; break;
      case 0x59: inverse = 0x5c; predicate = "<0"; break;
      case 0x5c: inverse = 0x59; predicate = ">=0"; break;
      default: continue;
      }
      const auto* target = std::get_if<std::string>(&condition.target);
      if (!target || !labels.contains(*target)) continue;
      auto cut = labels.at(*target);
      while (cut > 0 && ops[cut - 1U].kind == IrKind::Label) --cut;
      const auto found = std::find_if(parts.begin(), parts.end(),
          [&](const auto& candidate) { return candidate.begin == cut; });
      if (found == parts.end()) continue;
      const auto other = static_cast<std::size_t>(found - parts.begin());
      if (other == 0 || other == part || found->cells == 0) continue;
      // Manual protocols stay anchored in their original physical component.
      const auto manual = [&](std::size_t begin, std::size_t end) {
        return std::any_of(ops.begin() + static_cast<std::ptrdiff_t>(begin),
                           ops.begin() + static_cast<std::ptrdiff_t>(end),
            [](const auto& op) { return op.meta.manual_interaction.has_value(); });
      };
      if (manual(source + 1U, parts[part].end) ||
          manual(parts[other].begin, parts[other].end) ||
          !prove_post_layout_direct_conditional_inversion_effects(
              input, input_flow, old_machine[source]))
        continue;

      std::string continuation = "__conditional_region_" + std::to_string(source);
      while (labels.contains(continuation)) continuation += '_';
      auto flipped = condition;
      flipped.opcode = inverse;
      flipped.condition = predicate;
      flipped.target = continuation;
      flipped.meta.mnemonic = opcode_by_code(inverse).name;
      std::vector<IrOp> rewritten;
      std::vector<std::size_t> mapping(ops.size(), ops.size());
      const auto append = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
          mapping[i] = rewritten.size();
          rewritten.push_back(i == source ? flipped : ops[i]);
        }
      };
      for (std::size_t current = 0; current < parts.size(); ++current) {
        if (current == part) {
          append(parts[part].begin, source + 1U);
          append(parts[other].begin, parts[other].end);
        } else if (current == other) {
          IrOp label;
          label.kind = IrKind::Label;
          label.name = continuation;
          rewritten.push_back(std::move(label));
          append(source + 1U, parts[part].end);
        } else {
          append(parts[current].begin, parts[current].end);
        }
      }
      const auto output = lower_ir_to_machine(rewritten);
      const auto new_machine = machine_indexes(rewritten);
      std::vector<std::optional<std::size_t>> item_mapping(input.size());
      for (std::size_t i = 0; i < ops.size(); ++i) {
        const auto count = ops[i].kind == IrKind::Label ? 1U
            : static_cast<std::size_t>(cells_per_op(ops[i]));
        for (std::size_t cell = 0; cell < count; ++cell)
          item_mapping[old_machine[i] + cell] = new_machine[mapping[i]] + cell;
      }
      PostLayoutExecutionRelocationOptions transport;
      transport.inverted_direct_conditional_items.push_back(old_machine[source]);
      if (!fixed->empty()) {
        const auto addresses = exchange_physical_addresses(output);
        if (std::any_of(fixed->begin(), fixed->end(), [&](const auto& entry) {
              const auto moved = item_mapping.at(entry.first);
              return !moved || addresses.at(*moved) != entry.second;
            })) continue;
      }
      if (!prove_post_layout_execution_relocation(
              input, output, input_flow,
              build_post_layout_control_flow(output, control_options),
              item_mapping, transport).proved)
        continue;
      result.push_back({.ops = std::move(rewritten), .applied = 1,
          .optimizations = {{"conditional-region-exchange",
              "Exchanged a complementary direct condition's closed arms without adding "
              "cells; proved labelled edge polarity, all return contexts, numeric-entry "
              "and X2 convergence. Placement and selector bindings remain joint obligations."}}});
      if (result.size() == maximum_candidates) return result;
    }
  }
  return result;
}


std::vector<DeferredIndirectConditionalRegionExchange>
indirect_conditional_region_exchange_candidates(
    const std::vector<IrOp>& ops, const std::vector<PreloadReport>& preloads,
    const std::map<std::string, int>& encoded_targets, const PassContext& context,
    const PostLayoutControlFlowOptions& control_options, std::size_t maximum_candidates) {
  std::vector<DeferredIndirectConditionalRegionExchange> result;
  if (maximum_candidates == 0 || !symbolic(ops, true) ||
      control_options.address_space_model != flow_options(context).address_space_model) return result;
  const auto parts = components(ops);
  if (parts.size() < 2U || parts.size() > 24U) return result;
  std::map<std::string, std::size_t> labels;
  std::map<std::string, const PreloadReport*> words;
  for (std::size_t i = 0; i < ops.size(); ++i)
    if (ops[i].kind == IrKind::Label && !labels.emplace(ops[i].name, i).second) return result;
  for (const auto& word : preloads)
    if (!words.emplace(word.register_name, &word).second) return result;
  const auto input = lower_ir_to_machine(ops);
  const auto flow = build_post_layout_control_flow(input, control_options);
  if (!flow.proved) return result;
  const auto old_machine = machine_indexes(ops);
  for (std::size_t part = 0; part < parts.size(); ++part) {
    for (std::size_t source = parts[part].begin; source < parts[part].end; ++source) {
      const auto& condition = ops[source];
      const int family = condition.opcode & 0xf0, reg = condition.opcode & 15;
      const int inverse = family == 0x70 ? 0xe0 : family == 0xe0 ? 0x70 :
                          family == 0x90 ? 0xc0 : family == 0xc0 ? 0x90 : -1;
      if (condition.kind != IrKind::IndirectCondJump || inverse < 0 || reg < 7 || reg > 14 ||
          condition.meta.manual_interaction || source + 1U == parts[part].end ||
          !condition.meta.indirect_flow_targets || condition.meta.indirect_flow_targets->size() != 1U)
        continue;
      const auto* target = std::get_if<std::string>(&condition.meta.indirect_flow_targets->front());
      const std::string name(1, "0123456789abcde"[reg]);
      if (!target || !labels.contains(*target) || !encoded_targets.contains(*target) || !words.contains(name)) continue;
      // A second consumer would still need the original destination. Do not
      // silently reassign the meaning of its delivered address word.
      bool sole = true;
      for (std::size_t i = 0; i < input.size(); ++i)
        if (i != old_machine[source] && input[i].kind == MachineItemKind::Op &&
            input[i].indirect_flow_targets && (input[i].opcode & 15) == reg) sole = false;
      if (!sole) continue;
      const auto& word = *words.at(name);
      const int origin = encoded_targets.at(*target);
      const auto decoded = evaluate_indirect_address(name, word.value, IndirectOperationKind::Flow,
                                                      control_options.address_space_model);
      if (!decoded || !decoded->formal_address || decoded->formal_address->kind != FormalAddressKind::Official ||
          decoded->actual_flow_target != std::optional<int>{origin} ||
          !indirect_writeback_preserves_literal_word(*decoded, word.value)) continue;
      bool flexible = false;
      for (const int probe : {1, 2, 0})
        if (probe != origin && rebind_stable_preloaded_indirect_flow_selector(
            input, word, flow, origin, probe, control_options.address_space_model, &preloads)) {
          flexible = true; break;
        }
      if (!flexible) continue;
      auto cut = labels.at(*target);
      while (cut > 0 && ops[cut - 1U].kind == IrKind::Label) --cut;
      const auto found = std::find_if(parts.begin(), parts.end(),
          [&](const auto& candidate) { return candidate.begin == cut; });
      if (found == parts.end()) continue;
      const auto other = static_cast<std::size_t>(found - parts.begin());
      if (other == 0 || other == part || found->cells == 0) continue;
      const auto manual = [&](std::size_t begin, std::size_t end) {
        return std::any_of(ops.begin() + static_cast<std::ptrdiff_t>(begin),
                           ops.begin() + static_cast<std::ptrdiff_t>(end),
            [](const auto& op) { return op.meta.manual_interaction.has_value(); });
      };
      if (manual(source + 1U, parts[part].end) || manual(parts[other].begin, parts[other].end)) continue;
      std::string continuation = "__indirect_conditional_region_" + std::to_string(source);
      while (labels.contains(continuation)) continuation += '_';
      auto flipped = condition;
      flipped.opcode = inverse + reg;
      flipped.condition = inverse == 0xe0 ? "==0" : inverse == 0x70 ? "!=0" :
                          inverse == 0xc0 ? "<0" : ">=0";
      flipped.meta.mnemonic = opcode_by_code(flipped.opcode).name;
      flipped.meta.indirect_flow_targets = std::vector<IrTarget>{continuation};
      std::vector<IrOp> rewritten;
      std::vector<std::size_t> mapping(ops.size(), ops.size());
      const auto append = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
          mapping[i] = rewritten.size(); rewritten.push_back(i == source ? flipped : ops[i]);
        }
      };
      for (std::size_t current = 0; current < parts.size(); ++current) {
        if (current == part) {
          append(parts[part].begin, source + 1U); append(parts[other].begin, parts[other].end);
        } else if (current == other) {
          IrOp label; label.kind = IrKind::Label; label.name = continuation;
          rewritten.push_back(std::move(label)); append(source + 1U, parts[part].end);
        } else append(parts[current].begin, parts[current].end);
      }
      const auto output = lower_ir_to_machine(rewritten);
      const auto new_machine = machine_indexes(rewritten);
      std::vector<std::optional<std::size_t>> item_mapping(input.size());
      for (std::size_t i = 0; i < ops.size(); ++i) {
        const auto count = ops[i].kind == IrKind::Label ? 1U : static_cast<std::size_t>(cells_per_op(ops[i]));
        for (std::size_t cell = 0; cell < count; ++cell)
          item_mapping[old_machine[i] + cell] = new_machine[mapping[i]] + cell;
      }
      PostLayoutExecutionRelocationOptions transport;
      transport.inverted_indirect_conditional_items.push_back(old_machine[source]);
      if (!prove_post_layout_execution_relocation(input, output, flow,
          build_post_layout_control_flow(output, control_options), item_mapping, transport).proved) continue;
      result.push_back({.transformation = {.ops = std::move(rewritten), .applied = 1,
          .optimizations = {{"indirect-conditional-region-exchange",
              "Exchanged complementary nonmutating indirect arms without adding cells; "
              "proved canonical entries, stack-preserving edge polarity and all return contexts. "
              "Preserved data/write-back permission; final selector binding remains mandatory."}}},
          .encoded_target_origins = {{continuation, origin}}});
      if (result.size() == maximum_candidates) return result;
    }
  }
  return result;
}

static std::vector<PassResult> stable_target_split_bridge_candidates_impl(
    const std::vector<IrOp>& ops, const std::vector<PreloadReport>& preloads,
    const std::map<std::string, int>& encoded_targets,
    const PassContext& context, const PostLayoutControlFlowOptions& control_options,
    std::size_t maximum_candidates, bool allow_deferred) {
  std::vector<PassResult> result;
  if (maximum_candidates == 0 || !symbolic(ops, true) ||
      control_options.address_space_model != flow_options(context).address_space_model)
    return result;
  const auto input = lower_ir_to_machine(ops);
  const auto flow = build_post_layout_control_flow(input, control_options);
  if (!flow.proved)
    return result;
  std::map<std::string, const PreloadReport*> values;
  for (const auto& preload : preloads)
    if (!values.emplace(preload.register_name, &preload).second)
      return result;
  std::map<std::string, std::size_t> labels;
  for (std::size_t i = 0; i < input.size(); ++i)
    if (input[i].kind == MachineItemKind::Label && !labels.emplace(input[i].name, i).second)
      return result;

  std::set<std::pair<int, std::size_t>> visited;
  for (const auto& [source, destinations] : flow.indirect_flow_targets) {
    const auto& consumer = input[source];
    const int reg = consumer.opcode & 15;
    if (reg < 7 || reg > 14 || destinations.size() != 1U ||
        !consumer.indirect_flow_targets || consumer.indirect_flow_targets->size() != 1U ||
        std::find(consumer.roles.begin(), consumer.roles.end(),
                  "late-decimal-selector-consumer") != consumer.roles.end())
      continue;
    const auto* label = std::get_if<std::string>(&consumer.indirect_flow_targets->front());
    const std::string name(1, "0123456789abcde"[reg]);
    if (!label || !labels.contains(*label) || !encoded_targets.contains(*label) ||
        !values.contains(name))
      continue;
    const auto& preload = *values.at(name);
    const auto decoded = evaluate_indirect_address(
        name, std::string_view(preload.value), IndirectOperationKind::Flow,
        control_options.address_space_model);
    if (!decoded || !decoded->formal_address ||
        decoded->formal_address->kind != FormalAddressKind::Official ||
        !indirect_writeback_preserves_literal_word(*decoded, preload.value) ||
        !(rebind_stable_preloaded_indirect_flow_selector(
            input, preload, flow, encoded_targets.at(*label), encoded_targets.at(*label),
            control_options.address_space_model) ||
          (allow_deferred && mkpro::core::detail::joint_literal_word(preload) &&
           decoded->actual_flow_target == std::optional{encoded_targets.at(*label)} &&
           prove_post_layout_input_boundaries(input, flow).proved &&
           std::none_of(input.begin(), input.end(), [&](const auto& op) {
             if (op.raw) return true;
             if (op.kind != MachineItemKind::Op) return false;
             if (op.opcode == 0x40 + reg) return true;
             if ((op.opcode & 0xf0) != 0xb0) return false;
             const auto at = static_cast<std::size_t>(&op - input.data());
             const auto found = flow.indirect_memory_targets.find(at);
             return found == flow.indirect_memory_targets.end() ||
                 std::find(found->second.begin(), found->second.end(), reg) != found->second.end();
           }))))
      continue;
    const auto& jump_effect = opcode_by_code(0x80 + reg);
    if (jump_effect.stack_effect != StackEffect::Preserves ||
        jump_effect.x2_effect != X2Effect::Preserves)
      continue;
    auto cut = labels.at(*label);
    while (cut > 0 && input[cut - 1U].kind == MachineItemKind::Label) --cut;
    auto target = cut;
    while (target < input.size() && input[target].kind == MachineItemKind::Label) ++target;
    if (cut == 0 || target == input.size() ||
        !visited.emplace(reg, target).second || input[target].manual_interaction ||
        input[cut - 1U].kind != MachineItemKind::Op ||
        input[cut - 1U].manual_interaction)
      continue;
    const auto& previous = input[cut - 1U];
    if (previous.opcode == 0x50 || previous.opcode == 0x29 ||
        previous.opcode == 0x51 || previous.opcode == 0x52 ||
        previous.opcode == 0x53 || (previous.opcode & 0xf0) == 0x80 ||
        (previous.opcode & 0xf0) == 0xa0)
      continue;
    bool fallthrough = false;
    for (std::size_t state = 0; state < flow.execution_states.size(); ++state) {
      if (flow.execution_states[state].item_index == cut - 1U)
        for (const auto& edge : flow.execution_edges[state])
          fallthrough = fallthrough ||
              (edge.kind == PostLayoutExecutionEdgeKind::Fallthrough &&
               flow.execution_states[edge.target_state].item_index == target);
    }
    if (!fallthrough)
      continue;

    // First prove a transparent direct bridge in reverse: only that added
    // jump is bypassed. External entries and every return frame still map to
    // the original command, not to a newly manufactured continuation.
    auto direct = input;
    direct.insert(direct.begin() + static_cast<std::ptrdiff_t>(cut),
                  {MachineItem::op(0x51, opcode_by_code(0x51).name),
                   MachineItem::address(*label)});
    const auto direct_flow = build_post_layout_control_flow(direct, control_options);
    const auto lift = analyze_post_layout_automatic_entry_lift(direct, direct_flow, 100000);
    bool closed_entry = lift.has_value();
    if (lift)
      for (std::size_t state = 0; state < direct_flow.execution_states.size(); ++state)
        if (direct_flow.execution_states[state].item_index == cut)
          closed_entry = closed_entry && (*lift)[state];
    // Other entries bypass the bridge. Their number-entry state must not
    // reject this cut, nor supply a certificate for the fallthrough path.
    if (!closed_entry)
      continue;
    std::vector<std::optional<std::size_t>> back(direct.size());
    for (std::size_t i = 0; i < input.size(); ++i) back[i < cut ? i : i + 2U] = i;
    PostLayoutExecutionRelocationOptions bypass;
    bypass.allow_bypassed_direct_jumps = true;
    if (!prove_post_layout_execution_relocation(
            direct, input, direct_flow, flow, back, bypass).proved)
      continue;

    auto indirect = input;
    auto bridge = MachineItem::op(0x80 + reg, jump_effect.name);
    bridge.indirect_flow_targets = std::vector<IrTarget>{*label};
    indirect.insert(indirect.begin() + static_cast<std::ptrdiff_t>(cut), std::move(bridge));
    const auto indirect_flow = build_post_layout_control_flow(indirect, control_options);
    std::vector<std::optional<std::size_t>> forward(direct.size());
    for (std::size_t i = 0; i < direct.size(); ++i)
      if (i != cut + 1U) forward[i] = i <= cut ? i : i - 1U;
    PostLayoutExecutionRelocationOptions convert;
    convert.direct_to_indirect_flow_items.push_back(cut);
    if (!prove_post_layout_execution_relocation(
            direct, indirect, direct_flow, indirect_flow, forward, convert).proved)
      continue;
    result.push_back({.ops = raise_machine_to_ir(
                          indirect, effective_optimizer_feature_profile(context.options)),
        .applied = 1,
        .optimizations = {{"stable-target-region-split",
            "Split a fallthrough chain with one stable-selector jump; proved exact "
            "word writeback, closed numeric entry, stack/X2 and labelled return-context "
            "transport. The extra cell is a deferred layout cost, not a saving."}}});
    if (result.size() == maximum_candidates)
      break;
  }
  return result;
}

std::vector<PassResult> stable_target_split_bridge_candidates(
    const std::vector<IrOp>& ops, const std::vector<PreloadReport>& preloads,
    const std::map<std::string, int>& encoded_targets,
    const PassContext& context, const PostLayoutControlFlowOptions& control_options,
    std::size_t maximum_candidates) {
  return stable_target_split_bridge_candidates_impl(
      ops, preloads, encoded_targets, context, control_options, maximum_candidates, false);
}

std::vector<PassResult> deferred_stable_target_split_bridge_candidates(
    const std::vector<IrOp>& ops, const std::vector<PreloadReport>& preloads,
    const std::map<std::string, int>& encoded_targets,
    const PassContext& context, const PostLayoutControlFlowOptions& control_options,
    std::size_t maximum_candidates) {
  return stable_target_split_bridge_candidates_impl(
      ops, preloads, encoded_targets, context, control_options, maximum_candidates, true);
}

static PassResult semantic_region_folding_impl(
    const std::vector<IrOp>& ops, const PassContext& context,
    const PostLayoutControlFlowOptions* control_options, bool defer_layout) {
  const auto unchanged = [&] { return PassResult{.ops = ops}; };
  if (!symbolic(ops, defer_layout))
    return unchanged();
  const auto parts = components(ops);
  if (parts.size() < 3U)
    return unchanged();
  const std::size_t none = ops.size();
  std::vector<std::size_t> executable;
  std::vector<std::size_t> next(ops.size() + 1U, none);
  for (std::size_t i = ops.size(); i > 0U; --i)
    next[i - 1U] = ops[i - 1U].kind == IrKind::Label ? next[i] : i - 1U;
  std::map<std::string, std::size_t> labels;
  for (std::size_t i = 0; i < ops.size(); ++i) {
    if (ops[i].kind == IrKind::Label) {
      if (!labels.emplace(ops[i].name, next[i]).second)
        return unchanged();
    } else {
      executable.push_back(i);
    }
  }
  std::vector<std::vector<std::size_t>> successors(ops.size());
  for (const auto i : executable) {
    const auto& op = ops[i];
    const bool direct = op.kind == IrKind::Call || op.kind == IrKind::Jump ||
                        op.kind == IrKind::CondJump || op.kind == IrKind::Loop;
    if (direct) {
      const auto& label = std::get<std::string>(op.target);
      if (!labels.contains(label) || labels.at(label) == none)
        return unchanged();
      successors[i].push_back(labels.at(label));
    }
    if (op.meta.indirect_flow_targets)
      for (const auto& target : *op.meta.indirect_flow_targets) {
        const auto& label = std::get<std::string>(target);
        if (!labels.contains(label) || labels.at(label) == none)
          return unchanged();
        successors[i].push_back(labels.at(label));
      }
    if (!ends_chain(op) && next[i + 1U] != none)
      successors[i].push_back(next[i + 1U]);
  }
  // Greatest fixed point of effect-labelled, ordered successor equivalence.
  // Calls include both the callee and the exact continuation; returns are
  // transported later through the authoritative matched-context graph.
  std::vector<std::size_t> classes(ops.size(), 0);
  std::size_t work = 0;
  for (std::size_t round = 0; round <= executable.size(); ++round) {
    std::vector<std::size_t> representatives;
    auto refined = classes;
    for (const auto i : executable) {
      bool found = false;
      for (const auto representative : representatives) {
        if (++work > 1000000U)
          return unchanged();
        if (observation(ops[i]) || observation(ops[representative]) ||
            classes[i] != classes[representative] ||
            effect_fields(ops[i]) != effect_fields(ops[representative]) ||
            successors[i].size() != successors[representative].size())
          continue;
        bool same = true;
        for (std::size_t edge = 0; edge < successors[i].size(); ++edge)
          same = same && classes[successors[i][edge]] == classes[successors[representative][edge]];
        if (same) {
          refined[i] = refined[representative];
          found = true;
          break;
        }
      }
      if (!found) {
        refined[i] = representatives.size();
        representatives.push_back(i);
      }
    }
    if (refined == classes)
      break;
    classes = std::move(refined);
  }
  std::vector<std::vector<std::size_t>> commands(parts.size());
  for (std::size_t part = 0; part < parts.size(); ++part)
    for (std::size_t i = parts[part].begin; i < parts[part].end; ++i)
      if (ops[i].kind != IrKind::Label)
        commands[part].push_back(i);
  std::vector<std::size_t> representative(parts.size());
  std::vector<std::size_t> representative_offset(parts.size(),0);
  std::iota(representative.begin(),representative.end(),0U);
  std::vector<std::size_t> order(parts.size());
  std::iota(order.begin(),order.end(),0U);
  if (defer_layout)
    std::stable_sort(order.begin(),order.end(),[&](std::size_t a,std::size_t b){
      return commands[a].size()>commands[b].size();
    });
  int saved=0;
  for (const auto part: order) {
    if (part==0 || commands[part].empty() ||
        std::any_of(commands[part].begin(),commands[part].end(),
                    [&](std::size_t i){return observation(ops[i]);})) continue;
    for (const auto keep: order) {
      if (keep==part || (!defer_layout && keep==0) || representative[keep]!=keep ||
          (!defer_layout && commands[keep].size()!=commands[part].size()) ||
          commands[keep].size()<commands[part].size() ||
          (commands[keep].size()==commands[part].size() && keep>part)) continue;
      const auto offset=commands[keep].size()-commands[part].size();
      bool same=true;
      for (std::size_t k=0;k<commands[part].size();++k)
        same=same && classes[commands[part][k]]==classes[commands[keep][offset+k]];
      if (same) {
        representative[part]=keep;
        representative_offset[part]=offset;
        saved+=parts[part].cells;
        break;
      }
    }
  }
  if (saved == 0)
    return unchanged();
  std::vector<std::size_t> canonical(ops.size());
  std::iota(canonical.begin(), canonical.end(), 0U);
  std::map<std::size_t, std::vector<std::size_t>> aliases;
  std::map<std::size_t, std::vector<std::uint64_t>> origins;
  for (std::size_t part = 0; part < parts.size(); ++part) {
    const auto keep = representative[part];
    if (keep == part)
      continue;
    std::size_t command = representative_offset[part];
    for (std::size_t i = parts[part].begin; i < parts[part].end; ++i) {
      if (command >= commands[keep].size())
        return unchanged();
      const auto at = commands[keep][command];
      canonical[i] = at;
      if (ops[i].kind == IrKind::Label) {
        aliases[at].push_back(i);
      } else {
        auto& merged = origins[at];
        merged.insert(merged.end(), ops[i].meta.semantic_call_origins.begin(),
                      ops[i].meta.semantic_call_origins.end());
        ++command;
      }
    }
  }
  std::vector<IrOp> rewritten;
  std::vector<std::size_t> mapping(ops.size(), none);
  for (std::size_t part = 0; part < parts.size(); ++part) {
    if (representative[part] != part)
      continue;
    for (std::size_t i = parts[part].begin; i < parts[part].end; ++i) {
      for (const auto alias : aliases[i]) {
        mapping[alias] = rewritten.size();
        rewritten.push_back(ops[alias]);
      }
      mapping[i] = rewritten.size();
      auto op = ops[i];
      if (op.meta.indirect_flow_targets) {
        std::set<std::size_t> target_commands;
        std::vector<IrTarget> targets;
        for (const auto& target : *op.meta.indirect_flow_targets) {
          const auto& label=std::get<std::string>(target);
          const auto command=labels.find(label);
          if (command==labels.end() || command->second==none) return unchanged();
          if (target_commands.insert(canonical[command->second]).second) targets.push_back(target);
        }
        op.meta.indirect_flow_targets=std::move(targets);
      }

      auto& merged = op.meta.semantic_call_origins;
      merged.insert(merged.end(), origins[i].begin(), origins[i].end());
      std::sort(merged.begin(), merged.end());
      merged.erase(std::unique(merged.begin(), merged.end()), merged.end());
      rewritten.push_back(std::move(op));
    }
  }
  for (std::size_t i = 0; i < ops.size(); ++i)
    if (mapping[i] == none)
      mapping[i] = mapping[canonical[i]];
  if ((!defer_layout && !fixed_indirect_targets(ops, rewritten)) ||
      !relocated(ops, rewritten, mapping, context, control_options,defer_layout))
    return unchanged();
  return PassResult{.ops = std::move(rewritten), .applied = 1,
      .optimizations = {{.name = "semantic-multi-entry-region-folding",
          .detail = "Merged effect-bisimilar CFG regions and eligible interior tails, retaining every labelled entry, "
                    "matched return context and call provenance; identical executed opcodes "
                    "preserve stack/X1/X2. Removed " + std::to_string(saved) + " cells."}}};
}

PassResult semantic_region_folding(const std::vector<IrOp>& ops,
                                   const PassContext& context) {
  return semantic_region_folding_impl(ops, context, nullptr, false);
}

PassResult semantic_region_folding_with_deferred_layout(
    const std::vector<IrOp>& ops, const PassContext& context,
    const PostLayoutControlFlowOptions& control_options) {
  return semantic_region_folding_impl(ops, context, &control_options, true);
}

std::vector<RegisterWebRecoloringRequest> semantic_region_register_requests(
    const std::vector<IrOp>& ops, bool preserve_compiler_selector_charges) {
  std::vector<RegisterWebRecoloringRequest> result;
  if (!symbolic(ops, preserve_compiler_selector_charges))
    return result;
  const auto parts = components(ops);
  std::vector<std::vector<std::size_t>> commands(parts.size());
  for (std::size_t part = 1; part < parts.size(); ++part)
    for (std::size_t i = parts[part].begin; i < parts[part].end; ++i)
      if (ops[i].kind != IrKind::Label)
        commands[part].push_back(i);
  for (std::size_t left = 1; left < parts.size(); ++left) {
    for (std::size_t right = left + 1U; right < parts.size(); ++right) {
      if (commands[left].size() < 2U || commands[left].size() != commands[right].size())
        continue;
      RegisterWebRecoloringRequest request;
      bool compatible = true;
      for (std::size_t at = 0; at < commands[left].size(); ++at) {
        const auto a_index = commands[left][at];
        const auto b_index = commands[right][at];
        auto a = ops[a_index];
        auto b = ops[b_index];
        if (a.kind == b.kind && (a.kind == IrKind::Store || a.kind == IrKind::Recall)) {
          if (a.register_name != b.register_name)
            request.emplace_back(a_index, b_index);
          a.register_name.clear();
          b.register_name.clear();
          a.opcode &= 0xf0;
          b.opcode &= 0xf0;
        }
        compatible = compatible && !observation(a) && !observation(b) &&
                     effect_fields(a) == effect_fields(b);
      }
      if (compatible && !request.empty()) {
        result.push_back(std::move(request));
        if (result.size() == 6U)
          return result;
      }
    }
  }
  return result;
}


std::vector<RegisterWebRecoloringRequest> semantic_region_tail_register_requests(
    const std::vector<IrOp>& ops, bool preserve_compiler_selector_charges) {
  std::vector<RegisterWebRecoloringRequest> result;
  if (!symbolic(ops,preserve_compiler_selector_charges)) return result;
  const auto parts=components(ops);
  if (parts.size()>24U) return result;
  std::vector<std::vector<std::size_t>> commands(parts.size());
  for (std::size_t part=0;part<parts.size();++part)
    for (std::size_t i=parts[part].begin;i<parts[part].end;++i)
      if (ops[i].kind!=IrKind::Label) commands[part].push_back(i);
  std::vector<std::size_t> order(parts.size());
  std::iota(order.begin(),order.end(),0U);
  std::stable_sort(order.begin(),order.end(),[&](std::size_t a,std::size_t b){
    return commands[a].size()>commands[b].size();
  });
  std::size_t work=0;
  for (const auto part:order) {
    if (part==0 || commands[part].size()<2U) continue;
    for (const auto keep:order) {
      if (commands[keep].size()<=commands[part].size()) continue;
      const auto offset=commands[keep].size()-commands[part].size();
      RegisterWebRecoloringRequest request;
      bool compatible=true;
      for (std::size_t k=0;k<commands[part].size();++k) {
        if (++work>10000U) return result;
        const auto a_index=commands[part][k], b_index=commands[keep][offset+k];
        auto a=ops[a_index],b=ops[b_index];
        if (a.kind==b.kind && (a.kind==IrKind::Store || a.kind==IrKind::Recall)) {
          if (a.register_name!=b.register_name) request.emplace_back(a_index,b_index);
          a.register_name.clear(); b.register_name.clear();
          a.opcode &=0xf0; b.opcode &=0xf0;
        }
        if (observation(a) || observation(b) || effect_fields(a)!=effect_fields(b)) {
          compatible=false; break;
        }
      }
      if (compatible && !request.empty()) {
        result.push_back(std::move(request));
        if (result.size()==6U) return result;
      }
    }
  }
  return result;
}

IrPass semantic_region_folding_pass() {
  return {.name = "semantic-multi-entry-region-folding", .run = semantic_region_folding,
          .layout_safe = false};
}

} // namespace mkpro::core::passes

namespace mkpro::core::passes {
PassResult distribute_constant_call_prefix(const std::vector<IrOp>& ops,
    const PassContext& context,const PostLayoutControlFlowOptions& control_options) {
  const auto unchanged=[&]{return PassResult{.ops=ops};};
  if (!symbolic(ops, true) || control_options.address_space_model !=
      flow_options(context).address_space_model) return unchanged();
  const auto input=lower_ir_to_machine(ops);
  const auto flow=build_post_layout_control_flow(input,control_options);
  if(!flow.proved) return unchanged();
  const auto lift=analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(input,flow,100000);
  if(!lift) return unchanged();
  const auto machine=machine_indexes(ops);
  std::map<std::string,std::size_t> labels;
  for(std::size_t i=0;i<ops.size();++i) if(ops[i].kind==IrKind::Label)
    if(!labels.emplace(ops[i].name,i).second) return unchanged();
  std::vector<std::vector<std::size_t>> predecessors(flow.execution_states.size());
  for(std::size_t s=0;s<flow.execution_states.size();++s)
    for(const auto n:flow.execution_successors[s]) predecessors[n].push_back(s);
  for(std::size_t call=0;call<ops.size();++call) {
    const auto& command=ops[call];
    std::optional<std::string> selected;
    if(command.kind==IrKind::Call && std::holds_alternative<std::string>(command.target)) selected=std::get<std::string>(command.target);
    else if(command.kind==IrKind::IndirectCall && command.opcode>=0xa7 && command.opcode<=0xae && command.meta.indirect_flow_targets && command.meta.indirect_flow_targets->size()==1U && !command.meta.indirect_flow_formal_targets && std::holds_alternative<std::string>(command.meta.indirect_flow_targets->front())) selected=std::get<std::string>(command.meta.indirect_flow_targets->front());
    const auto* target=selected?&*selected:nullptr;
    if(!target || !labels.contains(*target) ||
       command.meta.raw || command.meta.manual_interaction || command.target_meta.formal_opcode)
      continue;
    auto first=labels.at(*target);
    while(first<ops.size() && ops[first].kind==IrKind::Label) ++first;
    if(first==ops.size() || first==0 || ops[first].kind!=IrKind::Plain ||
       ops[first].opcode<1 || ops[first].opcode>9) continue;

    auto prefix_label=first;
    while(prefix_label>0 && ops[prefix_label-1U].kind==IrKind::Label) --prefix_label;
    if(prefix_label==0 || !ends_chain(ops[prefix_label-1U])) {continue;}
    auto end=first;
    for(;end<ops.size() && end-first<8U;++end) {
      const auto& digit=ops[end];
      if(digit.kind!=IrKind::Plain || digit.opcode<0 || digit.opcode>9 ||
         digit.meta.raw || digit.meta.manual_interaction || digit.meta.indirect_flow_targets ||
         digit.meta.indirect_memory_targets || digit.meta.logical_register_analysis ||
         digit.procedure_boundary || !digit.meta.semantic_call_origins.empty()) break;
    }
    if(end==first || end==ops.size()) {continue;}
    std::optional<std::size_t> tail_jump;
    std::string body_label;std::size_t body=0;
    if(ops[end].kind==IrKind::Label) {body_label=ops[end].name;body=end;}
    else if(ops[end].kind==IrKind::Jump && !ops[end].meta.raw && !ops[end].meta.manual_interaction && !ops[end].target_meta.formal_opcode && std::holds_alternative<std::string>(ops[end].target) && labels.contains(std::get<std::string>(ops[end].target))) {
      tail_jump=end;body_label=std::get<std::string>(ops[end].target);body=labels.at(body_label);
    } else continue;
    while(body<ops.size() && ops[body].kind==IrKind::Label) ++body;
    if(command.kind==IrKind::IndirectCall && tail_jump) continue;
    if(body==ops.size() || ops[body].kind!=IrKind::Store || ops[body].meta.raw ||
       ops[body].meta.manual_interaction || ops[body].opcode<0x40 || ops[body].opcode>0x4e)
      {continue;}
    bool reached=false, safe=true;
    for(std::size_t s=0;s<flow.execution_states.size();++s) {
      const auto at=flow.execution_states[s].item_index;
      if(at==machine[call] || at==machine[first]) {
        reached=true; safe=safe && (*lift)[s];
      }
      if(at==machine[first]) {
        safe=safe && !predecessors[s].empty();
        for(const auto p:predecessors[s]) safe=safe && flow.execution_states[p].item_index==machine[call];
      }
    }
    for(const auto& e:flow.external_entries)
      if(e.entry.item_index>=machine[first] && e.entry.item_index<machine[end]) safe=false;
    if(!reached || !safe) {continue;}
    // The only reordered control operation is a direct call. Fresh ordinary
    // digits cannot observe/clobber its return frames, and the retained store
    // closes both number-entry modes before any continuation can observe them.
    std::vector<IrOp> rewritten;
    std::vector<std::size_t> retained_origin;
    for(std::size_t i=0;i<ops.size();++i) {
      if((i>=first && i<end) || tail_jump==i) continue;
      if(i==call) for(std::size_t p=first;p<end;++p) {
        auto digit=ops[p];digit.procedure_name=command.procedure_name;digit.hidden=command.hidden;
        if (p == first) digit.meta.roles.push_back(std::string(kTransportedConstantPrefixRole));
        rewritten.push_back(std::move(digit));retained_origin.push_back(p);
      }
      auto op=ops[i]; if(i==call && command.kind==IrKind::Call) op.target=body_label;
      constexpr std::string_view charge_store="callee-hole charge-entry store; ";
      if(i==call && ops[body].meta.comment && ops[body].meta.comment->starts_with(charge_store)) {
        const auto original=op.meta.comment;
        op.meta.comment="callee-hole charge-entry call; "+ops[body].meta.comment->substr(charge_store.size());
        if(original && !original->empty()) *op.meta.comment+="; "+*original;
      }
      rewritten.push_back(std::move(op));retained_origin.push_back(i);
    }
    const auto output=lower_ir_to_machine(rewritten);
    const auto delivered=build_post_layout_control_flow(output,control_options);
    if(!delivered.proved || delivered.maximum_observed_return_depth!=flow.maximum_observed_return_depth) continue;
    std::vector<IrOp> before_control,after_control;
    std::vector<std::size_t> before_origins,after_origins;
    for(std::size_t i=0;i<ops.size();++i) if(i<first || i>=end) {
      before_control.push_back(ops[i]);before_origins.push_back(i);
    }
    for(std::size_t i=0;i<rewritten.size();++i)
      if(retained_origin[i]<first || retained_origin[i]>=end) {
        after_control.push_back(rewritten[i]);after_origins.push_back(retained_origin[i]);
      }
    const auto old_machine=machine_indexes(before_control);
    const auto new_machine=machine_indexes(after_control);
    std::map<std::size_t,std::size_t> next_origin;
    for(std::size_t i=0;i<after_origins.size();++i) next_origin.emplace(after_origins[i],i);
    const auto a=lower_ir_to_machine(before_control),b=lower_ir_to_machine(after_control);
    std::vector<std::optional<std::size_t>> mapping(a.size());
    for(std::size_t i=0;i<before_control.size();++i) {
      const auto to=next_origin.find(before_origins[i]); if(to==next_origin.end()) {if(tail_jump==before_origins[i])continue;safe=false;break;}
      const auto width=before_control[i].kind==IrKind::Label?1U:static_cast<std::size_t>(cells_per_op(before_control[i]));
      for(std::size_t c=0;c<width;++c) mapping[old_machine[i]+c]=new_machine[to->second]+c;
    }
    const auto proof=prove_post_layout_execution_relocation(a,b,build_post_layout_control_flow(a,control_options),build_post_layout_control_flow(b,control_options),mapping,{.allow_bypassed_direct_jumps=tail_jump.has_value()});
    if(!safe || !proof.proved){continue;}

    return {.ops=std::move(rewritten),.applied=1,
      .optimizations={{"constant-call-prefix-distribution",
        "Moved one exclusively called fresh ordinary constant prefix to its caller; kept the shared entry store, exact matched returns and deferred target identities. The neutral cell distribution competes only after joint layout."}}};
  }
  return unchanged();
}

} // namespace mkpro::core::passes
