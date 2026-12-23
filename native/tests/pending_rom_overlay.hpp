#pragma once

#include "mkpro/compiler.hpp"
#include "mkpro/core/formal_address.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"
#include "mkpro/core/resolved_address.hpp"
#include "mkpro/emulator/mk61.hpp"
#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace mkpro::tests {
// Test loader, not a calculator memory profile. Execute an oversized routine
// in a scratch window of the same stock ROM. Only explicit control transfers to
// relocated commands are rebased. Indirect operands, all arithmetic and all
// live hardware return frames are left to the ROM.
class PendingRomOverlay {
  std::vector<int> main_,worker_;
  std::set<int> outgoing_;
  std::map<int,int> worker_pc_;
  std::set<int> internal_gates_;
  std::map<int,int> gate_to_entry_;
  std::set<int> visible_stops_;
  bool active_=false;
  static void must(bool b,const char* s){if(!b)throw std::runtime_error(s);}
  static int pc(const std::string& p){
    must(p.size()==2,"invalid ROM PC");int tens=p[0]=='-'||p[0]=='A'?10:p[0]-'0';
    must(tens>=0&&tens<=10&&p[1]>='0'&&p[1]<='9',"nondecimal ROM stop");
    return tens*10+p[1]-'0';
  }
  static void go(emulator::MK61& m,int at){
    must(at>=0&&at<=99,"test trampoline target is not keyboard-addressable");
    m.press_sequence({"БП",std::to_string(at/10),std::to_string(at%10),"С/П"});
  }
  // A return address into the relocated page keeps that page active even
  // inside a helper whose code is resident on both pages. Merely comparing
  // the current address with a cut misclassifies nested calls.
  static bool on_worker(const auto& state, int cut) {
    return state.address >= cut ||
        std::any_of(state.return_stack.begin(), state.return_stack.end(),
                    [cut](int pc) { return pc >= cut; });
  }

  struct Pages {
    std::set<int> resident, exits, internal, entries;
    std::map<int, int> gate, location;
    std::map<int, int> main_operands, worker_operands;
    std::set<int> stops;
    int split = -1;
  };

  static bool classify(const CompileResult& r, const core::AuthoritativePostLayoutControlFlow& flow,
                       const std::vector<int>& addresses, int cut, int limit, Pages& p) {
    using Edge = core::PostLayoutExecutionEdgeKind;
    std::map<int, int> direct;
    for (std::size_t s = 0; s < flow.execution_states.size(); ++s) {
      const auto& from = flow.execution_states[s];
      const bool worker = on_worker(from, cut);
      const auto& item = r.items.at(from.item_index);
      if (worker) {
        if (core::has_noncanonical_post_layout_counter(from, flow.address_space_model)) return false;
        if (from.address < cut) p.resident.insert(from.address);
        if (from.operand_item_index && addresses.at(*from.operand_item_index) < cut)
          p.resident.insert(addresses.at(*from.operand_item_index));
        if (item.opcode == 0x50) {
          if (from.address < cut ||
              (item.stop_disposition != StopDisposition::Terminal &&
               item.stop_disposition != StopDisposition::Resumable)) return false;
          p.stops.insert(from.address);
        }
      }
      for (const auto& e : flow.execution_edges[s]) {
        const auto& to = flow.execution_states.at(e.target_state);
        const bool next_worker = on_worker(to, cut);
        if (worker != next_worker) {
          // A page switch may only follow a real transfer. In particular
          // never intercept the middle of input or manufacture a call frame.
          if (e.kind != Edge::DirectTarget && e.kind != Edge::IndirectTarget &&
              e.kind != Edge::Return) return false;
          if (worker) {
            if (to.address < 0 || to.address >= cut || to.address > 99) return false;
            p.exits.insert(to.address);
          } else {
            if (to.address < cut || e.kind == Edge::Return) return false;
            p.entries.insert(to.address);
            // The caller ran on the main page. The ROM has already pushed
            // its physical continuation, even when that continuation is the
            // first relocated instruction. Reserve its slot on the worker
            // exactly as for an indirect entry; never patch a return frame.
            const bool call = item.opcode == 0x53 ||
                              (item.opcode >= 0xa0 && item.opcode <= 0xae);
            if (call && from.address + (item.opcode == 0x53 ? 2 : 1) == cut) {
              if (cut > 99) return false;
              p.internal.insert(cut);
            }
          }
        }
        if (to.address < cut) continue;
        if (e.kind == Edge::IndirectTarget) {
          // Indirect operands are never patched. They land on their exact
          // original address, including calls from a resident helper.
          // A placed, ordinary indirect PC also carries a formal byte.
          // It must name this exact gate on both the source model and
          // the stock ROM. Side aliases of the same fetch are not gates.
          // The ROM enters a gate with its original byte, not via a
          // keyboard BP. The relocated destination still needs a two-digit
          // PC (checked by pack), and the stop must leave a readable PC.
          if (to.address >= limit - 1 ||
              e.indirect_formal_opcode != to.formal_opcode ||
              core::has_noncanonical_post_layout_counter(to, flow.address_space_model) ||
              core::has_noncanonical_post_layout_counter(to, AddressSpaceModel::Standard))
            return false;
          if (worker) p.internal.insert(to.address);
        } else if (e.kind == Edge::DirectTarget) {
          if (!from.operand_item_index || r.items.at(*from.operand_item_index).formal_opcode)
            return false;
          const int operand = addresses.at(*from.operand_item_index);
          auto& targets = worker ? p.worker_operands : direct;
          const auto [it, fresh] = targets.emplace(operand, to.address);
          if (!fresh && it->second != to.address) return false;
        } else if (worker && from.address < cut && e.kind != Edge::Return) {
          return false;
        }
      }
    }
    if (p.entries.empty() || (p.exits.empty() && p.stops.empty())) return false;
    for (int target : p.exits)
      if (p.resident.contains(target)) return false;
    std::map<int, int> gates;
    for (int target : p.entries) {
      int gate = target;
      if (gate >= limit - 1) {
        gate = cut;
        while (gate < limit - 1 && (p.entries.contains(gate) || p.gate.contains(gate))) ++gate;
        if (gate >= limit - 1) return false;
      }
      gates.emplace(target, gate);
      p.gate.emplace(gate, target);
    }
    for (const auto& [operand, target] : direct) {
      if (operand >= cut) return false;
      p.main_operands.emplace(operand, gates.at(target));
    }
    return true;
  }

  // A link is a test-loader relocation, not a way to abbreviate the
  // program under test. Demand the same numeric-entry, X2, control and
  // return-stack certificate as for a compiler-inserted direct transfer.
  static bool transparent_link(const CompileResult& r, const std::vector<int>& addresses,
                               const core::AuthoritativePostLayoutControlFlow& before,
                               const core::PostLayoutControlFlowOptions& control, int split) {
    const auto at = static_cast<std::size_t>(
        std::lower_bound(addresses.begin(), addresses.end(), split) - addresses.begin());
    if (at == 0 || at >= r.items.size()) return false;
    std::string name = "__overlay_link";
    while (std::any_of(r.items.begin(), r.items.end(), [&](const auto& m) {
      return m.kind == MachineItemKind::Label && m.name == name;
    })) name += '_';
    auto linked = r.items;
    // Finalized listings can contain logical integers instead of labels.
    // Move their destinations with the original commands, not to the
    // inserted link. Never alter a formal word or an indirect selector.
    for (auto& item : linked) {
      if (item.kind != MachineItemKind::Address) continue;
      auto* target = std::get_if<int>(&item.target);
      if (!target || *target < split) continue;
      if (item.formal_opcode) return false;
      *target += 2;
    }
    linked.insert(linked.begin() + static_cast<std::ptrdiff_t>(at),
                  {MachineItem::op(0x51, "BP"), MachineItem::address(name), MachineItem::label(name)});
    const auto after = core::build_post_layout_control_flow(linked, control);
    if (!after.proved) return false;
    std::vector<std::optional<std::size_t>> mapping;
    for (std::size_t i = 0; i < r.items.size(); ++i)
      mapping.emplace_back(i < at ? i : i + 3U);
    core::PostLayoutExecutionRelocationOptions proof;
    proof.inserted_transparent_jump_items.push_back(at);
    return core::prove_post_layout_execution_relocation(
        r.items, linked, before, after, mapping, proof).proved;
  }

  // A return need not switch pages when every continuation executes
  // identical resident bytes up to another gate. Keep the hardware return
  // PC unchanged and use the same indirect landing pad on both pages.
  static void share_return_paths(const CompileResult& r,
                                 const core::AuthoritativePostLayoutControlFlow& flow,
                                 int cut, Pages& p) {
    using Edge = core::PostLayoutExecutionEdgeKind;
    std::map<int, std::vector<std::size_t>> contexts;
    for (std::size_t i = 0; i < flow.execution_states.size(); ++i)
      contexts[flow.execution_states[i].address].push_back(i);
    const auto exits = p.exits;
    for (int entry : exits) {
      // Only a linear run ending in a proved, unmodified indirect transfer.
      // An unknown context, nested call, alternate exit or interaction
      // requires the normal page switch instead.
      for (int at = entry; at < cut; ++at) {
        if (!contexts.contains(at) || (at != entry && exits.contains(at))) break;
        std::set<int> gates;
        bool linear = true, terminal = true;
        for (const auto s : contexts.at(at)) {
          const auto& from = flow.execution_states[s];
          const auto& op = r.items.at(from.item_index);
          if (core::has_noncanonical_post_layout_counter(from, flow.address_space_model) ||
              from.operand_item_index || op.kind != MachineItemKind::Op || op.raw ||
              op.manual_interaction || op.opcode == 0x50 || flow.execution_edges[s].empty()) {
            linear = terminal = false;
            break;
          }
          for (const auto& edge : flow.execution_edges[s]) {
            const auto& to = flow.execution_states.at(edge.target_state);
            linear = linear && edge.kind == Edge::Fallthrough && to.address == at + 1;
            terminal = terminal && edge.kind == Edge::IndirectTarget &&
                       to.address >= cut && p.gate.contains(to.address) &&
                       p.gate.at(to.address) == to.address &&
                       !core::has_noncanonical_post_layout_counter(to, flow.address_space_model) &&
                       !core::has_noncanonical_post_layout_counter(to, AddressSpaceModel::Standard);
            gates.insert(to.address);
          }
        }
        if (linear) continue;
        if (terminal && !gates.empty()) {
          p.exits.erase(entry);
          p.internal.insert(gates.begin(), gates.end());
          for (int a = entry; a <= at; ++a) p.resident.insert(a);
        }
        break;
      }
    }
  }

  static bool pack(const CompileResult& r, int cut, int limit, int split, Pages& p) {
    struct Run { int from, end, size; };
    std::vector<Run> runs;
    const int n = static_cast<int>(r.steps.size());
    int begin = cut;
    for (int pc = cut; pc < n; ++pc) {
      const auto& step = r.steps.at(static_cast<std::size_t>(pc));
      const bool closed = step.address_target
          ? pc > cut && r.steps.at(static_cast<std::size_t>(pc - 1)).opcode == 0x51
          : step.opcode == 0x52 || (step.opcode >= 0x80 && step.opcode <= 0x8e);
      if (pc + 1 == split && closed) return false;
      if (pc + 1 != n && !closed && pc + 1 != split) continue;
      runs.push_back({begin, pc + 1, pc + 1 - begin + (pc + 1 == split ? 2 : 0)});
      begin = pc + 1;
    }
    std::stable_sort(runs.begin(), runs.end(),
                     [](auto a, auto b) { return a.size > b.size; });
    auto occupied = p.resident;
    occupied.insert(p.internal.begin(), p.internal.end());
    occupied.insert(p.exits.begin(), p.exits.end());
    std::map<int, int> location;
    for (const auto& run : runs) {
      int start = 2;
      for (; start + run.size <= limit; ++start) {
        const auto next = occupied.lower_bound(start);
        if (next != occupied.end() && *next < start + run.size) continue;
        bool fits = true;
        for (int pc = run.from; pc < run.end; ++pc) {
          const int slot = start + pc - run.from;
          if ((slot > 99 && (p.entries.contains(pc) || p.internal.contains(pc))) ||
              (slot == limit - 1 && p.stops.contains(pc))) fits = false;
        }
        if (fits) break;
      }
      if (start + run.size > limit) return false;
      for (int pc = run.from; pc < run.end; ++pc)
        location.emplace(pc, start + pc - run.from);
      for (int slot = start; slot < start + run.size; ++slot) occupied.insert(slot);
    }
    p.location = std::move(location);
    p.split = split;
    return true;
  }

public:
  explicit PendingRomOverlay(const CompileResult& r) {
    const int limit = emulator::MK61{}.command_limit();
    const int n = static_cast<int>(r.steps.size());
    for (const auto& step : r.steps) main_.push_back(step.opcode);
    if (n <= limit) return;
    core::PostLayoutControlFlowOptions control;
    control.empty_return_target = 1;
    control.address_space_model = address_space_model_for_feature_profile(r.feature_profile);
    std::vector<int> addresses;
    std::map<std::string, int> labels;
    int pc = 0;
    for (const auto& item : r.items) {
      addresses.push_back(pc);
      if (item.kind == MachineItemKind::Label)
        must(labels.emplace(item.name, pc).second, "duplicate overlay label");
      else ++pc;
    }
    must(pc == n, "compiled image and command addresses disagree");
    for (std::size_t i = 0; i < r.items.size(); ++i) {
      const auto& item = r.items[i];
      if (item.kind == MachineItemKind::Label) continue;
      const auto& step = r.steps.at(static_cast<std::size_t>(addresses[i]));
      if (item.kind != MachineItemKind::Address) {
        must(step.opcode == item.opcode, "overlay command differs from delivered byte");
        continue;
      }
      const auto* name = std::get_if<std::string>(&item.target);
      const auto* absolute = std::get_if<int>(&item.target);
      must(absolute || (name && labels.contains(*name)), "overlay branch has no destination");
      const int target = absolute ? *absolute : labels.at(*name);
      if (item.formal_opcode) {
        // The formal PC is part of the instruction. A different encoding
        // that happens to fetch the same first command is not equivalent.
        must(step.address_target && std::holds_alternative<FormalCodeAddress>(*step.address_target) &&
             step.opcode == *item.formal_opcode,
             "overlay would conceal a different formal address word");
        must(resolved_step_target(step, control.address_space_model) == target,
             "overlay formal target disagrees with the physical fetch");
      } else {
        must(step.address_target && std::holds_alternative<LogicalCodeAddress>(*step.address_target) &&
             resolved_logical_target(step, control.address_space_model) == target,
             "overlay would conceal a wrong logical target or physical byte");
      }
    }
    const auto graph = core::shared_post_layout_control_flow(r.items, control);
    const auto selected = core::shared_selector_consistent_execution_graph(
        r.items, graph, 20000, core::SelectorLiteralTransport::ProveStableBranches);
    const auto flow = core::shared_post_layout_projected_flow(graph, selected);
    must(flow && flow->proved, "unproved overlay CFG");
    // Prefer unsplit chains. A second pass may use one proved link; never
    // change arithmetic, indirect target words or the hardware return stack.
    for (bool link : {false, true}) {
      for (int cut = limit - 1; cut > 1 && n - cut <= limit - 2; --cut) {
        if (r.steps.at(static_cast<std::size_t>(cut)).address_target) continue;
        Pages p;
        if (!classify(r, *flow, addresses, cut, limit, p)) continue;
        if (!link) {
          auto shared = p;
          share_return_paths(r, *flow, cut, shared);
          if (shared.exits.size() < p.exits.size() && pack(r, cut, limit, -1, shared))
            p = std::move(shared);
          else if (!pack(r, cut, limit, -1, p))
            continue;
        } else {
          bool found = false;
          for (int split = cut + 1; split < n; ++split) {
            if (r.steps.at(static_cast<std::size_t>(split)).address_target ||
                !pack(r, cut, limit, split, p)) continue;
            if (transparent_link(r, addresses, *graph, control, split)) {
              found = true;
              break;
            }
          }
          if (!found) continue;
        }
        main_.resize(static_cast<std::size_t>(limit));
        std::fill(main_.begin() + cut, main_.end(), 0x54);
        worker_.assign(main_.size(), 0x54);
        for (int resident : p.resident)
          worker_.at(static_cast<std::size_t>(resident)) = main_.at(static_cast<std::size_t>(resident));
        for (const auto& [original, slot] : p.location)
          worker_.at(static_cast<std::size_t>(slot)) = r.steps.at(static_cast<std::size_t>(original)).opcode;
        for (const auto& [operand, target] : p.worker_operands) {
          const int slot = operand < cut ? operand : p.location.at(operand);
          worker_.at(static_cast<std::size_t>(slot)) = official_address_to_opcode(p.location.at(target));
        }
        if (p.split >= 0) {
          const int jump = p.location.at(p.split - 1) + 1;
          worker_.at(static_cast<std::size_t>(jump)) = 0x51;
          worker_.at(static_cast<std::size_t>(jump + 1)) = official_address_to_opcode(p.location.at(p.split));
        }
        for (const auto& [operand, gate] : p.main_operands)
          main_.at(static_cast<std::size_t>(operand)) = official_address_to_opcode(gate);
        gate_to_entry_ = std::move(p.gate);
        worker_pc_ = std::move(p.location);
        internal_gates_ = std::move(p.internal);
        outgoing_ = std::move(p.exits);
        for (int stop : p.stops)
          visible_stops_.insert(worker_pc_.at(stop));
        for (const auto& entry : gate_to_entry_) main_.at(static_cast<std::size_t>(entry.first)) = 0x50;
        for (int gate : internal_gates_) worker_.at(static_cast<std::size_t>(gate)) = 0x50;
        for (int gate : outgoing_) worker_.at(static_cast<std::size_t>(gate)) = 0x50;
        const auto byte = [](int code) { return code >= 0 && code <= 255; };
        must(std::all_of(main_.begin(), main_.end(), byte) &&
             std::all_of(worker_.begin(), worker_.end(), byte), "unresolved overlay operand");
        return;
      }
    }
    throw std::runtime_error("no proved two-page stock-ROM placement");
  }
  void install(emulator::MK61& m){active_=false;must(m.load_program(main_).diagnostics.empty(),"main page truncated");}
  void until_visible(emulator::MK61& m){
    for(int gates=0;gates<128;++gates){
      must(m.run_until_stable(30000,8).stopped,"compiled ROM did not stop");
      const auto stop=pc(m.program_counter())-1;
      if(!active_&&gate_to_entry_.contains(stop)){
        must(m.load_program(worker_).diagnostics.empty(),"worker page truncated");active_=true;go(m,worker_pc_.at(gate_to_entry_.at(stop)));
      }else if(active_&&internal_gates_.contains(stop)){
        go(m,worker_pc_.at(stop));
      }else if(active_&&outgoing_.contains(stop)){
        must(m.load_program(main_).diagnostics.empty(),"main page truncated");active_=false;go(m,stop);
      } else {
        must(!active_ || visible_stops_.contains(stop), "unexpected halt inside worker");
        return;
      }
    }
    throw std::runtime_error("ROM page transfer budget exhausted");
  }
};
}
