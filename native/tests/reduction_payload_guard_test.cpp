#include "mkpro/compiler.hpp"
#include "mkpro/core/decade_product.hpp"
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

LayoutSearchArtifact scaled(int sign, const std::string& value, bool observe_last=false) {
  LayoutSearchArtifact a;
  auto op=[&](int c){a.items.push_back(MachineItem::op(c,"op"));};
  for(int c:{0x66,0x32,0x48,0x62,0x61,0x15,0x68,0x6c,0x13,0x12})op(c);
  if(observe_last)op(0x0f);
  for(int c:{0x10,0x49,0x69,0x69,0x69,0x69,0x50})op(c);
  a.items.back().stop_disposition=StopDisposition::Terminal;
  a.preloads={{.register_name="1",.value=value},{.register_name="2",.value="7"},
              {.register_name="6",.value=std::to_string(sign)},{.register_name="c",.value="10"}};
  return a;
}

void check_decade_product() {
  const auto fold=[](const LayoutSearchArtifact& a) {
    auto graph=build_post_layout_control_flow(a.items);
    check(graph.proved,"bad product graph");
    return shift_decade_product(a.items,graph,a.preloads,5,NumericRangeInputPolicy::Forget);
  };
  for(int sign:{-1,1}) {
    auto a=scaled(sign,"2");
    a.items[5].comment="callee-hole leaf entry scale; callee-hole call-origin=sample";
    const auto code=fold(a);
    check(code.has_value(),"bounded integer decade product was not recognized");
    check(code->at(5).comment==a.items[5].comment && !code->at(7).comment,
          "the entry annotation must stay unique and at its original address");
    auto b=a;b.items=*code;
    check(run(a,0)==run(b,0),"shifted product differs on ROM");
    check(!fold(scaled(sign,"0.5",false)),"unsafe fractional exponent accepted");
    check(!fold(scaled(sign,"2",true)),"visible last-X was discarded");
    auto written=a;
    written.items[2]=MachineItem::op(0x4c,"write");
    check(!fold(written),"overwritten denominator accepted");
    auto unknown=a;
    unknown.preloads.erase(unknown.preloads.begin());
    check(!fold(unknown),"unbounded exponent accepted");
    // Compare the product itself before any additions round its low digits.
    // Exercise every admitted fifth, and a real mismatch outside the lattice.
    for(int n=-60;n<=70;++n){
      if(n%2 && n!=5)continue;
      emulator::MK61 rom({.extended=false});
      check(rom.load_program({0x61,0x15,0x68,0x6c,0x13,0x12,0x42,
                              0x61,1,0x11,0x15,0x68,0x12,0x43,0x50}).diagnostics.empty(),
            "cannot load power comparison");
      const auto magnitude=n<0?-n:n;
      rom.set_register("1",(n<0?"-":"")+std::to_string(magnitude/10)+"."+std::to_string(magnitude%10))
         .set_register("8",std::to_string(sign)).set_register("c","10").press_sequence({"В/О","С/П"});
      check(rom.run_until_stable(900,6).stopped,"power comparison did not stop");
      check((rom.read_register("2")==rom.read_register("3"))==(n!=5),
            "unexpected ROM decade rounding");
    }
  }
}
}
int main(){
  try{
    check_decade_product();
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
