#include "mkpro/compiler.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/joint_representation_search.hpp"
#include "mkpro/core/reduction_payload_guard.hpp"
#include "mkpro/emulator/mk61.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace mkpro;
using namespace mkpro::core;
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
LayoutSearchArtifact sample(int seed,int payload,bool leak){
  LayoutSearchArtifact a;
  auto o=[&](int c){a.items.push_back(MachineItem::op(c,"test"));};
  auto label=[&](const char* l){a.items.push_back(MachineItem::label(l));};
  auto jump=[&](int c,const char* l){o(c);a.items.push_back(MachineItem::address(std::string(l)));};
  o(1);o(0x0b);o(0x47); // original empty key = -1
  o(seed);o(0x42);       // alternative accumulator seed
  o(0x65);jump(0x57,"exit"); // zero: no candidate
  o(8);o(0x67);o(0x36);o(0x47);o(0x11);jump(0x5e,"exit");
  o(0x66);o(0x42);
  label("exit");o(0x67);jump(0x59,"none");o(0x62);
  o(0x49);if(leak){o(0x67);o(0x4a);}
  o(3);o(0x47);o(0x42);o(0x69);o(0x69);o(0x69);o(0x69);
  o(0x50);a.items.back().stop_disposition=StopDisposition::Terminal;
  label("none");o(0);o(0x50);a.items.back().stop_disposition=StopDisposition::Terminal;
  a.preloads.push_back({.register_name="6",.value=std::to_string(payload)});
  return a;
}
std::vector<std::string> run(const LayoutSearchArtifact& a,int samples){
  emulator::MK61 rom;std::vector<int> bytes;auto result=resolve_machine_items(a.items);
  check(result.diagnostics.empty(),"unresolved code");
  for(auto& step:result.steps)bytes.push_back(step.opcode);
  check(rom.load_program(bytes).diagnostics.empty(),"outside stock ROM");
  for(const auto& w:a.preloads)rom.set_register(w.register_name,w.value);
  rom.set_register("5",std::to_string(samples)).press_sequence({"В/О","С/П"});
  check(rom.run_until_stable(3000,6).stopped,"did not stop");
  std::vector<std::string> values;for(const auto* reg:{"X","Y","7","2","9"})values.push_back(rom.read_register(reg));
  return values;
}
}
int main(){
  try{
    CompileOptions opts;auto good=sample(4,3,false);
    auto es=reduction_payload_guard_layout_transactions(good,opts);
    check(!es.empty(),"dominated seed / associated positive value not recognized");
    auto& short_code=es.front().node;
    check(resolve_machine_items(short_code.items).steps.size()+1==resolve_machine_items(good.items).steps.size(),
          "expected one fewer delivered cell");
    for(int count:{0,1}){auto old=run(good,count);check(old==run(short_code,count),"ROM state mismatch");
      check(old[0]==(count?"3,":"0,"),"unexpected winning value or empty result");
      if(!count)check(old[1]=="-1,","empty result lost its stack companion");}
    for(const auto& bad:{sample(0,3,false),sample(9,3,false),sample(4,0,false),sample(4,3,true)})
      check(reduction_payload_guard_layout_transactions(bad,opts).empty(),"unsafe reduction accepted");
    std::cout<<"dominated seed and empty result agree on stock ROM; 4 negative cases rejected\n";
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
