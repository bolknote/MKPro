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
  int first_=0,base_=0;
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
    must(address==n&&first_>0&&first_<limit,"no bankable compiled tail");
    core::PostLayoutControlFlowOptions c;c.empty_return_target=1;
    auto g=core::shared_post_layout_control_flow(r.items,c);
    auto sel=core::shared_selector_consistent_execution_graph(r.items,g,20000,core::SelectorLiteralTransport::ProveStableBranches);
    auto f=core::shared_post_layout_projected_flow(g,sel);
    must(f&&f->proved,"unproved overlay CFG");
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
    for(int a:incoming_)must(a<limit-1,"unreachable entry gate");
    for(int a:outgoing_){must(a<first_,"nested caller not in main image");occupied.insert(a);}
    while(!todo.empty()){
      auto s=todo.front();todo.pop_front();if(!seen.insert(s).second)continue;
      const auto& st=f->execution_states[s];
      if(st.address<first_)occupied.insert(st.address);
      if(st.operand_item_index&&addresses.at(*st.operand_item_index)<first_)occupied.insert(addresses.at(*st.operand_item_index));
      for(auto e:f->execution_edges[s]){
        if(outgoing_.contains(f->execution_states[e.target_state].address)){
          must(e.kind==core::PostLayoutExecutionEdgeKind::Return,"non-return enters ROM page gate");continue;}
        todo.push_back(e.target_state);
      }
    }
    const int span=n-first_;
    for(int start=2;start+span<=std::min(first_,100);++start){
      bool free=true;for(int a=start;a<start+span;++a)free=free&&!occupied.contains(a);
      if(free){base_=start;break;}
    }
    must(base_>0,"no independent stock-ROM window");
    main_.resize(static_cast<std::size_t>(limit));worker_=main_;
    for(std::size_t i=0;i<r.items.size();++i){
      const auto& it=r.items[i];int a=addresses[i];
      if(it.kind==MachineItemKind::Label||a<first_)continue;
      int byte=r.steps.at(static_cast<std::size_t>(a)).opcode;
      if(it.kind==MachineItemKind::Address){
        if(auto l=std::get_if<std::string>(&it.target);l&&labels.at(*l)>=first_){
          must(!it.formal_opcode,"cannot move a required side-space operand");
          byte=official_address_to_opcode(base_+labels.at(*l)-first_);
        }
      }
      worker_.at(static_cast<std::size_t>(base_+a-first_))=byte;
    }
    for(int a:incoming_)main_.at(static_cast<std::size_t>(a))=0x50;
    for(int a:outgoing_)worker_.at(static_cast<std::size_t>(a))=0x50;
  }
  void install(emulator::MK61& m){active_=false;must(m.load_program(main_).diagnostics.empty(),"main page truncated");}
  void until_visible(emulator::MK61& m){
    for(int gates=0;gates<128;++gates){
      must(m.run_until_stable(30000,8).stopped,"compiled ROM did not stop");
      const auto stop=pc(m.program_counter())-1;
      if(!active_&&incoming_.contains(stop)){
        must(m.load_program(worker_).diagnostics.empty(),"worker page truncated");active_=true;go(m,base_+stop-first_);
      }else if(active_&&outgoing_.contains(stop)){
        must(m.load_program(main_).diagnostics.empty(),"main page truncated");active_=false;go(m,stop);
      }else {must(!active_,"unexpected halt inside worker");return;}
    }
    throw std::runtime_error("ROM page transfer budget exhausted");
  }
};
}
