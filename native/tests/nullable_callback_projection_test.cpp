#include "mkpro/core/unit_selector_layout.hpp"
#include "tic_tac_toe_4x4_opening_reference.hpp"
#include "mkpro/compiler.hpp"
#include "mkpro/core/compiler_static_proof_gate.hpp"
#include "mkpro/core/guarded_fallthrough.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/emit/lowering/proc_raw_setup.hpp"
#include "mkpro/core/selector_vacancy_layout.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/joint_representation_search.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/passes/contextual_copy_transport.hpp"
#include "mkpro/core/passes/selector_charge_literal_sinking.hpp"
#include "mkpro/core/passes/zero_underflow_constant.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"
#include "mkpro/core/resolved_address.hpp"
#include "mkpro/emulator/mk61.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mkpro {
std::optional<CompileOptions> completed_optimizer_options_for_testing(const CompileResult& result);
const CompileResult* before_boundary_fold_for_testing(const CompileResult& result);
bool refresh_proved_layout_annotations_for_testing(CompileResult& result,const CompileOptions& options);
}

using namespace mkpro;
using mkpro::tests::require;
namespace {
std::string compact(std::string value) {
  value.erase(std::remove_if(value.begin(),value.end(),[](unsigned char c){return std::isspace(c)!=0;}),value.end());
  std::replace(value.begin(),value.end(),',','.');
  return value;
}
std::vector<MachineItem> zero_entry_fixture() {
  std::vector<MachineItem> items;
  for(int i=0;i<28;++i)items.push_back(MachineItem::op(0x54,"padding"));
  items[0]=MachineItem::op(0x52,"return");
  items[1]=MachineItem::op(0x60,"recall");items[2]=MachineItem::op(0x60,"recall");
  items[3]=MachineItem::op(0x11,"subtract");items[4]=MachineItem::op(0x43,"store");
  items[5]=MachineItem::op(0x73,"zero edge");items[5].indirect_flow_targets=std::vector<IrTarget>{"entry"};
  items[6]=MachineItem::op(0x50,"stop");items[6].stop_disposition=StopDisposition::Terminal;
  items[20]=MachineItem::op(0x4a,"selector");
  items[20].roles={"selector-sunk-literal-id:test","selector-sunk-literal-value:1"};
  items[21]=MachineItem::op(1,"literal");
  for(int i=0;i<4;++i)items[static_cast<std::size_t>(22+i)]=MachineItem::op(0x61+i,"recall");
  items[26]=MachineItem::op(0x10,"add");items[27]=MachineItem::op(0x50,"stop");
  items[27].stop_disposition=StopDisposition::Terminal;
  items.insert(items.begin()+20,MachineItem::label("entry"));
  return items;
}
void guarded_precharge_proof() {
  // Two independent entries into the same leaf. The ordinary entry stores
  // its charged selector at 98. The normalized zero skips that store at 99.
  std::vector<MachineItem> code(105,MachineItem::op(0x54,"padding"));
  const auto put=[&](std::size_t i,int c){code[i]=MachineItem::op(c,"fixture");};
  put(0,0x52);put(1,0x61);put(2,0x62);put(3,0x11);
  put(4,0x4a);put(5,0x43);put(6,0x73);
  code[6].indirect_flow_targets=std::vector<IrTarget>{99};
  put(7,0x4a);put(8,0x51);code[9]=MachineItem::address(98);
  put(98,0x4a);code[98].roles={"selector-sunk-literal-id:sample",
      "selector-sunk-literal-value:1","selector-sunk-literal-coalesced"};
  put(99,0x61);put(100,0x62);put(101,0x63);put(102,0x64);put(103,0x10);put(104,0x8a);
  code[104].indirect_flow_targets=std::vector<IrTarget>{0};
  core::PostLayoutControlFlowOptions opts;opts.empty_return_target=1;
  const auto prove=[&](const auto& items){
    const auto flow=core::build_post_layout_control_flow(items,opts);
    return core::passes::proved_early_null_charge(items,flow,98,6)==4 &&
        core::passes::prove_selector_zero_flow_null_callback_entry(items,flow,99,6);
  };
  require(prove(code),"a killed speculative write must deliver the proven null callback");
  auto wrong=code;wrong[4]=MachineItem::op(0x49,"store to different home");
  require(!prove(wrong),"wrong private home must not authorize skipping the shared store");
  wrong=code;wrong[7]=MachineItem::op(0x6a,"observe speculative write");
  require(!prove(wrong),"observable fallthrough write must not acquire a null certificate");
  wrong=code;wrong[3]=MachineItem::op(0x61,"noncanonical word");
  require(!prove(wrong),"a coincidentally zero-looking input is not a normalized zero");
  wrong=code;wrong[0]=MachineItem::op(0x54,"not a callback return");
  require(!prove(wrong),"the split path must still return at physical zero");
}
void zero_entry_proof() {
  guarded_precharge_proof();
  const auto original=zero_entry_fixture();
  core::PostLayoutControlFlowOptions options;options.empty_return_target=1;
  const auto prove=[&](const std::vector<MachineItem>& items,bool final=false){
    return core::passes::prove_selector_zero_flow_sunk_literal_entry(items,
        core::build_post_layout_control_flow(items,options),21,5,final);
  };
  require(prove(original),"normalized equality edge must admit a deferred zero selector entry");
  require(!prove(original,true),"unplaced zero entry must not claim final address 99");
  auto changed=original;changed[3]=MachineItem::op(0x60,"unknown recall");
  require(!prove(changed),"a recalled or typed zero is not a canonical zero word proof");
  changed=original;changed[4]=MachineItem::op(0x42,"wrong selector store");
  require(!prove(changed),"zero X alone does not initialize the branch selector");
  changed=original;changed[5].opcode=0xe3;
  require(!prove(changed),"nonzero branch cannot inherit the zero-edge certificate");
  changed=original;changed[3].raw=true;
  require(!prove(changed),"opaque subtraction cannot supply normalization facts");
  changed=original;changed[26]=MachineItem::op(0x0f,"observe physical last-X");
  require(!prove(changed),"an observed displaced last-X must reject literal erasure");
}
void final_null_entry_proof() {
  auto items=zero_entry_fixture();
  items.insert(items.begin()+20,79,MachineItem::op(0x54,"padding"));
  auto call=MachineItem::op(0xaa,"null callback");
  call.indirect_flow_targets=std::vector<IrTarget>{"null-return"};
  items.insert(items.begin()+103,std::move(call));
  items.insert(items.begin(),MachineItem::label("null-return"));
  core::PostLayoutControlFlowOptions control;control.empty_return_target=1;
  const auto prove=[&](const std::vector<MachineItem>& candidate){
    return core::passes::prove_selector_zero_flow_null_callback_entry(candidate,
        core::build_post_layout_control_flow(candidate,control),101,6);
  };
  require(prove(items),"final semantic-zero entry must bind physical 99 and the actual null return at 00");
  auto changed=items;changed[1].raw=true;
  require(!prove(changed),"a raw command at 00 cannot certify the null-return ABI");
  changed=items;changed[1].opcode=0x54;
  require(!prove(changed),"a descriptive null-return label cannot replace the actual return command");
  changed=items;changed[4].opcode=0x60;
  require(!prove(changed),"typed or recalled zero must not inherit the normalized subtraction certificate");
  changed=items;changed.insert(changed.begin()+100,MachineItem::op(0x54,"stale placement"));
  require(!prove(changed),"moving the entry off physical 99 must invalidate its final certificate");
}
void ordinary_leaf_alias_annotations() {
  CompileResult result;result.implemented=true;
  result.items={MachineItem::op(0x52,"return"),MachineItem::op(0xaa,"call"),
      MachineItem::op(0x50,"stop"),MachineItem::label("first"),MachineItem::label("alias"),
      MachineItem::op(0x52,"first return"),MachineItem::label("second"),MachineItem::op(0x52,"second return")};
  result.items[1].comment="callee-hole indirect call; proof=fixture; leaf-targets=3:first,4:second";
  result.items[1].indirect_flow_targets=std::vector<IrTarget>{"alias","second"};
  result.items[2].stop_disposition=StopDisposition::Terminal;
  CompileOptions options;options.analysis=true;options.budget=999999;
  require(refresh_proved_layout_annotations_for_testing(result,options),
      "ordinary typed entry aliases must retain the historical annotation path");
  require(result.items[1].comment->find("leaf-targets=3:first,4:second")!=std::string::npos,
      "an ordinary label alias is not a new dispatch mode: "+result.items[1].comment.value_or("<missing>"));
  result.items.insert(result.items.begin(),MachineItem::label("null-alias"));
  result.items[2].indirect_flow_targets->push_back("null-alias");
  require(refresh_proved_layout_annotations_for_testing(result,options),
      "a conservative zero target without a semantic-zero entry must not perturb old annotations");
  require(result.items[2].comment->find("0:null-alias")==std::string::npos,
      "a typed target and descriptive label alone must not invent a proved null charge");
}
void register_domain_queries() {
  std::vector<MachineItem> items{MachineItem::op(0x61,"recall"),MachineItem::op(0x43,"store"),MachineItem::op(0x50,"stop")};
  items.back().stop_disposition=StopDisposition::Terminal;
  const std::vector<PreloadReport> preloads{{.register_name="1",.value="2.75"},{.register_name="2",.value="0x1E3"}};
  const auto flow=core::build_post_layout_control_flow(items);
  const auto lift=core::analyze_post_layout_automatic_entry_lift_with_indirect_store_facts(items,flow,100000);
  require(lift.has_value(),"register query fixture must have a complete entry-mode proof");
  const std::map<std::size_t,std::vector<int>> query{{1,{1,2,3}}};
  const auto proof=core::prove_post_layout_register_numeric_values(items,flow,*lift,query,&preloads);
  require(!proof.exhausted && !proof.values.empty(),"fractional register domain must be derived on the unchanged CFG");
  for(const auto& [state,regs]:proof.values){
    (void)state;
    require(regs.at(1).ordinary && regs.at(1).range && regs.at(1).range->lower==2 && regs.at(1).range->upper==3 && !regs.at(1).range->integral,
        "fractional value must not acquire an integral or canonical-word fact");
    require(!regs.at(2).ordinary,"a raw BCD word must not become an ordinary number");
    require(!regs.at(3).ordinary,"the query is before the store, not after it");
  }
  const auto exhausted=core::prove_post_layout_register_numeric_values(items,flow,*lift,query,&preloads,0);
  require(exhausted.exhausted && exhausted.values.empty(),"exhaustion must export no partial register facts");
  const auto invalid=core::prove_post_layout_register_numeric_values(items,flow,*lift,{{1,{15}}},&preloads);
  require(invalid.values.empty(),"stock register facts must never invent Rf");
}
void canonical_zero_rom() {
  for(const auto& seed:std::vector<std::string>{"0","-0","3.25","-6.5","9.9999999E98"}){
    std::vector<int> bytes(105,0x54);
    bytes[0]=0x52;bytes[1]=0x60;bytes[2]=0x60;bytes[3]=0x11;bytes[4]=0x43;bytes[5]=0x73;
    bytes[6]=9;bytes[7]=0x50;bytes[99]=0x4a;bytes[100]=0x50;
    emulator::MK61 machine;
    require(machine.load_program(bytes).diagnostics.empty(),"zero-edge ROM fixture must fit stock memory");
    machine.set_register("0",seed).press_sequence({"В/О","С/П"});
    // The calculator renders hexadecimal A as a dash: "-1" is counter A1.
    require(machine.run_until_stable(5000,6).stopped && machine.program_counter()=="-1",
        "normalized subtraction zero must select exactly physical 99: seed="+seed+
        " pc="+machine.program_counter()+" display="+machine.display_text());
    require(std::stod(compact(machine.read_register("a")))==0.0,"zero edge must deliver positive numeric zero to its callback store");
    require(std::stod(compact(machine.read_register("3")))==-99999999.0,"low selector underflow must preserve its sentinel write-back");
  }
}
std::vector<std::string> null_callback_rom(bool completion) {
  std::vector<int> bytes(24,0x54);
  bytes[0]=0x52;bytes[1]=5;bytes[2]=0x43;bytes[3]=0x0d;bytes[4]=0x4a;
  bytes[5]=0x53;bytes[6]=0x20;bytes[7]=0x63;bytes[8]=0x50;
  bytes[20]=completion?0xaa:0x52;bytes[21]=0xaa;bytes[22]=0x8a;
  emulator::MK61 machine;
  require(machine.load_program(bytes).diagnostics.empty(),"null callback ROM fixture must fit stock memory");
  for(const auto* reg:{"X","Y","Z","T","X1"})machine.set_register(reg,"-3.25");
  machine.press_sequence({"В/О","С/П"});
  require(machine.run_until_stable(5000,6).stopped && machine.program_counter()=="09",
      "two null calls and a null tail call must retain the exact outer return frame");
  std::vector<std::string> result;
  for(const auto* reg:{"X","Y","Z","T","X1","3"})result.push_back(machine.read_register(reg));
  machine.press("7");result.push_back(machine.display_text());
  return result;
}

std::vector<MachineItem> memory_abi_fixture() {
  std::vector<MachineItem> items;
  const auto op=[&](int code){items.push_back(MachineItem::op(code,"fixture"));};
  const auto label=[&](const std::string& name){items.push_back(MachineItem::label(name));};
  const auto call=[&](const std::string& name){op(0x53);items.push_back(MachineItem::address(name));};
  call("outer");op(0x43);op(2);op(0x41);op(0x61);call("body");op(0x44);op(0x63);op(0x64);op(0x50);
  items.back().stop_disposition=StopDisposition::Terminal;
  label("outer");call("producer");
  label("body");op(0x69);op(0x14);op(0x41);op(2);op(0x12);op(0x10);op(0x46);
  op(0x0d);op(0x0e);op(0x0e);op(0x0e);op(0x66);op(0x52);
  label("producer");op(0x62);op(0x52);
  return items;
}
std::vector<std::string> run_abi(const std::vector<MachineItem>& items,const std::vector<PreloadReport>& preloads) {
  const auto image=resolve_machine_items(items);require(image.diagnostics.empty(),"memory ABI fixture must resolve");
  std::vector<int> bytes;for(const auto& step:image.steps)bytes.push_back(step.opcode);
  emulator::MK61 machine;require(machine.load_program(bytes).diagnostics.empty(),"memory ABI fixture must fit stock ROM");
  for(const auto* reg:{"X","Y","Z","T","X1"})machine.set_register(reg,"-1.25");
  for(const auto& word:preloads)machine.set_register(word.register_name,word.value);
  machine.press_sequence({"В/О","С/П"});require(machine.run_until_stable(5000,6).stopped,"memory ABI fixture must return and stop");
  std::vector<std::string> state;
  for(const auto* reg:{"X","Y","Z","T","X1","1","2","3","4","6","9"})state.push_back(machine.read_register(reg));
  const auto terminal=std::find(bytes.begin(),bytes.end(),0x50);
  require(terminal!=bytes.end() && machine.program_counter()==format_address(
      static_cast<int>(terminal-bytes.begin())+1),"each layout must return to its own same terminal instruction");
  machine.press("7");state.push_back(machine.display_text());return state;
}
void memory_abi_proof_and_rom() {
  const auto original=memory_abi_fixture();
  const std::vector<PreloadReport> words{{.register_name="1",.value="2"},{.register_name="2",.value="3.25"},{.register_name="9",.value="0.5"}};
  core::PostLayoutControlFlowOptions control;control.empty_return_target=1;
  CompileOptions options;const core::passes::PassContext context{options};
  const auto candidates=[&](const std::vector<MachineItem>& items){
    std::map<std::string,int> origins;int address=0;
    for(const auto& item:items){if(item.kind==MachineItemKind::Label)origins.emplace(item.name,address);else ++address;}
    return core::passes::contextual_memory_backed_entry_candidates(raise_machine_to_ir(items),context,
        {.maximum_work=200000,.maximum_candidates=2,.maximum_copy_sites=8,.maximum_growth_cells=4,
         .control=&control,.encoded_target_origins=&origins,.runtime_preloads=&words});
  };
  const auto valid=candidates(original);require(valid.size()==1U,"memory ABI must compose one canonical caller with a physical return entry");
  const auto rewritten=lower_ir_to_machine(valid.front().transformation.ops);
  require(resolve_machine_items(rewritten).steps.size()+1U==resolve_machine_items(original).steps.size(),"memory ABI must remove one actual cell");
  const auto before=run_abi(original,words),after=run_abi(rewritten,words);
  std::string differences;
  for(std::size_t i=0;i<before.size();++i)if(before[i]!=after[i])
    differences+=" slot "+std::to_string(i)+" ["+before[i]+"] != ["+after[i]+"]";
  require(before==after,"memory ABI must preserve fractional arguments, all visible words, entry shadow and exact returns on ROM:"+differences);
  auto changed=original;
  const auto body=std::find_if(changed.begin(),changed.end(),[](const auto& item){return item.kind==MachineItemKind::Op&&item.opcode==0x69;});
  require(body!=changed.end(),"body fixture must exist");const auto index=static_cast<std::size_t>(body-changed.begin());
  changed[index].opcode=0x61;
  require(candidates(changed).empty(),"moving a store across an aliasing recall must reject");
  changed=original;changed[index+3U].opcode=0x0c;
  require(candidates(changed).empty(),"a body that observes displaced X2 must reject");
  changed=original;changed[3].opcode=0x67;
  require(candidates(changed).empty(),"an unknown source memory word must not inherit canonicality");
}


std::vector<MachineItem> memory_loop_fixture(int home,int count,bool overwrite) {
  const auto base=memory_abi_fixture();
  const auto tail=std::find_if(base.begin(),base.end(),[](const auto& item){return item.kind==MachineItemKind::Label&&item.name=="outer";});
  std::vector<MachineItem> items;
  const auto op=[&](int code){items.push_back(MachineItem::op(code,"loop fixture"));};
  const auto call=[&](const std::string& name){op(0x53);items.push_back(MachineItem::address(name));};
  call("outer");op(0x43);op(count);op(0x41);
  items.push_back(MachineItem::label("scan"));op(0x61);call("body");
  constexpr std::array<int,4> loops{0x5d,0x5b,0x58,0x5a};
  op(loops[static_cast<std::size_t>(home)]);items.push_back(MachineItem::address("scan"));
  op(0x61);op(0x44);
  if(overwrite){op(7);op(0x41);}
  op(0x63);op(0x64);op(0x50);items.back().stop_disposition=StopDisposition::Terminal;
  items.insert(items.end(),tail,base.end());
  for(auto& item:items)if(item.kind==MachineItemKind::Op){
    if(item.opcode==0x61)item.opcode=0x60+home;
    else if(item.opcode==0x41)item.opcode=0x40+home;
  }
  return items;
}
void recall_fl_epoch_proof_and_rom() {
  for(int home=0;home<4;++home)for(int count=1;count<=9;++count){
    const auto original=memory_loop_fixture(home,count,true);
    std::vector<PreloadReport> words{{.register_name="2",.value="3.25"},{.register_name="9",.value="0.5"}};
    if(home!=2)words.push_back({.register_name=std::to_string(home),.value="2"});
    core::PostLayoutControlFlowOptions control;control.empty_return_target=1;
    CompileOptions options;const core::passes::PassContext context{options};
    const auto candidates=[&](const std::vector<MachineItem>& items){
      std::map<std::string,int> origins;int address=0;
      for(const auto& item:items){if(item.kind==MachineItemKind::Label)origins.emplace(item.name,address);else ++address;}
      return core::passes::contextual_memory_backed_entry_candidates(raise_machine_to_ir(items),context,
          {.maximum_work=200000,.maximum_candidates=2,.maximum_copy_sites=8,.maximum_growth_cells=4,
           .control=&control,.encoded_target_origins=&origins,.runtime_preloads=&words});
    };
    const auto valid=candidates(original);
    require(valid.size()==1U,"all nine positive rows and each FL home must admit the independent recall/FL word relation: home="+
        std::to_string(home)+" count="+std::to_string(count));
    require(run_abi(original,words)==run_abi(lower_ir_to_machine(valid.front().transformation.ops),words),
        "canonical and denormalized positive FL epochs must preserve actual ROM behavior");
    if(count==4){
      require(candidates(memory_loop_fixture(home,count,false)).empty(),"a physical-word observation before overwrite must reject FL view equality");
      auto changed=original;changed[3].opcode=0x67;words.push_back({.register_name="7",.value="2.5"});
      require(candidates(changed).empty(),"fractional counters must not inherit the positive integral FL relation");
      words.back().value="0x1E3";
      require(candidates(changed).empty(),"raw counter words must not inherit ordinary numeric equivalence");
    }
  }
}
std::vector<MachineItem> zero_literal_fixture(bool normalized=true,bool last_x=false,bool shadow=false) {
  std::vector<MachineItem> items;
  const auto op=[&](int code){items.push_back(MachineItem::op(code,"literal fixture"));};
  op(0x60);op(0x60);op(normalized?0x11:0x10);
  op(0x57);items.push_back(MachineItem::address("literal"));
  op(0x51);items.push_back(MachineItem::address("done"));
  items.push_back(MachineItem::label("literal"));
  for(int i=0;i<8;++i)op(9);
  op(0x0b);op(0x43);
  if(last_x){op(0x0f);op(0x4e);}
  if(shadow){op(0x0c);op(7);op(0x4e);}
  for(int home=6;home<=9;++home)op(0x60+home);
  op(0x10);items.push_back(MachineItem::label("done"));op(0x50);
  items.back().stop_disposition=StopDisposition::Terminal;
  return items;
}
void zero_literal_rematerialization_and_rom() {
  const auto original=zero_literal_fixture();
  const auto rewrite=[](const std::vector<MachineItem>& items){
    return core::passes::rematerialize_zero_underflow_constant(raise_machine_to_ir(items),{});
  };
  const auto result=rewrite(original);
  const auto changed=lower_ir_to_machine(result.ops);
  require(result.applied==1 && changed.size()+8U==original.size(),
      "a proved canonical-zero decimal literal must release eight cells without a preload owner");
  for(const auto& seed:std::vector<std::string>{"0","3.25","-6.5","9.9999999E98"}){
    const std::vector<PreloadReport> words{{.register_name="0",.value=seed},
        {.register_name="6",.value="2"},{.register_name="7",.value="3"},
        {.register_name="8",.value="4"},{.register_name="9",.value="5"}};
    require(run_abi(original,words)==run_abi(changed,words),
        "inline literal and self-indexed zero underflow must preserve full ROM observations and future entry: "+seed);
  }
  require(rewrite(zero_literal_fixture(false)).applied==0,
      "a numerical zero guess without a normalization certificate must not rematerialize the literal");
  require(rewrite(zero_literal_fixture(true,true)).applied==0,
      "the literal's different physical last-X must remain observable when saved before convergence");
  require(rewrite(zero_literal_fixture(true,false,true)).applied==0,
      "live decimal-entry shadow state must reject literal rematerialization");
  auto split=original;split.insert(split.begin()+12,MachineItem::label("interior"));
  require(rewrite(split).applied==0,"an interior addressable literal boundary must reject the replacement");

  auto pooled=original;
  pooled.erase(pooled.begin()+8,pooled.begin()+17);
  pooled.insert(pooled.begin()+8,MachineItem::op(0x6c,"constant recall"));
  auto writer=MachineItem::op(0xb7,"unrelated indexed store");
  writer.indirect_memory_targets=std::vector<int>{6};
  pooled.insert(pooled.begin(),std::move(writer));
  const std::map<std::string,std::string> immutable{{"c","-99999999"}};
  auto code=raise_machine_to_ir(pooled);
  require(core::passes::rematerialize_zero_underflow_constant(code,immutable).applied==1,
      "an already certified typed memory alias must retain the historical pooled-word optimization");
  code.front().meta.indirect_memory_targets.reset();
  require(core::passes::rematerialize_zero_underflow_constant(code,immutable).applied==0,
      "an unresolved indexed writer must not grant constant-pool immutability");
  core::PostLayoutControlFlowOptions control;control.empty_return_target=1;
  const auto flow=core::build_post_layout_control_flow(pooled,control);
  const auto with_aliases=core::passes::rematerialize_zero_underflow_constant(
      code,immutable,AddressSpaceModel::Standard,&flow);
  require(with_aliases.applied==1,"an exact disjoint indexed-store alias must retain the old pooled-word theorem");
  std::string pointer;
  for(int value=1;value<=99 && pointer.empty();++value){
    const auto address=core::evaluate_indirect_address("7",std::to_string(value),core::IndirectOperationKind::Memory);
    if(address && address->memory_target==6)pointer=std::to_string(value);
  }
  require(!pointer.empty(),"the ROM alias fixture must have a concrete stock R6 memory selector");
  const std::vector<PreloadReport> pooled_words{{.register_name="0",.value="3.25"},
      {.register_name="c",.value="-99999999"},{.register_name="7",.value=pointer},
      {.register_name="8",.value="4"},{.register_name="9",.value="5"}};
  require(run_abi(pooled,pooled_words)==run_abi(lower_ir_to_machine(with_aliases.ops),pooled_words),
      "the contextual pooled rewrite must preserve actual ROM words and the unrelated indexed write");
  pooled.front().indirect_memory_targets=std::vector<int>{6,12};
  const auto aliased=core::build_post_layout_control_flow(pooled,control);
  require(core::passes::rematerialize_zero_underflow_constant(code,immutable,
      AddressSpaceModel::Standard,&aliased).applied==0,
      "a possible write into the pool must invalidate its immutability certificate");
}
void guarded_decimal_entry_contract() {
  using namespace mkpro::core;
  std::vector<MachineItem> items{MachineItem::op(0x7a,"conditional indirect"),
      MachineItem::op(4,"4"), MachineItem::label("units"), MachineItem::op(2,"2"),
      MachineItem::op(0x41,"store"), MachineItem::label("done"), MachineItem::op(0x50,"stop")};
  items.back().stop_disposition = StopDisposition::Terminal;
  items.front().indirect_flow_targets = std::vector<IrTarget>{std::string("done")};
  const auto safe = build_post_layout_control_flow(items);
  require(post_layout_only_sequential_entries(safe,2,3),
      "an indirect edge to a different command does not enter the guarded literal");
  auto external = safe;
  external.external_entries.front().entry.address = 2;
  require(!post_layout_only_sequential_entries(external,2,3),
      "an external entry in the middle of the literal is a real bypass");
  items.front().indirect_flow_targets = std::vector<IrTarget>{std::string("units")};
  const auto unsafe = build_post_layout_control_flow(items);
  require(unsafe.proved && !post_layout_only_sequential_entries(unsafe,2,3),
      "a proved indirect transfer to the second digit must still be rejected");
  items.front().indirect_flow_targets.reset();
  require(!post_layout_only_sequential_entries(build_post_layout_control_flow(items),2,3),
      "unknown indirect targets cannot certify a guarded entry");
}

bool transported_step_matches(const mkpro::ResolvedStep& stock,
                              const mkpro::ResolvedStep& expanded) {
  if (stock.address != expanded.address || stock.address_target != expanded.address_target)
    return false;
  // -1 is not a byte. A virtual logical target can become encodable in the
  // expanded address space. All real bytes, including formal aliases, must stay put.
  if (stock.opcode != -1 && stock.opcode != expanded.opcode)
    return false;
  if (!stock.address_target)
    return stock.opcode >= 0 && stock.opcode <= 0xff;
  const auto target = mkpro::resolved_step_target(stock, mkpro::AddressSpaceModel::Standard);
  return target && target == mkpro::resolved_step_target(
      expanded, mkpro::AddressSpaceModel::Mk61SMiniExpanded);
}

void transport_encoding_contract() {
  using mkpro::tests::require;
  mkpro::ResolvedStep stock;
  stock.opcode = -1;
  stock.address_target = mkpro::LogicalCodeAddress{111};
  auto expanded = stock;
  require(!transported_step_matches(stock, expanded),
          "an encodable target cannot remain virtual on the expanded model");
  expanded.opcode = 0xb1;
  require(transported_step_matches(stock, expanded),
          "the last expanded cell must encode the same logical target");
  expanded.opcode = 0xb0;
  require(!transported_step_matches(stock, expanded), "wrong physical address byte");
  expanded.address_target = mkpro::LogicalCodeAddress{110};
  require(!transported_step_matches(stock, expanded), "changed logical destination");
  expanded.opcode = 0xb1;
  expanded.address_target = mkpro::FormalCodeAddress{0xb1};
  require(!transported_step_matches(stock, expanded), "formal substitution for a logical target");
  stock.address_target = mkpro::LogicalCodeAddress{112};
  expanded = stock;
  require(transported_step_matches(stock, expanded), "target beyond both physical memories");
  expanded.address_target = mkpro::LogicalCodeAddress{113};
  require(!transported_step_matches(stock, expanded), "different targets with identical sentinels");
  stock.address_target.reset();
  require(!transported_step_matches(stock, stock), "untyped virtual operand");
  stock.opcode = 0x52;
  expanded = stock;
  expanded.opcode = 0x53;
  require(!transported_step_matches(stock, expanded), "changed instruction byte");
  expanded = stock;
  ++expanded.address;
  require(!transported_step_matches(stock, expanded), "moved instruction");

  // A logical call enters the expanded window. Its nested indirect call
  // stops for input with both the low and high return PCs still live.
  using namespace mkpro::core;
  std::vector<MachineItem> code;
  const auto emit = [&](int op) { code.push_back(MachineItem::op(op, opcode_by_code(op).name)); };
  emit(0x53);
  code.push_back(MachineItem::address(std::string("outer")));
  emit(0x50);
  code.back().stop_disposition = StopDisposition::Terminal;
  while (code.size() < 10U) emit(0x54);
  emit(0x50);
  code.back().stop_disposition = StopDisposition::Resumable;
  emit(0x52);
  while (code.size() < 110U) emit(0x54);
  code.push_back(MachineItem::label("outer"));
  emit(0xa7);
  code.back().indirect_flow_targets = std::vector<IrTarget>{10};
  emit(0x52);
  const auto transfer = [&](const std::vector<MachineItem>& items) {
    return transport_layout_search_artifact(
        {items, {{.register_name = "7", .value = "10"}}, {}},
        FeatureProfile::Standard, FeatureProfile::Mk61SMiniExpanded);
  };
  const auto physical = transfer(code);
  require(physical.has_value(), "both live return frames must transfer across the window");
  CompileOptions target;
  target.feature_profile = FeatureProfile::Mk61SMiniExpanded;
  const auto image = resolve_machine_items(physical->items, target);
  require(image.diagnostics.empty() && image.steps.size() == 112U && image.steps[1].opcode == 0xb0,
          "logical entry at 110 must become the ordinary B0 operand");
  PostLayoutControlFlowOptions control;
  control.address_space_model = AddressSpaceModel::Mk61SMiniExpanded;
  const auto graph = build_post_layout_control_flow(physical->items, control);
  require(graph.proved && graph.external_entries.size() == 2U &&
              graph.external_entries.back().formal_opcode == 0x11 &&
              graph.external_entries.back().formal_return_stack ==
                  std::vector<std::optional<int>>{0x02, 0xb1},
          "resume must preserve both physical return addresses, including B1");
  // A literal B0 is not the same request as the logical address 110.
  // Both destinations are executable, but on stock this byte enters PC 05.
  code[5] = MachineItem::op(0x52, opcode_by_code(0x52).name);
  code[1] = MachineItem::address(5);
  code[1].formal_opcode = 0xb0;
  require(!transfer(code), "an explicit short-side entry may not become an ordinary high PC");
}

void temporary_selector_call_contract() {
  using namespace mkpro;
  using namespace mkpro::core;
  using mkpro::tests::require;
  PostLayoutControlFlowOptions control;
  control.address_space_model = AddressSpaceModel::Mk61SMiniExpanded;
  control.empty_return_target = 1;
  std::vector<MachineItem> code;
  const auto emit = [&](int op) { code.push_back(MachineItem::op(op, opcode_by_code(op).name)); };
  for (int op : {0x52, 0x61, 0x62, 0x63, 0x64, 0x10, 0x48, 0x53}) emit(op);
  code.push_back(MachineItem::address(std::string("leaf")));
  emit(0x50);
  code.back().stop_disposition = StopDisposition::Terminal;
  while (code.size() < 111U) emit(0x54);
  code.push_back(MachineItem::label("leaf"));
  for (int op : {0x68, 0x10, 0x52}) emit(op);

  const std::set<std::string> reserved{"7", "9", "a", "b", "c", "d", "e"};
  const auto seeds_for = [&](const auto& items, bool rf) {
    const auto graph = build_post_layout_control_flow(items, control);
    require(graph.proved, "spare-register fixture must have valid control flow");
    return prepare_selector_vacancy_layout_seeds(items, {}, graph, control, rf, reserved);
  };
  require(seeds_for(code, false).empty(), "an allocator without Rf cannot move the temporary");
  auto live = code;
  live[1] = MachineItem::op(0x68, opcode_by_code(0x68).name);
  require(seeds_for(live, true).empty(), "the initial temporary value is read before its store");
  auto aliased = code;
  aliased[1] = MachineItem::op(0xda, opcode_by_code(0xda).name);
  aliased[1].indirect_memory_targets = std::vector<int>{8};
  require(seeds_for(aliased, true).empty(), "indirect reads must pin the physical home");

  const auto seeds = seeds_for(code, true);
  require(seeds.size() == 1 && seeds.front().moved_temporary && seeds.front().vacant == "8",
          "a killed incoming value can move to Rf without a fictitious preload");
  const auto before = build_post_layout_control_flow(code, control);
  const auto closed = pack_vacant_selector_call(seeds.front(), before, control);
  require(closed && closed->items.size() + 1 == code.size() &&
              closed->items[6].opcode == 0x4f && closed->items[7].opcode == 0xa8 &&
              closed->items[closed->items.size() - 3].opcode == 0x6f &&
              closed->preloads.size() == 1 && closed->preloads.front().register_name == "8" &&
              closed->preloads.front().value == "B0",
          "removing the operand must rebind the call to B0, not B1 or decimal 110");
  auto occupied = seeds.front();
  occupied.preloads.push_back({.register_name = "8", .value = "17"});
  require(!pack_vacant_selector_call(occupied, before, control),
          "an already occupied setup register cannot become a selector");
  auto far = code;
  far.insert(far.begin() + 111, 2, MachineItem::op(0x54, opcode_by_code(0x54).name));
  const auto distant = seeds_for(far, true);
  require(distant.size() == 1 && !pack_vacant_selector_call(
              distant.front(), build_post_layout_control_flow(far, control), control),
          "the destination after shortening is still outside expanded memory");

  // Stock ROM projects B0 onto its short side. Probe only the encoded word
  // and repeated addressing here; the expanded physical PC is checked above.
  CompileOptions options;
  options.feature_profile = FeatureProfile::Mk61SMiniExpanded;
  const auto setup = mkpro::core::emit::lowering::compile_setup_program_with_preloads(
      {}, {}, closed->preloads, options);
  const auto& word = closed->preloads.front();
  SetupProgramReport original;
  for (int c : {0x41, 0x02, 0x61, 0x12, 0x42, 0x50}) {
    original.steps.push_back(build_resolved_step(static_cast<int>(original.steps.size()),
                                                 c, opcode_by_code(c).name));
  }
  auto extended = original;
  extended.steps.insert(extended.steps.begin() + 1, setup.steps.begin(), setup.steps.end() - 1);
  for (std::size_t i = 0; i < extended.steps.size(); ++i)
    extended.steps[i].address = static_cast<int>(i);
  require(selector_setup_extension_proved(original, extended, word, options),
          "a captured input and fresh suffix operands must survive adding the selector");
  auto unsafe = original;
  unsafe.steps[1].opcode = 0x10;
  auto consuming = extended;
  consuming.steps[setup.steps.size()].opcode = 0x10;
  require(!selector_setup_extension_proved(unsafe, consuming, word, options),
          "a suffix must not observe stack lanes clobbered by the new setup");
  auto corrupt = extended;
  corrupt.steps[1].opcode = 0x07;
  require(!selector_setup_extension_proved(original, corrupt, word, options),
          "the installation must produce exactly the certified address word");
  std::vector<int> bytes;
  for (const auto& step : setup.steps) bytes.push_back(step.opcode);
  require(bytes.size() <= 15U, "B0 must save at least three cells including the setup stop");
  const auto probe = [](std::vector<int> program) {
    // Also expose the post-store entry shadow before any user intervention.
    program.back() = 0x0a;
    program.insert(program.end(), {0x49, 0x50});
    emulator::MK61 machine;
    require(machine.load_program(program).diagnostics.empty(), "load selector stack probe");
    machine.press_sequence({"9", "В↑", "5", "В↑", "3", "В↑", "7", "В↑", "В/О", "С/П"});
    require(machine.run_until_stable(1500, 5).stopped, "selector stack probe must stop");
    std::vector<std::string> seen;
    for (const auto* reg : {"8", "9", "x", "y", "z", "t"})
      seen.push_back(machine.read_register(reg));
    return seen;
  };
  require(probe(bytes) == probe({1, 2, 0, 0x0e, 9, 9, 0, 0x39, 0x48, 0, 0x68, 0x14,
                                 0x54, 0x0c, 0x0c, 2, 0x48, 0x50}),
          "normalizing a selector must preserve the splice's stack and entry shadow");
  emulator::MK61 calc;
  require(!bytes.empty() && calc.load_program(bytes).diagnostics.empty(), "selector setup loads");
  calc.press_sequence({"\u0412/\u041e", "\u0421/\u041f"});
  require(calc.run_until_stable(3000, 8).stopped && calc.read_register("8").starts_with("L0,"),
          "setup must synthesize the raw B0 word");
  require(calc.load_program({0x52, 0xa8, 0xa8, 0x50, 0x54, 0x61, 0x52}).diagnostics.empty(),
          "short-side ROM probe loads");
  calc.set_register("1", "77");
  calc.press_sequence({"\u0412/\u041e", "\u0421/\u041f"});
  require(calc.run_until_stable(3000, 8).stopped && calc.program_counter() == "04" &&
              calc.display_text().starts_with("77,") && calc.read_register("8").starts_with("000000L0,"),
          "repeated calls must retain both selector nibbles and return normally");
}

void require_transported_listing(const mkpro::CompileResult& stock,
                                 const mkpro::CompileResult& delivered,
                                 const mkpro::CompileOptions& options) {
  using namespace mkpro;
  using namespace mkpro::core;
  using mkpro::tests::require;
  const auto lifted = transport_layout_search_artifact(
      {stock.items, stock.preloads, stock.optimizations},
      FeatureProfile::Standard, FeatureProfile::Mk61SMiniExpanded);
  require(lifted.has_value(), "selected stock root must transfer independently");
  const auto steps = resolve_machine_items(lifted->items, options).steps;
  require(steps.size() == stock.steps.size(), "memory transport must preserve program size");
  for (std::size_t i = 0; i < steps.size(); ++i)
    require(transported_step_matches(stock.steps[i], steps[i]),
            "memory transport changed command or target at " + std::to_string(i));

  if (std::any_of(delivered.optimizations.begin(), delivered.optimizations.end(),
                  [](const auto& opt) { return opt.name == "signed-terminal-continuation-fold"; })) {
    require(steps.size() >= 5 && steps.size() == delivered.steps.size() + 1 &&
                stock.setup_program && delivered.setup_program &&
                delivered.preloads.size() == lifted->preloads.size() + 1 &&
                std::equal(lifted->preloads.begin(), lifted->preloads.end(), delivered.preloads.begin()),
            "the terminal fold may add only its immutable data word");
    const auto& word = delivered.preloads.back();
    require(word.register_name == "f" && word.value == "-1.0" &&
                selector_setup_extension_proved(*stock.setup_program, *delivered.setup_program,
                                                 word, options),
            "the terminal unit must be installed without bypassing the opening guard");
    const auto at = steps.size() - 4;
    require(steps[at].opcode == 0x32 && steps[at+1].opcode == 0x0b &&
                steps[at+2].opcode == 0 && steps[at+3].opcode == 0x50,
            "only sign, negate, zero and terminal stop may form the suffix");
    for (std::size_t j = 0; j < delivered.steps.size(); ++j) {
      const auto& old = steps[j + (j > at ? 1U : 0U)];
      const auto& now = delivered.steps[j];
      require(now.address == static_cast<int>(j) && now.address_target == old.address_target &&
                  now.opcode == (j == at ? 0x6f : old.opcode),
              "terminal substitution changed an unrelated instruction at " + std::to_string(j));
    }
    const auto owner = completed_optimizer_options_for_testing(delivered);
    auto changed = delivered;
    changed.preloads.back().value = "1.0";
    require(owner && !optimizer_static_proof_gate_rejection_reason_for_testing(*owner, delivered) &&
                optimizer_static_proof_gate_rejection_reason_for_testing(*owner, changed),
            "a positive preload must not certify a negative display marker");
    return;
  }
  if (std::any_of(delivered.optimizations.begin(), delivered.optimizations.end(),
                  [](const auto& opt) { return opt.name == "exact-remainder-shared-return"; })) {
    require(steps.size() >= 12U && steps.size() == delivered.steps.size() + 1 &&
                stock.setup_program && delivered.setup_program &&
                delivered.setup_program->steps.size() <= 91U &&
                delivered.preloads.size() == lifted->preloads.size() + 1,
            "the distributed remainder needs one fewer cell and one new address word");
    const auto& word = delivered.preloads.back();
    require(word.register_name == "8" &&
                selector_setup_extension_proved(*stock.setup_program, *delivered.setup_program, word,
                                                options),
            "the exact tail must have a certified installer extension");
    require(std::equal(lifted->preloads.begin(), lifted->preloads.end(), delivered.preloads.begin()),
            "sharing a return must not replace any input word");
    const auto target = static_cast<std::size_t>(std::stoi(word.value));
    const auto end = steps.size() - 5;
    require(target + 1 < end && steps[target].opcode == 0x10 && steps[target + 1].opcode == 0x52 &&
                steps[end].opcode == 1 && steps[end + 1].opcode == 0x10 &&
                steps[end + 3].opcode == 0x12 && steps[end + 4].opcode == 0x52,
            "the borrowed entry must execute the original addition and return");
    bool moved_read = false, moved_write = false;
    for (std::size_t i = 0; i < end; ++i) {
      const auto& old = steps[i];
      const auto& now = delivered.steps[i];
      int expected = old.opcode;
      if (!old.address_target && expected == 0x48) {
        expected = 0x4f;
        moved_write = true;
      }
      if (!old.address_target && expected == 0x68) {
        expected = 0x6f;
        moved_read = true;
      }
      require(now.address == old.address && now.opcode == expected &&
                  now.address_target == old.address_target,
              "unrelated command changed at " + std::to_string(i));
    }
    const auto width = steps[end + 2].opcode;
    require(moved_read && moved_write && delivered.steps[end].opcode == width &&
                delivered.steps[end + 1].opcode == 0x12 && delivered.steps[end + 2].opcode == width &&
                delivered.steps[end + 3].opcode == 0x88,
            "only the verified temporary move and factored arithmetic tail are allowed");
    auto broken = delivered;
    broken.preloads.back().value = std::to_string(target + 1);
    const auto owner = completed_optimizer_options_for_testing(delivered);
    require(owner && !optimizer_static_proof_gate_rejection_reason_for_testing(*owner, delivered) &&
                optimizer_static_proof_gate_rejection_reason_for_testing(*owner, broken),
            "sharing must preserve all charges and reject jumping past the addition");
    return;
  }
  // A complete projected listing can be transported without any remaining
  // direct tail call. Require exact identity, not merely equal size, and
  // independently re-certify the replacement selector on the expanded ROM.
  if (delivered.steps.size() == steps.size()) {
    require(stock.steps.size() <= 113U &&
        std::any_of(stock.optimizations.begin(), stock.optimizations.end(),
             [](const auto& opt) {return opt.name=="joint-unit-selector-layout";}),
        "unpacked transfer requires the independently projected stock root");
    require(delivered.preloads == lifted->preloads && delivered.setup_program &&
            delivered.setup_program->steps.size() <= 112U,
            "an exact transport may not change selector words");
    for (std::size_t i=0; i<steps.size(); ++i)
      require(steps[i].opcode==delivered.steps[i].opcode &&
              steps[i].address_target==delivered.steps[i].address_target &&
              steps[i].address==delivered.steps[i].address,
              "transport changed a projected instruction");
    bool checked=false;
    for (std::size_t i=0;i<delivered.items.size();++i)
      if (delivered.items[i].kind==MachineItemKind::Op &&
          delivered.items[i].opcode>=0x47 && delivered.items[i].opcode<=0x4e &&
          prove_unit_selector_entry(delivered,options,i)) checked=true;
    require(checked,"the projected word must be proved under the delivered model");
    return;
  }

  // Check the post-transport optimization separately. Account for each
  // changed instruction, not merely the new length or reported pass name.
  require(delivered.steps.size() + 1 == steps.size(), "one address operand must disappear");
  require(std::any_of(delivered.optimizations.begin(), delivered.optimizations.end(),
                      [](const auto& item) { return item.name == "temporary-selector-call"; }),
          "the packed target must report its additional allocation and call rewrite");
  std::size_t removed = 0;
  bool load = false, store = false;
  for (std::size_t j = 0; j < delivered.steps.size(); ++j) {
    const auto& from = steps[j + removed];
    const auto& to = delivered.steps[j];
    require(to.address == static_cast<int>(j), "physical command numbering must remain dense");
    if (from.opcode == 0x53 && !from.address_target && to.opcode == 0xa8) {
      require(!removed && j + 1 < steps.size() &&
                  resolved_step_target(steps[j + 1], AddressSpaceModel::Mk61SMiniExpanded) == 111,
              "only the direct call to the original B1 destination may be packed");
      ++removed;
    } else if (from.opcode == 0x48 || from.opcode == 0x68) {
      require(to.opcode == from.opcode + 7 && !to.address_target,
              "all temporary references must move to Rf");
      load |= from.opcode == 0x68;
      store |= from.opcode == 0x48;
    } else {
      require(from.opcode == to.opcode && from.address_target == to.address_target,
              "unexpected command or target change at " + std::to_string(j));
    }
  }
  require(removed && load && store, "the selector needs both the evacuated data and a packed call");
  require(std::count_if(delivered.preloads.begin(), delivered.preloads.end(), [](const auto& word) {
            return word.register_name == "8" && word.value == "B0";
          }) == 1, "the expanded call must receive the relocated selector word");
  require(delivered.setup_program && delivered.setup_program->steps.size() <= 112U,
          "the expanded installation must fit the selected hardware");
  const auto& word = *std::find_if(delivered.preloads.begin(), delivered.preloads.end(),
      [](const auto& value) { return value.register_name == "8"; });
  require(stock.setup_program && selector_setup_extension_proved(
              *stock.setup_program, *delivered.setup_program, word, options),
          "the actual installer preserves the keyboard contract");
  auto tampered = *delivered.setup_program;
  const auto branch = std::find_if(tampered.steps.begin(), tampered.steps.end(),
      [](const auto& step) { return step.address_target.has_value(); });
  require(branch != tampered.steps.end(), "the input guard must be present");
  branch->opcode = 0;
  branch->address_target = LogicalCodeAddress{0};
  require(!selector_setup_extension_proved(*stock.setup_program, tampered, word, options),
          "an apparently well-encoded branch may not bypass the input contract");
}

void retained_source_variant(const std::string& variant) {
  std::ifstream input(std::string(MKPRO_CALLBACK_REPO_ROOT) + "/examples/tic-tac-toe-4x4.mkpro");
  require(input.good(), "the stock source must be available");
  std::string source{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  const auto replace = [&](const std::string& part, const std::string& replacement) {
    const auto pos = source.find(part);
    require(pos != std::string::npos && source.find(part, pos + part.size()) == std::string::npos,
            "ambiguous source variation: " + part);
    source.replace(pos, part.size(), replacement);
  };
  if (variant == "permutation") {
    replace("slot = x\n            best_y = y", "best_y = y\n            slot = x");
  } else if (variant == "helper") {
    replace("preview(grid_norm(best_y))", "preview(report_row(best_y))");
    replace("  fn occupied_cell() {",
            "  fn report_row(arg) {\n    return grid_wrap(int(arg), 4)\n  }\n\n  fn occupied_cell() {");
  } else if (variant == "temporary") {
    replace("    best_y: packed = 0", "    best_y: packed = 0\n    final_row: packed");
    replace("preview(grid_norm(best_y))", "final_row = grid_wrap(best_y, 4)\n    preview(final_row)");
  } else if (variant == "blocks") {
    const auto a = source.find("  fn draw() {");
    const auto b = source.find("  fn occupied_cell() {");
    const auto end = source.find("  loop {");
    require(a < b && b < end && end != std::string::npos, "expected two complete independent rules");
    source.replace(a, end - a, source.substr(b, end - b) + source.substr(a, b - a));
    replace("slot = x\n            best_y = y", "best_y = y\n            slot = x");
    replace("if score == best_score {", "unless score != best_score {");
  } else {
    require(variant == "inverted", "unknown retained observation test");
    replace("if score == best_score {", "unless score != best_score {");
    replace("preview(grid_norm(best_y))", "preview( grid_norm( best_y ) ) // row kept on stack");
    replace("fn draw() {", "fn exhausted() {");
    replace("      draw()", "      exhausted()");
  }
  const auto deferred = core::defer_retained_payload_preview(source);
  require(deferred && deferred->field == "best_y" && deferred->coordinate == "y",
          "the changed source must still identify the actual saved value");
  CompileOptions options;
  options.ordinary_decimal_keyboard_input = true;
  options.budget = 105;
  const auto result = compile_source(source, options);
  std::cout << "4x4 " << variant << ": " << result.steps.size() << " main, "
            << (result.setup_program ? result.setup_program->steps.size() : 0U)
            << " setup cells" << std::endl;
  require(result.implemented && result.diagnostics.empty() &&
              result.feature_profile == FeatureProfile::Standard &&
              result.steps.size() <= 105 && result.setup_program &&
              result.setup_program->steps.size() <= 105,
          "the variant must fit stock hardware, including its separate setup");
  require(std::any_of(result.optimizations.begin(), result.optimizations.end(),
                      [](const auto& opt) { return opt.name == "retained-payload-return"; }),
          "the variant must discharge the retained observation");
  const auto owner = completed_optimizer_options_for_testing(result);
  require(owner && !optimizer_static_proof_gate_rejection_reason_for_testing(*owner, result),
          "the delivered variant must pass its own static gate");
  tests::require_4x4_openings_on_rom(result);
}

void achieved_game_size() {
  const std::string path=std::string(MKPRO_CALLBACK_REPO_ROOT)+"/examples/tic-tac-toe-4x4.mkpro";
  std::ifstream stream(path);require(stream.good(),"actual unchanged game source must be available");
  const std::string source{std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>()};
  CompileOptions options;options.analysis=true;options.budget=999999;options.ordinary_decimal_keyboard_input=true;
  const auto result=compile_source(source,options);
  require(result.implemented && result.diagnostics.empty(),"actual game must compile without diagnostics");
  require(result.setup_program.has_value(),"the playable artifact must include its opening installer");
  require(result.setup_program->steps.size() <= 101U,
          "the addressed coefficient, both eight-digit preloads and the mode guard must fit");
  std::cout<<"4x4 stock ordinary-decimal: "<<result.steps.size()<<" main, "
           <<result.setup_program->steps.size()<<" setup cells\n";
  if(const auto* dump=std::getenv("MKPRO_NATIVE_CALLBACK_ARTIFACT_DUMP")){
    std::ofstream out(dump);out<<"{\"items\":"<<machine_items_to_json(result.items)<<",\"preloads\":[";
    bool first=true;
    for(const auto& word:result.preloads){
      if(!first)out<<',';first=false;
      out<<"{\"register_name\":"<<std::quoted(word.register_name)<<",\"value\":"<<std::quoted(word.value);
      if(word.retunable_natural_fractional_prefix)out<<",\"retunable_natural_fractional_prefix\":"<<std::quoted(*word.retunable_natural_fractional_prefix);
      if(word.lowered_data_value)out<<",\"lowered_data_value\":"<<std::quoted(*word.lowered_data_value);
      out<<'}';
    }
    out<<"]}";
  }
  require(result.steps.size()<=105U,"stock main must fit physical program memory");
  require(std::any_of(result.optimizations.begin(), result.optimizations.end(),
                      [](const auto& opt){ return opt.name == "rounded-phase-tail"; }),
          "the compiler must select the checked boundary exchange");
  tests::require_4x4_openings_on_rom(result);
  const auto owner=completed_optimizer_options_for_testing(result);
  require(owner.has_value() && owner->ordinary_decimal_keyboard_input,
      "the actual winning ABI must retain its requested runtime input contract");
  const auto rejection=optimizer_static_proof_gate_rejection_reason_for_testing(*owner,result);
  require(!rejection,"the actual final game must independently pass its winning ABI proof gate: "+rejection.value_or(""));
  require(result.feature_profile==FeatureProfile::Standard &&
      std::none_of(result.preloads.begin(),result.preloads.end(),[](const auto& word){return word.register_name=="f";}),
      "the achieved size must belong to stock MK-61, without Rf");
  core::PostLayoutControlFlowOptions control;control.empty_return_target=1;
  const auto flow=core::build_post_layout_control_flow(result.items,control);
  require(flow.proved,"the published game must retain a complete final CFG");
  bool null_entry=false;
  for(const auto& [branch,targets]:flow.indirect_flow_targets)
    for(const auto& target:targets)
      null_entry=null_entry||core::passes::prove_selector_zero_flow_null_callback_entry(
          result.items,flow,target.item_index,branch);
  if(null_entry){
    const auto first=std::find_if(result.items.begin(),result.items.end(),[](const auto& item){return item.kind!=MachineItemKind::Label;});
    const auto index=static_cast<std::size_t>(first-result.items.begin());
    const auto reject_tampered=[&](CompileResult changed){
      const auto image=resolve_machine_items(changed.items,*owner);
      require(image.diagnostics.empty(),"null-return tampering must remain structurally resolvable");
      changed.steps=image.steps;
      require(optimizer_static_proof_gate_rejection_reason_for_testing(*owner,changed).has_value(),
          "the actual final verifier must reject a forged null-return ABI, even when both annotation views agree");
    };
    auto changed=result;changed.items[index].opcode=0x54;reject_tampered(std::move(changed));
    changed=result;changed.items[index].raw=true;reject_tampered(std::move(changed));
  }
  bool exercised=false;
  for (std::size_t item=0; item<result.items.size(); ++item) {
    if (result.items[item].kind!=MachineItemKind::Op ||
        result.items[item].opcode<0x47 || result.items[item].opcode>0x4e) continue;
    const auto proof=core::prove_unit_selector_entry(result,*owner,item);
    if (!proof) continue;
    exercised=true;
    require(proof->empty_branch.has_value(), "the retry edge needs a verified continuation");
    if (proof->phase_flip) {
      require(!proof->discarded_store && proof->phase_branches.size()==2U,
              "both return paths must be certified after eliminating the speculative store");
      if (result.items.at(proof->phase_branches.back()).opcode == 0x57) {
        const auto refuse = [&](CompileResult altered, const std::string& reason) {
          altered.steps = resolve_machine_items(altered.items, *owner).steps;
          require(!core::prove_unit_selector_entry(altered, *owner, item) &&
                  optimizer_static_proof_gate_rejection_reason_for_testing(*owner, altered),
                  reason);
        };
        auto invalid = result;
        for (auto& word : invalid.preloads)
          if (word.register_name == result.registers.at("best_y"))
            word.value = "1";
        refuse(std::move(invalid), "a borrowed suffix still needs the initial payload");
        invalid = result;
        for (auto& word : invalid.preloads)
          if (word.register_name == result.registers.at("lines_4")) {
            word.value = "9000";
            word.setup_expression = false;
            word.setup_expression_text.reset();
          }
        refuse(std::move(invalid), "a smaller bank crosses the rounded product boundary");
        invalid = result;
        const auto recall = *proof->empty_branch - 1;
        invalid.items.at(recall).opcode = 0x60;
        invalid.items.at(recall).mnemonic = opcode_by_code(0x60).name;
        refuse(std::move(invalid), "the caller must reload the signed phase");
      }
      if (result.items.at(proof->phase_branches.back()).opcode == 0x52) {
        const auto end = proof->phase_branches.back();
        const auto expect_rejected = [&](CompileResult altered, const std::string& reason) {
          const auto image = resolve_machine_items(altered.items, *owner);
          require(image.diagnostics.empty(), "the modified program must still assemble");
          altered.steps = image.steps;
          require(!core::prove_unit_selector_entry(altered, *owner, item) &&
                  optimizer_static_proof_gate_rejection_reason_for_testing(*owner, altered),
                  reason);
        };
        auto invalid = result;
        invalid.items.at(end-1).opcode = 0x60 + (invalid.items.at(end-1).opcode + 1) % 15;
        invalid.items.at(end-1).mnemonic = opcode_by_code(invalid.items.at(end-1).opcode).name;
        expect_rejected(std::move(invalid), "the shared exit must recall the signed carrier");
        invalid = result;
        const auto payload = invalid.registers.at("best_y");
        auto init = std::find_if(invalid.preloads.begin(), invalid.preloads.end(),
                                 [&](const auto& w){ return w.register_name == payload; });
        require(init != invalid.preloads.end(), "the empty first scan needs its initial value");
        init->value = "1";
        expect_rejected(std::move(invalid), "the retained component needs the declared seed");
      }
      const auto flip = *proof->phase_flip;
      auto changed = result;
      changed.items.at(flip-1).opcode=0x32;
      changed.items.at(flip-1).mnemonic=opcode_by_code(0x32).name;
      changed.steps=resolve_machine_items(changed.items,*owner).steps;
      require(optimizer_static_proof_gate_rejection_reason_for_testing(*owner,changed).has_value(),
              "a non-involutive update cannot implement the same selector orbit");
      changed=result;
      auto& carrier=changed.items.at(flip);
      const std::string home(1, "0123456789abcdef"[carrier.opcode&15]);
      for (auto& word:changed.preloads)
        if (word.register_name==home) word.value.erase(0,1);
      require(optimizer_static_proof_gate_rejection_reason_for_testing(*owner,changed).has_value(),
              "the initial sign matters even if both targets remain unchanged");
    } else {
      require(proof->discarded_store.has_value(),
              "the unfused retry continuation must prove its speculative store dead");
    }
    auto changed=result;
    changed.runtime_angle_fixed=false;
    require(optimizer_static_proof_gate_rejection_reason_for_testing(*owner,changed).has_value(),
            "a setup check is not a permanent angle-mode contract");
    changed=result;
    std::size_t pc=item;
    while(pc && changed.items[--pc].kind==MachineItemKind::Label) {}
    changed.items[pc].opcode=0x1a;
    changed.items[pc].mnemonic=opcode_by_code(0x1a).name;
    changed.steps=resolve_machine_items(changed.items,*owner).steps;
    require(optimizer_static_proof_gate_rejection_reason_for_testing(*owner,changed).has_value(),
            "an opcode with a different signed projection cannot certify the charge");
    changed=result;
    const auto destination=flow.indirect_flow_targets.at(*proof->empty_branch).front().item_index;
    changed.items[destination].opcode=0x40;
    changed.items[destination].mnemonic=opcode_by_code(0x40).name;
    changed.steps=resolve_machine_items(changed.items,*owner).steps;
    require(optimizer_static_proof_gate_rejection_reason_for_testing(*owner,changed).has_value(),
            "a memory write on the projected empty continuation must be rejected");
  }
  require(exercised,"the final game must exercise the independent projected-entry verifier");

  auto unrestricted_options=options;
  unrestricted_options.ordinary_decimal_keyboard_input=false;
  const auto unrestricted=compile_source(source,unrestricted_options);
  std::cout<<"4x4 stock unrestricted: "<<unrestricted.steps.size()<<" cells\n";
  require(unrestricted.implemented && unrestricted.steps.size()>=result.steps.size(),
      "a narrower input contract must retain the independently completed unrestricted incumbent");
  const auto has_input_contract=[](const CompileResult& compiled){
    return std::any_of(compiled.optimizations.begin(),compiled.optimizations.end(),[](const auto& report){
      return report.name=="ordinary-decimal-keyboard-input-contract";
    });
  };
  require(has_input_contract(result) && !has_input_contract(unrestricted),
      "completed-result caches must not exchange artifacts with different runtime input contracts");
  const auto cached=compile_source(source,options);
  require(cached.steps.size()==result.steps.size() && has_input_contract(cached) &&
          machine_items_to_json(cached.items)==machine_items_to_json(result.items),
      "revisiting the decimal contract after an unrestricted cache lookup must retain the exact proved artifact");

  auto expanded_options = options;
  expanded_options.feature_profile = FeatureProfile::Mk61SMiniExpanded;
  const auto expanded = compile_source(source, expanded_options);
  const auto stock_root = std::find_if(expanded.candidates.begin(), expanded.candidates.end(),
      [](const auto& candidate) {
        return candidate.site == "ordinary-decimal-profile-search" &&
            candidate.variant == "transported-stock-decimal-root";
      });
  require(expanded.implemented && expanded.diagnostics.empty() &&
      expanded.feature_profile == expanded_options.feature_profile &&
      expanded.budget == expanded_options.budget && has_input_contract(expanded),
      "expanded profile must retain its delivery and decimal input contracts");
  std::cout << "4x4 MK-61S ordinary-decimal: " << expanded.steps.size() << " main, "
            << (expanded.setup_program ? expanded.setup_program->steps.size() : 0U)
            << " setup cells\n";
  require(stock_root != expanded.candidates.end() &&
      stock_root->steps == static_cast<int>(result.steps.size()),
      "expanded decimal search must compare the completed stock decimal artifact");
  const auto* portable = before_boundary_fold_for_testing(result);
  require(portable && portable->steps.size() == result.steps.size() + 4 &&
              portable->setup_program && portable->setup_program->steps.size() <= 87U &&
              !optimizer_static_proof_gate_rejection_reason_for_testing(*owner, *portable),
          "the boundary fold must retain the independently proved unwrapped root");
  // Change instruction order and erase family markers without changing
  // dataflow. Neither an optimizer log nor the original block layout
  // may be needed to find and independently certify the alternative.
  auto alternate = *portable;
  alternate.optimizations.clear();
  auto factor = alternate.items.size();
  for (std::size_t i = 0; i < alternate.items.size(); ++i) {
    auto& roles = alternate.items[i].roles;
    std::erase_if(roles, [&](const std::string& role) {
      if (role.starts_with("retunable-natural-fractional-selector:")) {
        factor = i;
        return true;
      }
      return role.starts_with("late-decimal-selector-") ||
             role.starts_with("selector-sunk-literal-") ||
             role == "phase-retry-branch" || role == "phase-sign-orbit";
    });
  }
  require(factor > 0 && factor < alternate.items.size() &&
              alternate.items[factor-1].kind == MachineItemKind::Op,
          "expected two multiplier operands");
  std::swap(alternate.items[factor-1], alternate.items[factor]);
  const auto try_fold = [&](CompileResult& root) {
    const auto resolved = resolve_machine_items(root.items, *owner);
    require(resolved.diagnostics.empty(), "variant must still be a resolvable layout");
    root.steps = resolved.steps;
    return core::fold_rounded_phase_tail(root, *owner);
  };
  auto reordered = try_fold(alternate);
  require(reordered.has_value(), "a commuted multiply without pass markers must still fold");
  auto delivered = result;
  delivered.items = reordered->items;
  delivered.preloads = reordered->preloads;
  delivered.steps = resolve_machine_items(delivered.items, *owner).steps;
  require(delivered.steps.size() == result.steps.size() && delivered.preloads == result.preloads,
          "the commuted expression must preserve the installer and the physical return");
  const auto checked = [&](const CompileResult& candidate) {
    for (std::size_t i = 0; i < candidate.items.size(); ++i)
      if (candidate.items[i].kind == MachineItemKind::Op &&
          core::prove_unit_selector_entry(candidate, *owner, i))
        return true;
    return false;
  };
  require(checked(delivered), "the operand-only phase certificate must be reconstructible");
  tests::require_4x4_openings_on_rom(delivered);
  auto unknown = alternate;
  unknown.items[factor].opcode = 0x63; // typed input, not a proved counter
  unknown.items[factor].mnemonic = opcode_by_code(0x63).name;
  require(!try_fold(unknown), "an unproved multiplier cannot reuse a retuned selector");

  // A different implementation of the arithmetic operation changes the
  // tail length. The continuation is still shareable but the PC no longer
  // wraps at its return: it must pay one explicit return instruction.
  const auto square = std::find_if(alternate.items.begin(), alternate.items.end(),
      [](const auto& cell) { return cell.kind == MachineItemKind::Op && cell.opcode == 0x22; });
  require(square != alternate.items.end(), "expected a squared carry");
  *square = MachineItem::op(0x0e, opcode_by_code(0x0e).name);
  alternate.items.insert(square + 1, MachineItem::op(0x12, opcode_by_code(0x12).name));
  const auto longer = try_fold(alternate);
  require(longer.has_value(), "an explicit-return exchange must not require a fixed overflow");
  delivered.items = longer->items;
  delivered.preloads = longer->preloads;
  delivered.steps = resolve_machine_items(delivered.items, *owner).steps;
  require(delivered.steps.size() + 3 == alternate.steps.size() &&
              delivered.steps.back().opcode == 0x52 && checked(delivered),
          "the non-wrapping continuation must keep and prove the explicit return");

  require(!stock_root->selected && !stock_root->reason.empty() &&
              !core::transport_layout_search_artifact(
                  {result.items, result.preloads, result.optimizations},
                  FeatureProfile::Standard, expanded_options.feature_profile),
          "an earlier PC wrap must not be transported as an ordinary fallthrough");
  const auto fallback = std::find_if(expanded.candidates.begin(), expanded.candidates.end(),
      [](const auto& candidate) {
        return candidate.site == "ordinary-decimal-profile-search" &&
            candidate.variant == "stock-before-boundary-fold";
      });
  require(fallback != expanded.candidates.end() &&
              fallback->steps == static_cast<int>(portable->steps.size()),
          "expanded search must independently compare the portable root");
  require(expanded.steps.size() <= 109U,
          "expanded decimal main regressed beyond 109 cells: " + fallback->reason);
  require(expanded.setup_program && expanded.setup_program->steps.size() <= 87U,
          "the unwrapped phase still needs its compact 87-cell installer");
  require(expanded.steps.size() <= portable->steps.size(),
      "expanded decimal result must not lose a portable size win: " + fallback->reason);
  if (fallback->selected) {
    require(std::any_of(expanded.optimizations.begin(), expanded.optimizations.end(),
        [](const auto& report) { return report.name == "optimizer-root-memory-model-transport"; }),
        "a selected stock decimal root must carry its independent cross-model certificate");
    require_transported_listing(*portable, expanded, expanded_options);
    const auto delivered_owner = completed_optimizer_options_for_testing(expanded);
    require(delivered_owner && effective_optimizer_feature_profile(*delivered_owner) ==
                expanded_options.feature_profile &&
                !optimizer_static_proof_gate_rejection_reason_for_testing(*delivered_owner, expanded),
            "the final proof must belong to the delivered address space");
  }
  tests::require_4x4_openings_on_rom(expanded);
}
void shared_unit_definition_and_numeric_epoch() {
  using namespace mkpro::core;
  MachineEmitter e;
  const auto flush = [&] { e.emit_op(0x0d); for(int i=0;i<3;++i)e.emit_op(0x0e); e.emit_op(0x10); };
  e.emit_op(0x52); e.emit_op(0x0d); e.emit_number("-3");
  e.emit_jump(0x53,"signed caller","worker"); e.emit_op(0x44);
  e.emit_jump(0x53,"plain caller","outer"); e.emit_op(0x45);
  // Reuse the exact same register for a fractional value, including an
  // independent sign observation. Neither belongs to the earlier definition.
  e.emit_op(0x62); e.emit_op(0x48); e.emit_op(0x68); e.emit_op(0x46);
  e.emit_op(0x68); e.emit_op(0x32); e.emit_op(0x47); e.emit_op(0x66);
  e.emit_stop(StopDisposition::Terminal);
  e.emit_label("outer"); e.emit_number("5"); e.emit_op(0x0e);
  e.emit_label("worker"); e.emit_op(0x32); e.emit_op(0x48); flush();
  e.emit_op(0x68); e.emit_op(0x43); flush(); e.emit_op(0x63); e.emit_op(0x52);
  const std::vector<PreloadReport> words{{.register_name="2",.value="6.75"}};
  CompileOptions o; o.coalesce_copies=true; o.defer_return_suffix_until_callee_hole=true;
  PostLayoutControlFlowOptions ctl; ctl.empty_return_target=1;
  const auto proposals = [&](const auto& items, bool eager) {
    std::map<std::string,int> origins; int pc=0;
    for(const auto& item:items) {
      if(item.kind==MachineItemKind::Label) origins.emplace(item.name,pc); else ++pc;
    }
    const passes::ContextualCopyTransportOptions limits{.maximum_work=400000,
        .control=&ctl,.encoded_target_origins=&origins,.runtime_preloads=&words};
    const auto ops=raise_machine_to_ir(items);
    return eager ? passes::contextual_eager_unit_projection_candidates(ops,{o},limits) :
                   passes::contextual_lazy_unit_projection_candidates(ops,{o},limits);
  };
  const auto lazy=proposals(e.items,false);
  require(lazy.size()==1U,"construct the independently proved caller-side representation");
  const auto distributed=lower_ir_to_machine(lazy.front().transformation.ops);
  const auto eager=proposals(distributed,true);
  require(eager.size()==1U,"one live definition can be shared despite the unrelated numeric epoch");
  const auto closed=eager_unit_projection_layout_transactions({distributed,words,{}},o);
  require(!closed.empty(),"the smaller definition-side representation must survive actual placement");
  const auto run = [&](const auto& items) {
    const auto code=resolve_machine_items(items); std::vector<int> bytes;
    require(code.diagnostics.empty(),"mixed-epoch layout must resolve");
    for(const auto& step:code.steps)bytes.push_back(step.opcode);
    emulator::MK61 calc; require(calc.load_program(bytes).diagnostics.empty(),"fixture fits stock ROM");
    calc.set_register("2","6.75"); calc.press_sequence({"В/О","С/П"});
    require(calc.run_until_stable(5000,8).stopped,"both invocations must return");
    require(compact(calc.read_register("4"))=="-1." && compact(calc.read_register("5"))=="1." &&
        compact(calc.read_register("6"))=="6.75" && compact(calc.read_register("7"))=="1.",
        "both signed phases and the full later numeric observation must be preserved");
    std::vector<std::string> values;
    for(const auto* reg:{"X","Y","Z","T","X1","3","4","5","6","7","8"})values.push_back(calc.read_register(reg));
    calc.press("7"); values.push_back(calc.display_text()); return values;
  };
  const auto expected=run(distributed);
  for(const auto& edge:closed) {
    require(resolve_machine_items(edge.node.items).steps.size()<resolve_machine_items(distributed).steps.size(),
        "only a smaller physical image may be published");
    require(run(edge.node.items)==expected,"full ROM observations and the next numeric entry must match");
  }
  auto observed=distributed;
  auto worker=std::find_if(observed.begin(),observed.end(),[](const auto& i) {
    return i.kind==MachineItemKind::Label && i.name=="worker";
  });
  auto decoder=std::find_if(worker,observed.end(),[](const auto& i) {
    return i.kind==MachineItemKind::Op && i.opcode==0x68;
  });
  require(decoder!=observed.end(),"raw caller has a physical read");
  observed.insert(decoder,{MachineItem::op(0x68,"exact observer"),MachineItem::op(0x49,"save raw word")});
  require(proposals(observed,true).empty(),"an exact read of the same live definition forbids normalizing it");
}

void lazy_unit_projection_indirect_call_proof_and_rom() {
  const auto make_fixture = [](int call_opcode, bool extra_target) {
    MachineEmitter e;
    e.emit_op(0x52); // physical 00 empty-stack startup return to 01
    e.emit_number("-3");
    e.emit_op(call_opcode, std::nullopt, "indirect caller");
    if (extra_target) {
      e.items.back().indirect_flow_targets = std::vector<IrTarget>{"helper", "other"};
    } else {
      e.items.back().indirect_flow_targets = std::vector<IrTarget>{"helper"};
    }
    e.emit_op(0x43);
    e.emit_number("5");
    e.emit_op(0x0e);
    e.emit_label("helper");
    e.emit_op(0x32, std::nullopt, "unit projection");
    e.emit_op(0x48);
    e.emit_op(0x0d); e.emit_op(0x0e); e.emit_op(0x0e); e.emit_op(0x0e); e.emit_op(0x10);
    e.emit_op(0x68);
    e.emit_op(0x44);
    e.emit_op(0x0d); e.emit_op(0x0e); e.emit_op(0x0e); e.emit_op(0x0e); e.emit_op(0x10);
    e.emit_op(0x64);
    e.emit_op(0x52);
    if (extra_target) {
      e.emit_label("other");
      e.emit_op(0x52);
    }
    return e.items;
  };
  core::PostLayoutControlFlowOptions control;
  control.empty_return_target = 1;
  CompileOptions options;
  const core::passes::PassContext context{options};
  const auto run_candidates = [&](const std::vector<MachineItem>& items,
                                  const std::vector<PreloadReport>& words) {
    std::map<std::string, int> origins;
    int address = 0;
    for (const auto& item : items) {
      if (item.kind == MachineItemKind::Label) origins.emplace(item.name, address);
      else ++address;
    }
    return core::passes::contextual_lazy_unit_projection_candidates(
        raise_machine_to_ir(items), context,
        {.maximum_work = 200000, .maximum_candidates = 2, .maximum_copy_sites = 8,
         .maximum_growth_cells = 4, .control = &control, .encoded_target_origins = &origins,
         .runtime_preloads = &words});
  };
  const auto valid_items = make_fixture(0xae, false);
  int helper_pc = 0;
  for (const auto& item : valid_items) {
    if (item.kind == MachineItemKind::Label && item.name == "helper") break;
    if (item.kind != MachineItemKind::Label) ++helper_pc;
  }
  const std::vector<PreloadReport> stable_preloads{
      {.register_name = "e", .value = std::to_string(helper_pc)},
  };
  const auto valid = run_candidates(valid_items, stable_preloads);
  require(valid.size() == 1U,
          "lazy unit projection must accept a single-target stable indirect call");
  const auto multi = run_candidates(make_fixture(0xae, true), stable_preloads);
  require(multi.empty(),
          "lazy unit projection must reject a multi-target indirect call");
  const std::vector<PreloadReport> mutating_preloads{
      {.register_name = "1", .value = std::to_string(helper_pc)},
  };
  const auto mutating = run_candidates(make_fixture(0xa1, false), mutating_preloads);
  require(mutating.empty(),
          "lazy unit projection must reject a mutating R0..R6 indirect call");
}
} // namespace
int main(int argc,char** argv) {
  try {
    guarded_decimal_entry_contract();
    transport_encoding_contract();
    temporary_selector_call_contract();
    if (argc == 3 && std::string(argv[1]) == "--retained-variant") {
      retained_source_variant(argv[2]);
      return 0;
    }
    if(argc==2 && std::string(argv[1])=="--game"){achieved_game_size();return 0;}
    shared_unit_definition_and_numeric_epoch();
    zero_entry_proof();final_null_entry_proof();ordinary_leaf_alias_annotations();register_domain_queries();canonical_zero_rom();memory_abi_proof_and_rom();recall_fl_epoch_proof_and_rom();zero_literal_rematerialization_and_rom();lazy_unit_projection_indirect_call_proof_and_rom();
    require(null_callback_rom(false)==null_callback_rom(true),"null callback completion must preserve stack, X1, future numeric entry and exact caller continuation");
    std::cout<<"nullable callback/projection proofs and stock ROM facts passed\n";
  } catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
