#pragma once

#include "mkpro/compiler.hpp"
#include "mkpro/core/post_layout_control_flow.hpp"
#include "mkpro/emulator/mk61.hpp"
#include <algorithm>
#include <deque>
#include <map>
#include <set>
#include <stdexcept>

namespace mkpro::tests {
// Test loader, not a calculator memory profile. Execute an oversized routine
// in a scratch window of the same stock ROM. Only explicit addresses inside
// the moved routine are rebased. Indirect operands, all arithmetic and all
// live hardware return frames are left to the ROM.
class PendingRomOverlay {
  std::vector<int> main_,worker_;
  std::set<int> incoming_,outgoing_;
  int first_=0;
  std::map<int,int> worker_pc_;
  std::set<int> internal_gates_;
  std::map<int,int> gate_to_entry_;
  int terminal_ = -1;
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
public:
  explicit PendingRomOverlay(const CompileResult& r){
    const int limit=emulator::MK61{}.command_limit(),n=static_cast<int>(r.steps.size());
    for(const auto& step:r.steps)main_.push_back(step.opcode);
    if(n<=limit)return;
    std::map<std::string,int> labels;std::vector<int> addresses;int address=0;
    for(const auto& it:r.items){addresses.push_back(address);if(it.kind==MachineItemKind::Label){labels[it.name]=address;continue;}
      if(std::find(it.roles.begin(),it.roles.end(),"selector-sunk-literal-coalesced")!=it.roles.end()){
        must(!first_,"multiple terminal routines");first_=address;}
      ++address;
    }
    must(address==n,"compiled image and command addresses disagree");
    core::PostLayoutControlFlowOptions c;c.empty_return_target=1;
    c.address_space_model=address_space_model_for_feature_profile(r.feature_profile);
    auto g=core::shared_post_layout_control_flow(r.items,c);
    auto sel=core::shared_selector_consistent_execution_graph(r.items,g,20000,core::SelectorLiteralTransport::ProveStableBranches);
    auto f=core::shared_post_layout_projected_flow(g,sel);
    must(f&&f->proved,"unproved overlay CFG");
    // A final straight-line helper may be the only overflowing component.
    // Prefer a complete, independently enterable suffix over a selector
    // store earlier in the resident page. Keep all gate and return checks.
    if (r.steps.back().opcode == 0x52) {
      int latest = 0;
      for (std::size_t s = 0; s < f->execution_states.size(); ++s) {
        const auto& from = f->execution_states[s];
        for (const auto& edge : f->execution_edges[s]) {
          const int to = f->execution_states[edge.target_state].address;
          if ((edge.kind == core::PostLayoutExecutionEdgeKind::DirectTarget ||
               edge.kind == core::PostLayoutExecutionEdgeKind::IndirectTarget) &&
              from.address < to && to < limit - 1)
            latest = std::max(latest, to);
        }
      }
      bool leaf = latest > first_;
      for (std::size_t s = 0; leaf && s < f->execution_states.size(); ++s) {
        const auto& from = f->execution_states[s];
        if (from.address < latest) continue;
        for (const auto& edge : f->execution_edges[s]) {
          const int to = f->execution_states[edge.target_state].address;
          if (edge.kind == core::PostLayoutExecutionEdgeKind::Return)
            leaf = leaf && to < latest && to <= 99;
          else
            leaf = leaf && edge.kind == core::PostLayoutExecutionEdgeKind::Fallthrough &&
                   to == from.address + 1;
        }
      }
      if (leaf) first_ = latest;
    }
    // A worker can also contain a final, typed terminal continuation.
    // Keep room for resident entry traps. A direct forward edge beyond
    // the physical page gets its own trap; an indirect edge must keep
    // its original numeric address.
    if(r.steps.back().opcode==0x50 && !r.items.empty()){
      for(const auto& item:r.items)
        if(item.kind==MachineItemKind::Op && item.opcode==0x50 &&
           item.stop_disposition==StopDisposition::Terminal &&
           addresses[static_cast<std::size_t>(&item-r.items.data())]==n-1)
          terminal_=n-1;
      if(terminal_>=0) {
        int cut=limit-3;
        while(cut>0 && r.steps.at(static_cast<std::size_t>(cut)).address_target)--cut;
        must(cut>0 && cut<terminal_, "missing executable worker boundary");
        first_=cut;
      }
    }
    // A selector store can itself lie beyond the first ROM page. Include
    // the last addressable helper as well, so all of its return frames are
    // resident in the same page as the caller.
    if(first_ >= limit) {
      int helper = 0;
      for(std::size_t s=0;s<f->execution_states.size();++s) {
        if(f->execution_states[s].address < first_) continue;
        for(const auto& e:f->execution_edges[s]) {
          const int to=f->execution_states[e.target_state].address;
          if(e.kind==core::PostLayoutExecutionEdgeKind::IndirectTarget && to<limit-1)
            helper=std::max(helper,to);
        }
      }
      must(helper>0,"no addressable worker helper");
      first_=helper;
    }
    if(!first_){
      // Separate selector and data literals need not carry the literal-sinking
      // annotation. Find a single shared store reached both by a call and by
      // straight-line code. The marker is only a hint: the same page, return
      // and scratch-window checks below apply whichever way we find the cut.
      std::set<int> called,straight;
      for(std::size_t s=0;s<f->execution_states.size();++s){
        const auto& from=f->execution_states[s];
        const auto& command=r.items.at(from.item_index);
        for(const auto& e:f->execution_edges[s]){
          const auto& to=f->execution_states[e.target_state];
          const auto& store=r.items.at(to.item_index);
          if(to.address<=from.address||to.address>=limit-1||n-to.address>98||
             store.kind!=MachineItemKind::Op||store.raw||store.manual_interaction||
             store.opcode<0x47||store.opcode>0x4e)continue;
          if(e.kind==core::PostLayoutExecutionEdgeKind::Fallthrough&&to.address==from.address+1)
            straight.insert(to.address);
          if((e.kind==core::PostLayoutExecutionEdgeKind::DirectTarget||
              e.kind==core::PostLayoutExecutionEdgeKind::IndirectTarget)&&
             command.kind==MachineItemKind::Op&&!command.raw&&
             (command.opcode==0x53||(command.opcode>=0xa0&&command.opcode<=0xae)))
            called.insert(to.address);
        }
      }
      for(int candidate:called)if(straight.contains(candidate)){
        must(!first_,"ambiguous bankable store entries");first_=candidate;
      }
    }
    must(first_>0&&first_<limit,"no bankable compiled tail");
    std::deque<std::size_t> todo;std::set<std::size_t> seen;std::set<int> occupied{0,1};
    for(std::size_t i=0;i<f->execution_states.size();++i){
      const auto& s=f->execution_states[i];if(s.address>=first_)continue;
      for(const auto& e:f->execution_edges[i]){
        const auto& t=f->execution_states[e.target_state];
        if(e.kind==core::PostLayoutExecutionEdgeKind::Return||t.address<first_)continue;
        incoming_.insert(t.address);todo.push_back(e.target_state);
        outgoing_.insert(t.return_stack.empty()?1:t.return_stack.back());
      }
    }
    must(!incoming_.empty()&&!outgoing_.empty(),"no overlay entry/return");
    std::map<int,int> entry_to_gate;
    for(int a:incoming_) {
      int gate=a;
      if(a>=limit-1){
        // Every displaced gate is checked against its direct operand below.
        // An independent returning arm can need one just like a terminal arm.
        gate=first_;
        while(gate<limit-1 && (incoming_.contains(gate)||gate_to_entry_.contains(gate)))++gate;
        must(gate<limit-1,"insufficient resident entry gates");
      }
      entry_to_gate.emplace(a,gate);
      gate_to_entry_.emplace(gate,a);
    }
    std::map<int,int> rebase;
    for(std::size_t i=0;i<f->execution_states.size();++i) {
      const auto& from=f->execution_states[i];
      if(from.address>=first_)continue;
      for(const auto& e:f->execution_edges[i]){
        const int to=f->execution_states[e.target_state].address;
        if(!entry_to_gate.contains(to)||entry_to_gate.at(to)==to)continue;
        must(e.kind==core::PostLayoutExecutionEdgeKind::DirectTarget && from.operand_item_index &&
             !r.items.at(*from.operand_item_index).formal_opcode &&
             addresses.at(*from.operand_item_index)<first_,"not a relocatable direct worker target");
        const int operand = addresses.at(*from.operand_item_index);
        // Check the real target byte before substituting the stock-ROM gate.
        // A logical overflow in the stock listing has no such byte yet.
        if (n <= official_program_step_limit(c.address_space_model))
          must(main_.at(static_cast<std::size_t>(operand)) ==
                   official_address_to_opcode(to, c.address_space_model),
               "worker relocation would conceal a wrong physical address");
        rebase[operand] = entry_to_gate.at(to);
      }
    }
    for(int a:outgoing_){must(a>=0&&a<first_&&a<=99,"return gate not keyboard-addressable in main image");occupied.insert(a);}
    while(!todo.empty()){
      auto s=todo.front();todo.pop_front();if(!seen.insert(s).second)continue;
      const auto& st=f->execution_states[s];
      must(st.address<first_||!core::has_noncanonical_post_layout_counter(st,c.address_space_model),
           "cannot relocate a formal fetch window");
      if(st.address<first_)occupied.insert(st.address);
      if(st.operand_item_index&&addresses.at(*st.operand_item_index)<first_)occupied.insert(addresses.at(*st.operand_item_index));
      for(auto e:f->execution_edges[s]){
        const int target=f->execution_states[e.target_state].address;
        if(target>=first_ && e.kind==core::PostLayoutExecutionEdgeKind::IndirectTarget) {
          must(st.address>=first_ && target<limit-1 && target<=99 && !e.indirect_formal_opcode,
               "an indirect worker target has no canonical gate");
          internal_gates_.insert(target);
          occupied.insert(target);
        }
        must(target<first_||st.address>=first_||e.kind==core::PostLayoutExecutionEdgeKind::Return,
             "a resident worker helper would enter an unrelocated tail");
        if(outgoing_.contains(target)){
          must(e.kind==core::PostLayoutExecutionEdgeKind::Return,"non-return enters ROM page gate");continue;}
        todo.push_back(e.target_state);
      }
    }
    // Never cut a fallthrough or a call/return pair. Prefer a single
    // window; otherwise pack independent chains in decreasing length.
    const auto place=[&](int from,int end) {
      for(int start=2;start+end-from<=std::min(first_,100);++start) {
        const auto next=occupied.lower_bound(start);
        if(next!=occupied.end() && *next<start+end-from) continue;
        for(int p=from;p<end;++p) {
          worker_pc_.emplace(p,start+p-from);
          occupied.insert(start+p-from);
        }
        return true;
      }
      return false;
    };
    const auto resident=occupied;
    if(!place(first_,n)) {
      std::vector<std::pair<int,int>> chains;
      int begin=first_;
      for(int p=first_;p<n;++p) {
        const auto& step=r.steps.at(static_cast<std::size_t>(p));
        if(p+1!=n && (step.address_target ||
            (step.opcode!=0x52 && (step.opcode<0x80 || step.opcode>0x8e)))) continue;
        chains.emplace_back(p+1-begin,begin);
        begin=p+1;
      }
      std::sort(chains.rbegin(),chains.rend());
      for(const auto& [length,from]:chains)
        must(place(from,from+length),"no independent stock-ROM window");
    }
    main_.resize(static_cast<std::size_t>(limit));worker_=main_;
    for(std::size_t i=0;i<r.items.size();++i){
      const auto& it=r.items[i];int a=addresses[i];
      if(it.kind==MachineItemKind::Label||a<first_)continue;
      int byte=r.steps.at(static_cast<std::size_t>(a)).opcode;
      if(it.kind==MachineItemKind::Address){
        if(auto l=std::get_if<std::string>(&it.target);l&&labels.at(*l)>=first_){
          must(!it.formal_opcode,"cannot move a required side-space operand");
          byte=official_address_to_opcode(worker_pc_.at(labels.at(*l)));
        }
      }
      worker_.at(static_cast<std::size_t>(worker_pc_.at(a)))=byte;
    }
    for(const auto& [operand, gate] : rebase) {
      must(!resident.contains(operand),"resident trampoline overlaps a worker command");
      main_.at(static_cast<std::size_t>(operand))=official_address_to_opcode(gate);
    }
    for(const auto& [gate, entry]:gate_to_entry_){
      (void)entry;
      main_.at(static_cast<std::size_t>(gate))=0x50;
    }
    for(int gate:internal_gates_)worker_.at(static_cast<std::size_t>(gate))=0x50;
    for(int a:outgoing_)worker_.at(static_cast<std::size_t>(a))=0x50;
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
      }else {must(!active_ || (terminal_>=0 && stop==worker_pc_.at(terminal_)), "unexpected halt inside worker");return;}
    }
    throw std::runtime_error("ROM page transfer budget exhausted");
  }
};
}
