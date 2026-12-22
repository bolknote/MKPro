#include "mkpro/compiler.hpp"
#include "mkpro/core/decade_product.hpp"
#include "mkpro/core/detail/continuation_arm.hpp"
#include "mkpro/core/detail/reloadable_integer_operand.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/joint_representation_search.hpp"
#include "mkpro/core/reduction_payload_guard.hpp"
#include "mkpro/emulator/mk61.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace mkpro;
using namespace mkpro::core;
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
LayoutSearchArtifact sample(int seed, int payload, bool leak,
                            const std::vector<int>& expression = {0x66}, bool spaced = false) {
  LayoutSearchArtifact a;
  auto o=[&](int c){a.items.push_back(MachineItem::op(c,"test"));};
  auto label=[&](const char* l){a.items.push_back(MachineItem::label(l));};
  auto jump=[&](int c,const char* l){o(c);a.items.push_back(MachineItem::address(std::string(l)));};
  o(1);o(0x0b);o(0x47); // original empty key = -1
  o(seed);o(0x42);       // alternative accumulator seed
  o(0x65);jump(0x57,"exit"); // zero: no candidate
  const auto gap = [&] { if (spaced) o(0x54); };
  o(8);o(0x67);gap();o(0x36);gap();o(0x47);gap();o(0x11);gap();jump(0x5e,"exit");
  for (int c : expression) o(c);
  o(0x42);
  label("exit");o(0x67);gap();jump(0x59,"none");o(0x62);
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

void check_reloadable_operands() {
  using mkpro::core::detail::prove_integer_reload_at;
  using mkpro::core::detail::reloadable_integer_operands;
  auto source = [](int prior) {
    LayoutSearchArtifact a;
    // R1 + R2 = 5, followed by a fresh decimal operand and its consumer.
    for (int c : {0x61, 0x62, prior, 1, 2, 0x12, 0x49, 0x69, 0x69, 0x69, 0x69, 0x50})
      a.items.push_back(MachineItem::op(c, "operand"));
    a.items.back().stop_disposition = StopDisposition::Terminal;
    a.preloads = {{.register_name = "1", .value = "2"}, {.register_name = "2", .value = "3"}};
    return a;
  };
  auto scan = [](const LayoutSearchArtifact& a) {
    const auto graph = build_post_layout_control_flow(a.items);
    check(graph.proved, "operand example requires a closed graph");
    return reloadable_integer_operands(a.items, graph);
  };
  for (int prior : {0x10, 0x12}) {
    const auto a = source(prior);
    const auto found = scan(a);
    check(found.size() == 1 && found.front().first == 3 && found.front().last == 5 &&
          found.front().value == "12", "arithmetic did not open a new exact integer");
    auto pooled = a;
    pooled.preloads.push_back({.register_name = "8", .value = found.front().value});
    pooled.items[3] = MachineItem::op(0x68, "reload");
    pooled.items.erase(pooled.items.begin() + 4);
    const auto flow = build_post_layout_control_flow(pooled.items);
    check(prove_integer_reload_at(pooled.items, flow, 3, 8, 0x12),
          "pooled operand lost its entry proof");
    check(!prove_integer_reload_at(pooled.items, flow, 3, 7, 0x12) &&
          !prove_integer_reload_at(pooled.items, flow, 3, 8, 0x13) &&
          !prove_integer_reload_at(pooled.items, flow, 4, 8, 0x12),
          "the final proof accepted a different register, consumer or position");
    const auto observations = run(a, 0);
    check(observations.front() == (prior == 0x10 ? "60," : "72,") &&
          observations == run(pooled, 0), "arithmetic operand changed the ROM result");
    pooled.items[2] = MachineItem::op(0x0e, "enter");
    const auto changed = build_post_layout_control_flow(pooled.items);
    check(changed.proved && !prove_integer_reload_at(pooled.items, changed, 3, 8, 0x12),
          "the source proof leaked across a change in entry mode");
  }
  for (int prior : {0x0a, 0x0c, 0x0e})
    check(scan(source(prior)).empty(), "fraction, exponent or suppressed lift accepted");
  auto annotated = source(0x10);
  annotated.items[3].roles = {"protected-digit"};
  check(scan(annotated).empty(), "annotated digit was treated as a private literal");
  auto overflow = source(0x10);
  overflow.items.insert(overflow.items.begin() + 3, 7, MachineItem::op(9, "digit"));
  check(scan(overflow).empty(), "accepted the suffix of a nine-digit entry");
}

void check_product_schedules() {
  // Same ordered product with the two reads exchanged, with the quotient
  // evaluated first, or with neutral transport inside the expression.
  for (const auto& schedule : std::vector<std::vector<int>>{
           {0x15,0x6c,0x68,0x14,0x13,0x12},
           {0x6c,0x68,0x14,0x13,0x14,0x15,0x14,0x12},
           {0x15,0x54,0x68,0x6c,0x13,0x54,0x12}}) {
    for (int sign : {-1,1}) {
      auto a = scaled(sign,"2");
      a.items.erase(a.items.begin()+5,a.items.begin()+10);
      std::size_t next = 5, divisor = 0, unit = 0;
      for (int c : schedule) {
        if (c == 0x6c) divisor = next;
        if (c == 0x68) unit = next;
        a.items.insert(a.items.begin()+static_cast<std::ptrdiff_t>(next++), MachineItem::op(c,"op"));
        if (c == 0x13)
          a.items.insert(a.items.begin()+static_cast<std::ptrdiff_t>(next++),
                         MachineItem::label("after_division"));
      }
      const auto shift = [&](std::size_t read) {
        const auto g = build_post_layout_control_flow(a.items);
        check(g.proved,"bad product schedule graph");
        return shift_decade_product_using(a.items,g,a.preloads,read,NumericRangeInputPolicy::Forget);
      };
      auto moved = shift(divisor);
      check(moved && moved->first == 5 && moved->last + 1 == next &&
            moved->items.size() == a.items.size(), "divisor did not identify the complete product");
      check(!shift(unit), "confused unit and denominator");
      auto b = a;
      b.items = moved->items;
      b.preloads.back().value = "47"; // the selector word really is free
      const auto before = run(a,0);
      check(before.front() == (sign == 1 ? "17," : "-3,") && before == run(b,0),
            "reordered product changed on ROM");
      std::swap(a.items[unit],a.items[divisor]);
      check(!shift(unit), "reversed quotient must not release its numerator");
    }
  }
}

void check_continuation_arms() {
  using mkpro::core::detail::can_bypass_stack_cell;
  using mkpro::core::detail::terminal_result_arm;
  auto alternative = [](int condition, const char* target) {
    LayoutSearchArtifact a;
    a.items = {MachineItem::op(0x61,"condition"), MachineItem::op(condition,"branch"),
               MachineItem::address(std::string(target)), MachineItem::label("first"),
               MachineItem::op(0x62,"positive"), MachineItem::op(0x50,"stop"),
               MachineItem::label("second"), MachineItem::op(0x63,"result")};
    a.items[5].stop_disposition = StopDisposition::Terminal;
    a.preloads = {{.register_name="1",.value="0"},{.register_name="2",.value="51"},
                  {.register_name="3",.value="3"},{.register_name="4",.value="4"}};
    return a;
  };
  auto a = alternative(0x59,"second");
  a.items.push_back(MachineItem::op(0x0b,"change sign"));
  a.items.push_back(MachineItem::op(0x50,"stop"));
  a.items.back().stop_disposition = StopDisposition::Terminal;
  const auto arm = terminal_result_arm(a.items,7);
  check(arm && arm->begin == 6 && arm->stop == 9, "isolated register result must move as a unit");
  for (int sign : {-1,1}) {
    a.preloads.front().value = std::to_string(sign);
    auto b = a;
    b.items[1] = MachineItem::op(0x5c,"inverted");
    b.items[2] = MachineItem::address(std::string("first"));
    std::rotate(b.items.begin()+3, b.items.begin()+static_cast<std::ptrdiff_t>(arm->begin),
                b.items.begin()+static_cast<std::ptrdiff_t>(arm->stop+1));
    const auto before = run(a,0);
    check(before.front() == (sign == 1 ? "51," : "-3,") && before == run(b,0),
          "moving a register display changed the selected result");
  }
  for (int c : {0x43,0x50,0x51,0x53,0x13}) {
    auto side = a;
    side.items[8] = MachineItem::op(c,"effect");
    if (c == 0x50) side.items[8].stop_disposition = StopDisposition::Resumable;
    check(!terminal_result_arm(side.items,7), "moved an effect or a second continuation");
  }
  a.items[5] = MachineItem::op(0x54,"open");
  check(!terminal_result_arm(a.items,7), "split an incoming fallthrough");

  for (bool live : {false,true}) {
    auto path = alternative(0x57,"second");
    path.items.push_back(MachineItem::label("suffix"));
    for (int i = 0; i < (live ? 1 : 4); ++i)
      path.items.push_back(MachineItem::op(0x64,"load"));
    for (int c : {0x10,0x49,0x69,0x69,0x69,0x69,0x50})
      path.items.push_back(MachineItem::op(c,"tail"));
    path.items.back().stop_disposition = StopDisposition::Terminal;
    const auto flow = build_post_layout_control_flow(path.items);
    check(flow.proved && can_bypass_stack_cell(path.items,flow,1,7) == !live,
          "two adjacent reads do not prove the lower lane dead");
    bool changed = false;
    for (int key : {0,1}) {
      path.preloads.front().value = std::to_string(key);
      auto bypass = path;
      bypass.items[2] = MachineItem::address(std::string("suffix"));
      changed |= run(path,0) != run(bypass,0);
    }
    check(changed == live, "ROM disagrees with bypass liveness");
  }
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
    check_reloadable_operands();
    check_decade_product();
    check_product_schedules();
    check_continuation_arms();
    // The selected sample carries twice the measured value, not a copy
    // of another register. Neutral cells may separate the guard operations.
    for (bool spaced : {false, true}) {
      auto measured = sample(4, 3, false, {0x66, 0x66, 0x10}, spaced);
      auto plans = reduction_payload_guard_layout_transactions(measured, CompileOptions{});
      check(!plans.empty(), "independent computed payload was not recognized");
      const auto& compact = plans.front().node;
      check(resolve_machine_items(compact.items).steps.size() + 1 ==
            resolve_machine_items(measured.items).steps.size(), "computed payload must save a cell");
      for (int count : {0, 1}) {
        const auto before = run(measured, count);
        check(before == run(compact, count), "computed payload changed ROM observations");
        check(before.front() == (count ? "6," : "0,"), "unexpected computed result");
      }
      for (const auto& expression : std::vector<std::vector<int>>{
               {0x66, 0x66, 0x11}, {0x67, 0x66, 0x10}, {0x62, 0x66, 0x10}}) {
        const auto dependent = sample(4, 3, false, expression, spaced);
        check(reduction_payload_guard_layout_transactions(dependent, CompileOptions{}).empty(),
              "zero or exchanged-home-dependent payload was accepted");
      }
    }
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
