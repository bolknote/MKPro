#include "mkpro/core/reduction_payload_schedule.hpp"
#include "mkpro/core/decade_product.hpp"
#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/detail/cell_provenance.hpp"
#include "mkpro/core/detail/constrained_placement.hpp"
#include "mkpro/core/detail/continuation_arm.hpp"
#include "mkpro/core/detail/reloadable_integer_operand.hpp"
#include "mkpro/core/joint_proof_input.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/passes/selector_charge_literal_sinking.hpp"
#include "mkpro/core/register_allocator.hpp"
#include "mkpro/core/shared_helper_dual_mode_layout.hpp"
#include <algorithm>
#include <deque>
#include <numeric>

namespace mkpro::core {
namespace {
using Code=std::vector<MachineItem>;
using Pos=std::map<std::string,int>;
using Id=std::size_t;
constexpr Id missing=static_cast<Id>(-1);
int op(const Code& v,Id i){return i<v.size()&&v[i].kind==MachineItemKind::Op&&!v[i].raw?v[i].opcode:-1;}
Id next(const Code& v,Id i){if(i<v.size())++i;while(i<v.size()&&v[i].kind==MachineItemKind::Label)++i;return i;}
Id prev(const Code& v,Id i){while(i>0){--i;if(v[i].kind!=MachineItemKind::Label)return i;}return missing;}
bool desc(const MachineItem& a){return !a.raw&&!a.hidden&&!a.manual_interaction&&!a.formal_opcode&&!a.procedure_boundary&&
    std::all_of(a.roles.begin(),a.roles.end(),detail::is_cell_origin_provenance);}
bool role(const MachineItem& a,const std::string& r){return std::find(a.roles.begin(),a.roles.end(),r)!=a.roles.end();}
std::optional<std::string> target(const MachineItem& a){
  if(!a.indirect_flow_targets||a.indirect_flow_targets->size()!=1)return {};
  if(auto s=std::get_if<std::string>(&a.indirect_flow_targets->front()))return *s;
  return {};
}
bool ends(const MachineItem& a){
  return a.kind==MachineItemKind::Op&&!a.raw&&(a.opcode==0x52||
      (a.opcode>=0x80&&a.opcode<=0x8e)||(a.opcode==0x50&&a.stop_disposition==StopDisposition::Terminal));
}
struct Index {
  std::map<std::string,Id> label;
  std::vector<int> pc;
  explicit Index(const Code& v) {
    auto cell=0;for(Id i=0;i<v.size();++i){pc.push_back(cell);if(v[i].kind==MachineItemKind::Label)
      label.emplace(v[i].name,next(v,i));else ++cell;}
  }
};
bool clean_shadow(const Code& v,const AuthoritativePostLayoutControlFlow& f,const std::set<Id>& entry){
  return !entry.empty()&&prove_post_layout_stack_state_equality(v,f,{entry.begin(),entry.end()},
      {{true,true,true,true},false,true},{.refine_runtime_selectors=false,.numeric_entry_closed=true,
      .transport_closed_entry_through_control=true,.use_indirect_store_entry_facts=true});
}
bool memory_alias(const AuthoritativePostLayoutControlFlow& f,Id i,int r){
  const auto it=f.indirect_memory_targets.find(i);
  return it==f.indirect_memory_targets.end()||std::find(it->second.begin(),it->second.end(),r)!=it->second.end();
}
// No speculative write may reach a private read, external boundary, or
// unmatched exit on the arm that originally bypassed the store.
bool killed(const Code& v,const AuthoritativePostLayoutControlFlow& f,std::set<Id> todo,int r){
  std::set<Id> seen;
  for(;!todo.empty();){Id s=*todo.begin();todo.erase(todo.begin());if(!seen.insert(s).second)continue;
    Id i=f.execution_states[s].item_index;int c=op(v,i);
    if(c==0x40+r)continue;
    if(c<0||c==0x50||v[i].manual_interaction||c==0x60+r||
       (c>=0x70&&(c&15)==r)||(((c&0xf0)==0xb0||(c&0xf0)==0xd0)&&memory_alias(f,i,r))||
       f.execution_edges[s].empty())return false;
    for(auto e:f.execution_edges[s])todo.insert(e.target_state);
  }return !seen.empty();
}
struct Thread {Id put,branch,store,successor;int reg,landing;};
std::vector<Thread> threads(const Code& v,const Index& ix,const AuthoritativePostLayoutControlFlow& f){
  std::vector<Thread> out;
  for(Id b=0;b<v.size();++b){
    const int c=op(v,b);auto t=target(v[b]);if(c<0x70||c>0x73||!t||!ix.label.contains(*t))continue;
    const Id p=prev(v,b),w=ix.label.at(*t),after=next(v,w);
    if(p==missing||b!=p+1||op(v,p)!=0x40+(c&15)||op(v,w)<0x47||op(v,w)>0x4e||
       after>=v.size()||!desc(v[p])||v[b].manual_interaction)continue;
    const int reg=op(v,w)&15;
    std::set<Id> other,shadow;bool good=true,seen=false;
    for(Id s=0;s<f.execution_states.size();++s){
      auto i=f.execution_states[s].item_index;
      if(i==p){if(f.execution_edges[s].size()!=1U||f.execution_states[f.execution_edges[s].front().target_state].item_index!=b)good=false;}
      for(auto e:f.execution_edges[s]){
        if(f.execution_states[e.target_state].item_index==b&&i!=p)good=false;
        if(i!=b)continue;
        seen=true;if(e.kind==PostLayoutExecutionEdgeKind::Fallthrough){other.insert(e.target_state);shadow.insert(e.target_state);}
        else if(e.kind==PostLayoutExecutionEdgeKind::IndirectTarget&&f.execution_states[e.target_state].item_index==w){
          for(auto k:f.execution_edges[e.target_state]){
            if(k.kind!=PostLayoutExecutionEdgeKind::Fallthrough||f.execution_states[k.target_state].item_index!=after)good=false;
            shadow.insert(k.target_state);
          }
        }else good=false;
      }
    }
    for(const auto& e:f.external_entries)if(e.entry.item_index==b)good=false;
    if(good&&seen&&killed(v,f,other,reg)&&clean_shadow(v,f,shadow))
      out.push_back({p,b,w,after,reg,ix.pc[w]});
  }
  return out;
}
// A direct recall and a fresh digit sequence both lift the stack once.
// The binary consumer must see exactly those two operands on every edge;
// the digit-entry shadow must be dead even on a matched return.
bool closed_operand(const Code& v, const AuthoritativePostLayoutControlFlow& f,
                    const std::vector<bool>& lift, Id first, Id last) {
  if (!f.proved || first >= last || last >= v.size() || !desc(v[last]) ||
      lift.size() != f.execution_states.size()) return false;
  const int c = op(v, last);
  if (c < 0x10 || c > 0x13) return false;
  for (const auto& entry : f.external_entries)
    if (entry.entry.item_index >= first && entry.entry.item_index <= last) return false;
  std::set<Id> roots;
  bool seen = false;
  for (Id s = 0; s < f.execution_states.size(); ++s) {
    const auto& st = f.execution_states[s];
    const Id i = st.item_index;
    if (st.operand_item_index && *st.operand_item_index >= first &&
        *st.operand_item_index <= last) return false;
    if (i == first) {
      if (!lift[s]) return false;
      seen = true;
    }
    if (i >= first && i < last && f.execution_edges[s].size() != 1) return false;
    for (const auto& edge : f.execution_edges[s]) {
      const auto k = f.execution_states[edge.target_state].item_index;
      if (((k > first && k <= last) || (i >= first && i < last)) &&
          (k != i + 1 || edge.kind != PostLayoutExecutionEdgeKind::Fallthrough)) return false;
      if (i == last) roots.insert(edge.target_state);
    }
  }
  return seen && clean_shadow(v, f, roots);
}
struct Home{int r,origin;Id word;bool data;};
std::map<int,Home> homes(const LayoutSearchArtifact& original,const Index& ix,
    const AuthoritativePostLayoutControlFlow& f,const CompileOptions& opt){
  std::map<int,Home> result;std::set<int> duplicates;
  const auto& v=original.items;
  for(Id k=0;k<original.preloads.size();++k){const auto& w=original.preloads[k];if(w.register_name.size()!=1)continue;
    int r=register_index(w.register_name);
    if(r<7||r>14||w.setup_source_line||w.setup_expression||w.setup_expression_text||w.setup_target_name||
       w.transposed_setup_home||!w.setup_input_values.empty()||opt.preloaded_constant_registers.contains(w.register_name))continue;
    bool ok=true,data=false;int origin=-1;
    for(Id i=0;i<v.size();++i){if(v[i].kind!=MachineItemKind::Op)continue;
      int c=op(v,i);if(c<0||c==0x40+r){ok=false;break;}if(c==0x60+r)data=true;
      if((c&0xf0)==0xb0||(c&0xf0)==0xd0){if(memory_alias(f,i,r)){ok=false;break;}}
      if(c>=0x70&&(c&15)==r){
        auto t=target(v[i]);if(!t||!ix.label.contains(*t)||v[i].indirect_flow_formal_targets||
             role(v[i],"late-decimal-selector-consumer")){ok=false;break;}
        int addr=ix.pc[ix.label.at(*t)];if(origin>=0&&origin!=addr){ok=false;break;}origin=addr;
      }
    }
    if(ok&&origin>=0&&!result.emplace(r,Home{r,origin,k,data}).second)duplicates.insert(r);
  }
  for(int r:duplicates)result.erase(r);
  return result;
}
bool directs(const PreloadReport& word,int destination,AddressSpaceModel model,bool also_data) {
  const auto decoded=evaluate_indirect_address(word.register_name,word.value,IndirectOperationKind::Flow,model);
  return decoded && decoded->formal_address && decoded->formal_address->kind==FormalAddressKind::Official &&
      decoded->actual_flow_target==destination && decoded->flow_target==destination &&
      indirect_writeback_preserves_literal_value(*decoded,word.value) &&
      (!also_data || indirect_writeback_preserves_literal_word(*decoded,word.value));
}
struct Chain{Id begin,end;int width;};
// Move only whole closed fallthrough chains. No return continuation, branch
// operand or implicit side fallthrough may be split to manufacture a saving.
std::vector<Chain> chains(const Code& v){
  std::vector<Chain> out;Id start=0;int width=0;
  for(Id i=0;i<v.size();++i){if(v[i].kind==MachineItemKind::Label)continue;
    ++width;const bool terminal=ends(v[i])||(v[i].kind==MachineItemKind::Address&&i>0&&op(v,i-1)==0x51);
    if(terminal){out.push_back({start,i+1,width});start=i+1;width=0;}
  }
  if(width) return {};
  if(!out.empty())out.back().end=v.size();
  return out;
}


// Separate the last sign of one memory location on the exact caller
// graph. A merged state can otherwise leak a stale (possibly packed)
// payload through an infeasible success edge of a signed selection.
// The split is for data proofs only: no edge of the emitted CFG is edited.
std::optional<AuthoritativePostLayoutControlFlow> partition_signed_reads(
    const std::vector<MachineItem>& code,const AuthoritativePostLayoutControlFlow& source,
    const std::vector<PreloadReport>& loads,NumericRangeInputPolicy policy,
    std::size_t test) {
  using IndexType=std::size_t;
  if(!source.proved || test==0 || test>=code.size() || code[test].kind!=MachineItemKind::Op ||
     code[test].raw || code[test].opcode!=0x5c)return {};
  const auto& read=code[test-1];
  if(read.kind!=MachineItemKind::Op || read.raw || read.opcode<0x67 || read.opcode>0x6e ||
     read.manual_interaction || code[test].manual_interaction)return {};
  const int reg=read.opcode-0x60;
  const auto roots=resolve_post_layout_external_entry_contexts(source);
  auto lift=analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(code,source,200000);
  if(!roots || !lift)return {};
  std::vector<IndexType> stores;
  for(IndexType i=0;i<code.size();++i)
    if(code[i].kind==MachineItemKind::Op && !code[i].raw && code[i].opcode==0x40+reg)stores.push_back(i);
  if(stores.empty())return {};
  auto facts=prove_post_layout_bank_stack_numeric_values(code,source,*lift,stores,loads,200000,policy);
  if(facts.exhausted)return {};
  auto expanded=source;
  expanded.execution_states.clear();
  expanded.execution_successors.clear();
  expanded.execution_edges.clear();
  enum class Sign { Unknown, Negative, Positive };
  using Row=std::pair<IndexType,Sign>;
  std::map<Row,IndexType> ids;
  std::vector<Row> work;
  auto enter=[&](IndexType state, Sign sign) {
    if(roots->external[state])sign=Sign::Unknown;
    auto [pos,added]=ids.emplace(Row{state,sign},work.size());
    if(added) {
      work.push_back(pos->first);
      expanded.execution_states.push_back(source.execution_states[state]);
      expanded.execution_successors.emplace_back();
      expanded.execution_edges.emplace_back();
    }
    return pos->second;
  };
  for(IndexType s=0;s<source.execution_states.size();++s) {
    if(roots->external[s]) {
      if(source.execution_states[s].item_index==test)return {};
      enter(s,Sign::Unknown);
    }
    for(auto edge:source.execution_edges[s]) {
      if(source.execution_states[edge.target_state].item_index==test &&
         (source.execution_states[s].item_index!=test-1 ||
          edge.kind!=PostLayoutExecutionEdgeKind::Fallthrough))return {};
    }
  }
  bool excluded=false;
  for(IndexType row=0; row<work.size(); ++row) {
    if(work.size()>20000U)return {};
    auto [s,sign]=work[row];
    auto i=source.execution_states[s].item_index;
    const auto& it=code[i];
    int op=it.opcode;
    if(it.kind!=MachineItemKind::Op || it.raw || it.manual_interaction || op==0x50 ||
       (op>=0x70 && (op&15)==reg))sign=Sign::Unknown;
    else if(op==0x40+reg) {
      sign=Sign::Unknown;
      auto r=facts.stack_before_state.find(s);
      if(r!=facts.stack_before_state.end() && r->second[0].ordinary && r->second[0].range) {
        const auto bounds=*r->second[0].range;
        if(bounds.upper<0)sign=Sign::Negative;
        if(bounds.lower>0)sign=Sign::Positive;
      }
    } else if((op&0xf0)==0xb0) {
      auto alias=source.indirect_memory_targets.find(i);
      if(alias==source.indirect_memory_targets.end() ||
         std::find(alias->second.begin(),alias->second.end(),reg)!=alias->second.end())
        sign=Sign::Unknown;
    }
    for(auto edge:source.execution_edges[s]) {
      if(i==test && ((sign==Sign::Negative && edge.kind==PostLayoutExecutionEdgeKind::DirectTarget) ||
                     (sign==Sign::Positive && edge.kind==PostLayoutExecutionEdgeKind::Fallthrough))){
        excluded=true; continue;
      }
      edge.target_state=enter(edge.target_state,sign);
      expanded.execution_edges[row].push_back(edge);
      auto& succ=expanded.execution_successors[row];
      if(std::find(succ.begin(),succ.end(),edge.target_state)==succ.end())succ.push_back(edge.target_state);
    }
    if(!source.execution_edges[s].empty() && expanded.execution_edges[row].empty())return {};
  }
  expanded.explored_states=work.size();
  if(!excluded || work.empty())return {};
  return expanded;
}

// The literal rental and the two-cell conditional are dual costs. If a
// proved decimal shift retires the only use of the rental, its stable home
// can encode the success edge instead. Price this only on a closed layout;
// all unaffected physical selectors must still land on the same commands.
std::optional<LayoutSearchArtifact> contract_rental(
    const LayoutSearchArtifact& base, const Home& rental,
    const std::string& success, const std::string& bypass,
    passes::DeferredSelectorDataLiteralLayout family, const PayloadSeedDomain& domain,
    const PostLayoutControlFlowOptions& ctrl, const CompileOptions& options) {
  const auto& code=base.items;
  const Index ix(code);
  if(!ix.label.contains(success) || !ix.label.contains(bypass))return {};
  const Id join=ix.label.at(success), head=ix.label.at(bypass), suffix=next(code,head);
  Id gate=missing, read=missing, branch=missing;
  for(Id i=0;i<code.size();++i) {
    if(code[i].kind==MachineItemKind::Address) {
      // An encoded side entry is a counter, not a relocatable integer PC.
      // Check its entire executed footprint against the edit below.
      if(code[i].formal_opcode)continue;
      if(!std::holds_alternative<std::string>(code[i].target))return {};
      if(std::get<std::string>(code[i].target)==success) {
        if(!i || gate!=missing || op(code,i-1)!=0x5c || !desc(code[i]))return {};
        gate=i-1;
      }
      continue;
    }
    if(code[i].kind!=MachineItemKind::Op)continue;
    const int c=op(code,i);
    if(c<0 || c==0x40+rental.r || (c>=0x70 && (c&15)==rental.r))return {};
    if(c==0x60+rental.r) {
      if(read!=missing)return {};
      read=i;
    }
    if(target(code[i])==bypass) {
      if(branch!=missing || c<0x70 || c>0x73)return {};
      branch=i;
    }
  }
  if (gate==missing || !desc(code[gate]) || read==missing || branch==missing ||
      head>=code.size() || join>=code.size() || head==gate+1 || join==gate+1) return {};
  // Only entries beyond the removed operand slide. Earlier continuations
  // keep their physical address and must not drop a command.
  const bool slide = head > gate+1;
  if (slide && suffix>=code.size()) return {};
  const int landing=ix.pc[join] - (join>gate+1 ? 1 : 0);
  if(landing<0 || landing>99)return {};
  for(const auto& it:code) {
    if(!it.indirect_flow_targets || role(it,"late-decimal-selector-consumer"))continue;
    auto label=target(it);
    if(!label || !ix.label.contains(*label) ||
       (*label!=bypass && ix.label.at(*label)>gate))return {};
  }
  auto initial=shared_post_layout_control_flow(code,ctrl);
  if(!initial || !initial->proved)return {};
  for(const auto& st:initial->execution_states) {
    if(!has_noncanonical_post_layout_counter(st,ctrl.address_space_model))continue;
    if(st.item_index>=gate || (st.operand_item_index && *st.operand_item_index>=gate))return {};
  }
  for(const auto& it:code)if(it.formal_opcode &&
      formal_address_info(*it.formal_opcode,ctrl.address_space_model).actual>=ix.pc[gate])return {};
  for(const auto& [i,targets]:initial->indirect_memory_targets) {
    (void)i;
    if(std::find(targets.begin(),targets.end(),rental.r)!=targets.end())return {};
  }
  auto select=shared_selector_consistent_execution_graph(code,initial,20000,
      SelectorLiteralTransport::ProveStableBranches);
  auto exact=shared_post_layout_projected_flow(initial,select);
  if(!exact || !exact->proved)return {};
  const auto policy=options.ordinary_decimal_keyboard_input ?
      NumericRangeInputPolicy::ValidatedOrdinaryDecimalInput :
      NumericRangeInputPolicy::ValidatedRegisterTransport;
  auto split=partition_signed_reads(code,*exact,base.preloads,policy,gate);
  auto product=shift_decade_product_using(code,split ? *split : *exact,base.preloads,read,policy);
  if(!product)return {};
  const auto changed = [&](Id i) { return i >= product->first && i <= product->last; };
  for (const auto& st : initial->execution_states) {
    if (has_noncanonical_post_layout_counter(st,ctrl.address_space_model) &&
        (changed(st.item_index) || (st.operand_item_index && changed(*st.operand_item_index))))
      return {};
  }
  auto& v=product->items;
  // The arithmetic rewrite is complete before asking which stack lanes
  // survive on the branch. A loop may revisit the rewritten expression.
  std::string shorter = bypass;
  if (slide) {
    auto rewritten = shared_post_layout_control_flow(v,ctrl);
    if (!rewritten || !rewritten->proved) return {};
    auto choices = shared_selector_consistent_execution_graph(
        v,rewritten,20000,SelectorLiteralTransport::ProveStableBranches);
    if (!choices || !choices->proved) return {};
    auto paths = shared_post_layout_projected_flow(rewritten,choices);
    if (!paths || !detail::can_bypass_stack_cell(v,*paths,branch,head)) return {};
    shorter += "_skip_dead_stack_cell";
    if(ix.label.contains(shorter))return {};
    v[branch].indirect_flow_targets=std::vector<IrTarget>{shorter};
    v.insert(v.begin()+static_cast<std::ptrdiff_t>(suffix),MachineItem::label(shorter));
  }
  v[gate]=MachineItem::op(0xc0+rental.r,opcode_by_code(0xc0+rental.r).name);
  v[gate].indirect_flow_targets=std::vector<IrTarget>{success};
  v.erase(v.begin()+static_cast<std::ptrdiff_t>(gate+1));
  const Index now(v);
  if(now.pc[now.label.at(shorter)]!=ix.pc[head] || now.pc[now.label.at(success)]!=landing)
    return {};
  const int seed=now.pc[now.label.at(family.target_label)];
  if(seed<domain.minimum || seed>domain.maximum || seed<domain.original)return {};
  const std::string old="selector-sunk-literal-value:"+std::to_string(family.literal_value);
  for(auto& it:v)if(role(it,"selector-sunk-literal-id:"+family.family_id))
    std::replace(it.roles.begin(),it.roles.end(),old,"selector-sunk-literal-value:"+std::to_string(seed));
  family.literal_value=seed;
  auto words=base.preloads;
  auto& word=words[rental.word];
  word.value=std::to_string(landing);
  if(!directs(word,landing,ctrl.address_space_model,false))return {};
  auto bound=rebind_layout_search_artifact({std::move(v),std::move(words),base.optimizations});
  if(!bound || shared_helper_dual_mode_closure_rejection_reason(bound->items,ctrl.address_space_model))
    return {};
  auto graph=shared_post_layout_control_flow(bound->items,ctrl);
  if(!graph || !graph->proved ||
     !passes::prove_deferred_selector_data_literal_layout(family,bound->items,*graph))return {};
  auto selected=shared_selector_consistent_execution_graph(bound->items,graph,20000,
      SelectorLiteralTransport::ProveStableBranches);
  if(!selected || !selected->proved)return {};
  bound->optimizations.push_back({"decade-product-selector-rental",
      "Shifted a proved finite decimal power, reclaimed its scale register for an indirect "
      "conditional and preserved the continuation address, proving any skipped stack effect dead."});
  return bound;
}
} // namespace

std::optional<detail::TerminalArm> detail::terminal_result_arm(const Code& code, Id entry) {
  if (entry >= code.size()) return {};
  Id start = entry;
  while (start && code[start-1].kind == MachineItemKind::Label) --start;
  if (!start) return {};
  const bool after_jump = start >= 2 && code[start-1].kind == MachineItemKind::Address &&
                          op(code, start-2) == 0x51;
  if (!ends(code[start-1]) && !after_jump) return {};

  for (Id i = entry; i < code.size(); ++i) {
    const auto& cell = code[i];
    if (cell.kind == MachineItemKind::Label) continue;
    const int c = op(code,i);
    if (c == 0x50 && cell.stop_disposition == StopDisposition::Terminal &&
        !cell.manual_interaction && !cell.formal_opcode && !cell.hidden)
      return TerminalArm{start,i};
    // Total straight-line display operations only. In particular do not
    // move a potentially resumable arithmetic error or a memory mutation.
    if (!desc(cell) || cell.indirect_flow_targets || cell.indirect_memory_targets ||
        cell.indirect_flow_formal_targets || !cell.semantic_call_origins.empty()) return {};
    if ((c >= 0 && c <= 0x0b) || c == 0x0d || c == 0x0e || c == 0x14 ||
        c == 0x32 || c == 0x54 || (c >= 0x60 && c <= 0x6e)) continue;
    return {};
  }
  return {};
}

bool detail::can_bypass_stack_cell(const Code& code,
    const AuthoritativePostLayoutControlFlow& flow, Id branch, Id entry) {
  if (!flow.proved || branch >= code.size() || entry >= code.size() ||
      !desc(code[entry]) || code[entry].indirect_flow_targets ||
      code[entry].indirect_memory_targets || code[entry].indirect_flow_formal_targets ||
      !code[entry].semantic_call_origins.empty()) return false;
  const int c = op(code,entry);
  StackValueEqualityState same{{false,false,false,false},false,true};
  if (c == 0x54) same.stack_equal = {true,true,true,true};
  else if (c == 0x14) same = {{false,false,true,true},false,false};
  else if (c < 0x60 || c > 0x6e) return false;

  const auto suffix = next(code,entry);
  if (suffix >= code.size()) return false;
  auto lift = analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(code,flow,200000);
  if (!lift || lift->size() != flow.execution_states.size()) return false;
  bool closed = true;
  std::set<Id> roots;
  for (Id s=0; s<flow.execution_states.size(); ++s) {
    if (flow.execution_states[s].item_index != branch) continue;
    for (const auto& edge : flow.execution_edges[s]) {
      if (edge.kind != PostLayoutExecutionEdgeKind::DirectTarget &&
          edge.kind != PostLayoutExecutionEdgeKind::IndirectTarget) continue;
      const auto use = edge.target_state;
      const auto& st = flow.execution_states[use];
      if (st.item_index != entry || has_noncanonical_post_layout_counter(st,flow.address_space_model) ||
          flow.execution_edges[use].size() != 1) return false;
      const auto& fall = flow.execution_edges[use].front();
      if (fall.kind != PostLayoutExecutionEdgeKind::Fallthrough ||
          flow.execution_states[fall.target_state].item_index != suffix) return false;
      closed = closed && (*lift)[use];
      roots.insert(fall.target_state);
    }
  }
  return !roots.empty() && prove_post_layout_stack_state_equality(
      code,flow,{roots.begin(), roots.end()},same,
      {.refine_runtime_selectors=false,.numeric_entry_closed=closed,
       .transport_closed_entry_through_control=true,.use_indirect_store_entry_facts=true});
}

std::vector<detail::ReloadableIntegerOperand> detail::reloadable_integer_operands(
    const Code& items, const AuthoritativePostLayoutControlFlow& flow) {
  if (!flow.proved) return {};
  const auto lift = analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(
      items, flow, 200000);
  if (!lift) return {};
  std::vector<ReloadableIntegerOperand> result;
  for (Id first = 0; first < items.size();) {
    const auto digit = op(items, first);
    if (digit < 0 || digit > 9) {
      ++first;
      continue;
    }
    // Never consider a suffix of a decimal run, even if its prefix was
    // annotated or the full literal exceeds the eight-digit mantissa.
    Id last = first;
    bool plain = true;
    while (last < items.size() && op(items, last) >= 0 && op(items, last) <= 9) {
      plain = plain && desc(items[last]);
      ++last;
    }
    if (plain && digit != 0 && last - first >= 2 && last - first <= 8 &&
        closed_operand(items, flow, *lift, first, last)) {
      std::string value;
      for (Id i = first; i < last; ++i) value += static_cast<char>('0' + op(items, i));
      result.push_back({first, last, std::move(value)});
    }
    first = last;
  }
  return result;
}

bool detail::prove_integer_reload_at(
    const Code& items, const AuthoritativePostLayoutControlFlow& flow,
    int pc, int reg, int consumer) {
  if (!flow.proved || pc < 0 || reg < 0 || reg > 14) return false;
  Id first = 0;
  while (first < items.size()) {
    if (items[first].kind != MachineItemKind::Label && pc-- == 0) break;
    ++first;
  }
  if (op(items, first) != 0x60 + reg || !desc(items[first]) ||
      op(items, first + 1) != consumer) return false;
  const auto lift = analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(
      items, flow, 200000);
  return lift && closed_operand(items, flow, *lift, first, first + 1);
}


std::optional<LayoutSearchArtifact> schedule_reduction_payload(
    const LayoutSearchArtifact& original,const LayoutSearchArtifact& projected,const ReductionPayloadGuard& h,
    const AuthoritativePostLayoutControlFlow& f,const PostLayoutControlFlowOptions& ctrl,
    const PayloadSeedDomain& domain,const CompileOptions& opt,
    std::optional<LayoutSearchArtifact>* contracted){
  const auto& v=original.items;const auto& a=projected.items;
  if(!f.proved||v.size()>384||a.size()>384)return {};
  const Index old(v),ai(a);
  std::vector<Id> map(v.size(),missing),rev(a.size(),missing);
  Id j=0;
  // Unit projection can move sign operations; all non-sign cells must have
  // the original order and identity apart from the certified register swap.
  for(Id i=0;i<v.size();++i){
    if(v[i].kind==MachineItemKind::Label||op(v,i)==0x32||i==h.exit_payload)continue;
    while(j<a.size()&&(a[j].kind==MachineItemKind::Label||op(a,j)==0x32))++j;
    if(j==a.size()||v[i].kind!=a[j].kind)return {};
    int want=op(v,i);
    if(i==h.key_read||i==h.key_store)want=(want&0xf0)|h.payload;
    if(i==h.payload_store)want=0x40+h.key;
    if(op(a,j)!=want||(v[i].kind==MachineItemKind::Address&&v[i].target!=a[j].target))return {};
    map[i]=j;rev[j++]=i;
  }
  while(j<a.size()&&(a[j].kind==MachineItemKind::Label||op(a,j)==0x32))++j;
  if(j!=a.size())return {};
  auto areas=threads(v,old,f);
  const auto home=homes(original,old,f,opt);const auto& gate=v[h.exit_guard];const int freed=gate.opcode&15;
  if(!home.contains(freed)||areas.empty()||gate.opcode<0x97||gate.opcode>0x9e)return {};
  auto out_label=target(gate);if(!out_label||!ai.label.contains(*out_label))return {};
  const auto gate_i=map[h.exit_guard],z=ai.label.at(*out_label);if(z>=a.size())return {};
  const auto arm = detail::terminal_result_arm(a,z);
  if (!arm) return {};
  const auto [draw,end] = *arm;
  for(auto& e:f.external_entries)if(e.entry.item_index==h.exit_guard)return {};
  std::set<Id> gate_arms;
  for(Id s=0;s<f.execution_states.size();++s)if(f.execution_states[s].item_index==h.exit_guard)
    for(auto e:f.execution_edges[s])gate_arms.insert(e.target_state);
  if(!clean_shadow(v,f,gate_arms))return {};
  std::string seed_label;Id seed_owner=missing;
  const std::string sid="selector-sunk-literal-id:"+domain.family, src="selector-sunk-literal-source:"+domain.family;
  const std::string oldval="selector-sunk-literal-value:"+std::to_string(domain.original);
  constexpr char high_prefix[] = "late-decimal-selector-high:";
  constexpr auto high_prefix_length = sizeof(high_prefix) - 1;
  for (Id i = 0; i < a.size(); ++i) {
    if (role(a[i], sid) && role(a[i], oldval)) {
      if (seed_owner != missing) return {};
      seed_owner = i;
    }
    if (!role(a[i], src)) continue;
    for (const auto& r : a[i].roles) {
      if (!r.starts_with(high_prefix)) continue;
      if (!seed_label.empty()) return {};
      seed_label = r.substr(high_prefix_length);
    }
  }
  if(seed_label.empty()||seed_owner==missing||!old.label.contains(seed_label)||
     old.pc[old.label.at(seed_label)]!=domain.original)return {};
  const int private_selector=op(a,seed_owner)-0x40;
  if(private_selector<7||private_selector>14)return {};
  passes::DeferredSelectorDataLiteralLayout family;
  family.family_id=domain.family;family.target_label=seed_label;
  family.selector_register=register_name_for_index(private_selector);
  family.literal_value=domain.original;
  family.removed_cells=static_cast<int>(std::to_string(domain.original).size());
  for(const auto& it:v)if(role(it,"late-decimal-selector-register:"+family.selector_register))
    for (const auto& r : it.roles)
      if (r.starts_with(high_prefix))
        family.charge_targets.push_back(r.substr(high_prefix_length));
  std::sort(family.charge_targets.begin(),family.charge_targets.end());
  const auto source_cfg=shared_post_layout_control_flow(v,ctrl);
  if(!source_cfg||!passes::prove_deferred_selector_data_literal_layout(family,v,*source_cfg))return {};
  std::vector<detail::ReloadableIntegerOperand> literals;
  for (const auto& literal : detail::reloadable_integer_operands(v, f)) {
    const Id first = map[literal.first], last = map[literal.last];
    if (first == missing || last == missing || last - first != literal.last - literal.first ||
        opt.suppress_constant_preloads.contains(literal.value)) continue;
    literals.push_back({first, last, literal.value});
  }
  if(literals.empty())return {};
  std::set<Id> alias_cells;
  for(auto& st:f.execution_states)if(has_noncanonical_post_layout_counter(st,ctrl.address_space_model)){
    alias_cells.insert(st.item_index);if(st.operand_item_index)alias_cells.insert(*st.operand_item_index);}
  const std::string retry="__payload_shadow_continuation",yes="__payload_selected_continuation";
  if(ai.label.contains(retry)||ai.label.contains(yes))return {};
  detail::PreparedJointProofInput proof(detail::BorrowedJointProofInput{v,original.preloads},ctrl);
  const auto& protected_targets=proof.protected_runtime_charge_targets();
  if(!protected_targets)return {};
  for(const auto& [r,hp]:home){(void)r;if(!directs(original.preloads[hp.word],hp.origin,ctrl.address_space_model,hp.data))return {};}
  // The proof belongs to the source artifact. A given home/PC pair is
  // independent of chain order, the other colors, and the pooled literal.
  // Cache failed transports too; never cache the final graph certificate.
  std::map<std::pair<int,int>, std::optional<std::string>> rebound;
  const auto binding = [&](const Home& hw, int address) -> const std::optional<std::string>& {
    auto [slot, fresh] = rebound.try_emplace(std::pair{hw.r, address});
    if (fresh) {
      auto word = original.preloads[hw.word];
      if (address != hw.origin) {
        const auto value = proof.rebind_selector(word, hw.origin, address);
        if (!value) return slot->second;
        word.value = *value;
      }
      if (directs(word, address, ctrl.address_space_model, hw.data))
        slot->second = word.value;
    }
    return slot->second;
  };
  const auto original_size = std::count_if(v.begin(), v.end(), [](const auto& cell) {
    return cell.kind != MachineItemKind::Label;
  });
  for(const auto& th:areas)for(const auto& lit:literals)for(const auto& [paid,hp]:home){
    if(paid==freed||hp.data||original.preloads[hp.word].retunable_natural_fractional_prefix||
       map[th.put]==missing||map[th.branch]==missing||map[th.successor]==missing)continue;
    // The donated home must be owned exclusively by stable address uses.
    std::vector<int> groups,available;
    for(auto& [reg,info]:home){(void)info;if(reg!=freed)groups.push_back(reg);if(reg!=paid)available.push_back(reg);}
    if(groups.empty() || groups.size()!=available.size())continue;
    int gates=0;for(auto& it:a)if(it.indirect_flow_targets&&(it.opcode&15)==freed)++gates;
    if(gates!=1)continue;
    Code edited;std::map<Id,Id> retained;
    Id reload = missing;
    for(Id i=0;i<a.size();++i){
      if(i>=draw&&i<=end)continue;
      if(i==map[th.put])edited.push_back(MachineItem::op(0x40+th.reg,opcode_by_code(0x40+th.reg).name));
      if(i==map[th.successor])edited.push_back(MachineItem::label(retry));
      if (i >= lit.first && i < lit.last) {
        if (i == lit.first) {
          reload = edited.size();
          edited.push_back(MachineItem::op(0x60 + paid, opcode_by_code(0x60 + paid).name));
        }
        continue;
      }
      auto it=a[i];
      if(i==map[th.branch])it.indirect_flow_targets=std::vector<IrTarget>{retry};
      if(i==gate_i){
        it=MachineItem::op(0x5c,opcode_by_code(0x5c).name);edited.push_back(it);
        edited.push_back(MachineItem::address(yes));
        edited.insert(edited.end(),a.begin()+static_cast<std::ptrdiff_t>(draw),a.begin()+static_cast<std::ptrdiff_t>(end+1));
        edited.push_back(MachineItem::label(yes));continue;
      }
      if(rev[i]!=missing)retained.emplace(rev[i],edited.size());
      edited.push_back(std::move(it));
    }
    if (reload == missing) continue;
    const auto chunks = chains(edited);
    if (chunks.size() < 2) continue;
    std::vector<detail::PlacementWindow> windows;
    int cells = 0;
    for (const auto& chunk : chunks) {
      windows.push_back({chunk.width});
      cells += chunk.width;
    }
    if (cells >= original_size) continue;
    const Index before(edited);std::vector<Id> chunk_of(edited.size());
    for(Id n=0;n<chunks.size();++n)for(Id i=chunks[n].begin;i<chunks[n].end;++i)chunk_of[i]=n;
    std::map<Id,int> pins;
    const auto pin=[&](Id i,int pc){auto [t,inserted]=pins.emplace(i,pc);return inserted||t->second==pc;};
    bool valid=pin(before.label.at(retry),th.landing);
    // The family checker proves that all non-data charges discard their
    // numeric word, including its stack copies. Other runtime charges may
    // be ordinary data even if they also name a command: keep their origins.
    for(const auto& [name,address]:*protected_targets)
      if(!std::binary_search(family.charge_targets.begin(),family.charge_targets.end(),name))
        valid=valid&&before.label.contains(name)&&pin(before.label.at(name),address);
    for(auto i:alias_cells)valid=valid&&retained.contains(i)&&pin(retained.at(i),old.pc[i]);
    for(const auto& e:f.external_entries)if(e.kind==ExternalEntryKind::Main)
      valid=valid&&retained.contains(e.entry.item_index)&&pin(retained.at(e.entry.item_index),e.entry.address);
    if(f.empty_return_target){Id i=f.empty_return_target->item_index;valid=valid&&retained.contains(i)&&pin(retained.at(i),old.pc[i]);}
    for(const auto& it:edited)if(it.indirect_flow_targets&&!role(it,"late-decimal-selector-consumer")&&!home.contains(it.opcode&15))
      for(const auto& dest:*it.indirect_flow_targets){
        const auto* name=std::get_if<std::string>(&dest);if(!name||!before.label.contains(*name)){valid=false;break;}
        if(*name==retry)continue;
        valid=valid&&old.label.contains(*name)&&pin(before.label.at(*name),old.pc[old.label.at(*name)]);
      }
    if (!valid || !before.label.contains(seed_label)) continue;
    const auto constrain = [&](Id item, int lo, int hi) {
      if (item >= edited.size()) return false;
      const auto n = chunk_of[item];
      return windows[n].constrain(before.pc[item] - before.pc[chunks[n].begin], lo, hi);
    };
    // Preserve the entry chain, all external/dark pins, and the complete
    // interval of admissible seed addresses before searching any orders.
    const Id seed_item = before.label.at(seed_label);
    valid = constrain(0, 0, 0) &&
            constrain(seed_item, std::max(domain.minimum, domain.original), domain.maximum);
    for (const auto& [item, pc] : pins)
      valid = valid && constrain(item, pc, pc);
    std::map<int,Id> targets;
    for (const auto& it : edited) {
      if (!valid || !it.indirect_flow_targets || !home.contains(it.opcode & 15)) continue;
      const auto name = target(it);
      if (!name || !before.label.contains(*name)) { valid = false; break; }
      const Id dest = before.label.at(*name);
      const auto [pos, fresh] = targets.emplace(it.opcode & 15, dest);
      valid = (fresh || pos->second == dest) && constrain(dest, 0, 99);
    }
    if (!valid || std::any_of(groups.begin(), groups.end(),
                              [&](int group) { return !targets.contains(group); })) continue;

    // Covers the entire former eight-chain search (13,701 prefixes with
    // the entry pinned), without rejecting larger constrained problems.
    std::size_t remaining = 16384;
    std::optional<LayoutSearchArtifact> winner;
    detail::visit_chain_placements(windows, remaining, [&](const auto& order, const auto& start) {
      const auto at = [&](Id i) {
        const auto n = chunk_of[i];
        return start[n] + before.pc[i] - before.pc[chunks[n].begin];
      };
      const int seed = at(seed_item);
      std::vector<std::vector<bool>> allowed(groups.size(), std::vector<bool>(available.size()));
      for (Id k = 0; k < groups.size(); ++k) {
        const int address = at(targets.at(groups[k]));
        for (Id dest = 0; dest < available.size(); ++dest)
          allowed[k][dest] = binding(home.at(available[dest]), address).has_value();
      }
      return detail::visit_home_assignments(allowed, [&](const auto& assigned) {
        auto words = original.preloads;
        words[hp.word].value = lit.value;
        std::map<int,int> coloring;
        for (Id k = 0; k < groups.size(); ++k) {
          const auto& hw = home.at(available[assigned[k]]);
          words[hw.word].value = *binding(hw, at(targets.at(groups[k])));
          coloring.emplace(groups[k], hw.r);
        }
        Code placed;
        placed.reserve(edited.size());
        for (Id n : order) for (Id i = chunks[n].begin; i < chunks[n].end; ++i) {
          auto it = edited[i];
          if (it.indirect_flow_targets && coloring.contains(it.opcode & 15)) {
            it.opcode = (it.opcode & 0xf0) | coloring.at(it.opcode & 15);
            it.mnemonic = opcode_by_code(it.opcode).name;
          }
          if (role(it, sid))
            std::replace(it.roles.begin(), it.roles.end(), oldval,
                         "selector-sunk-literal-value:" + std::to_string(seed));
          placed.push_back(std::move(it));
        }
        auto bound = rebind_layout_search_artifact(
            {std::move(placed), std::move(words), projected.optimizations});
        if (!bound || shared_helper_dual_mode_closure_rejection_reason(
                          bound->items, ctrl.address_space_model)) return false;
        auto closed = shared_post_layout_control_flow(bound->items, ctrl);
        if (!closed || !closed->proved) return false;
        auto delivered = family;
        delivered.literal_value = seed;
        if (!passes::prove_deferred_selector_data_literal_layout(delivered, bound->items, *closed))
          return false;
        auto selection = shared_selector_consistent_execution_graph(
            bound->items, closed, 20000, SelectorLiteralTransport::ProveStableBranches);
        if (!selection || !selection->proved) return false;
        const auto final_flow = shared_post_layout_projected_flow(closed, selection);
        if (!final_flow || !detail::prove_integer_reload_at(
                bound->items, *final_flow, at(reload), paid, op(a, lit.last))) return false;
        bound->optimizations.push_back({"coupled-payload-guard-placement",
            "Threaded a branch-exclusive store, inverted its independent selection exit, recolored stable flow homes, "
            "pooled an exact decimal and placed complete fallthrough chains inside the certified reduction seed domain."});
        if (contracted)
          *contracted = contract_rental(*bound, hp, yes, retry, delivered, domain, ctrl, opt);
        winner = std::move(bound);
        return true;
      });
    });
    if (winner) return winner;
  }
  return {};
}
} // namespace mkpro::core
