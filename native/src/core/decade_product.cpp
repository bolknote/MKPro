#include "mkpro/core/decade_product.hpp"
#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/detail/cell_provenance.hpp"
#include "mkpro/core/opcodes.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

namespace mkpro::core {
namespace {
using Id = std::size_t;
using Code = std::vector<MachineItem>;
using Image = std::set<int>; // exact hundredths, not interval endpoints
using Graph = AuthoritativePostLayoutControlFlow;

int opcode(const Code& code, Id i) {
  return i < code.size() && code[i].kind == MachineItemKind::Op && !code[i].raw
      ? code[i].opcode : -1;
}

bool ordinary_cell(const MachineItem& it) {
  return !it.raw && !it.hidden && !it.manual_interaction && !it.procedure_boundary &&
      !it.formal_opcode && !it.indirect_flow_targets && !it.indirect_memory_targets &&
      !it.indirect_flow_formal_targets && it.semantic_call_origins.empty() &&
      std::all_of(it.roles.begin(),it.roles.end(),detail::is_cell_origin_provenance);
}

// For an integer divided by a divisor of 100 the exact fractional part
// terminates in at most two places. Eight-digit rounding can also leave just
// one place, or none. Include ALL tenths, independently of the rounding tie.
// In particular, never infer an integral result from a modulo-like expression.
Image fractional_image(int divisor) {
  Image image;
  for (int step : {100 / divisor, 10})
    for (int n = step - 100; n < 100; n += step) image.insert(n);
  return image;
}

// ROM-backed finite identity. Arbitrary tenths are NOT safe: e.g. 10^0.5/10
// and 10^(-0.5) disagree in the last digits. Bounds keep both powers normal.
bool shift_exact(int hundredths) {
  return hundredths >= -600 && hundredths <= 700 && hundredths % 20 == 0;
}

struct Inputs {
  const Code& code;
  const Graph& graph;
  const std::vector<bool>& lift;
  const PostLayoutNumericRangeProof& facts;
  std::vector<std::vector<Id>> incoming;
  std::vector<bool> external;
  Id fuel = 24000;

  Inputs(const Code& items, const Graph& flow, const std::vector<bool>& lifts,
         const PostLayoutNumericRangeProof& proof)
      : code(items),graph(flow),lift(lifts),facts(proof),
        incoming(flow.execution_states.size()),external(incoming.size(),false) {
    for (Id s=0; s<incoming.size(); ++s) {
      for (auto dest:graph.execution_successors[s]) incoming[dest].push_back(s);
      for (const auto& entry:graph.external_entries)
        if (entry.entry.item_index == item(s)) external[s]=true;
    }
  }
  Id item(Id s) const { return graph.execution_states[s].item_index; }
  int op(Id s) const { return opcode(code,item(s)); }
  bool ordinary(Id s) const {
    const auto row=facts.stack_before_state.find(s);
    return row!=facts.stack_before_state.end() && row->second[0].ordinary;
  }
  std::optional<Id> prior(Id s) const {
    if (external[s] || incoming[s].size()!=1U) return {};
    Id p=incoming[s].front();
    if (graph.execution_edges[p].size()!=1U ||
        graph.execution_edges[p].front().kind!=PostLayoutExecutionEdgeKind::Fallthrough)
      return {};
    return p;
  }
  // Follow exact callers back to every reaching definition. An intervening
  // counter, possible indexed write, manual entry or opaque mutation is a
  // barrier. A cycle without any grounded writer cannot supply an image.
  std::optional<std::set<Id>> writers(Id read) {
    const int reg=op(read)-0x60;
    static constexpr std::array<int,4> fl{0x5d,0x5b,0x58,0x5a};
    std::set<Id> seen, stores;
    std::vector<Id> todo{read};
    while(!todo.empty()){
      Id s=todo.back();todo.pop_back();
      if(!seen.insert(s).second)continue;
      if(!fuel || external[s] || incoming[s].empty())return {};
      --fuel;
      for (auto p:incoming[s]) {
        int c=op(p);
        if(c==0x40+reg) {stores.insert(p);continue;}
        if(c<0 || c==0x50 || code[item(p)].manual_interaction ||
           (reg<4 && c==fl[static_cast<Id>(reg)]) || (c>=0x70 && (c&15)==reg))
          return {};
        if ((c&0xf0)==0xb0) {
          auto it=graph.indirect_memory_targets.find(item(p));
          if(it==graph.indirect_memory_targets.end() ||
             std::find(it->second.begin(),it->second.end(),reg)!=it->second.end())return {};
        }
        todo.push_back(p);
      }
    }
    if(stores.empty())return {};
    return stores;
  }
  bool unit(Id read) {
    const auto stores=writers(read);
    if(!stores)return false;
    for(auto w:*stores) {
      auto p=prior(w);
      if(!p || op(*p)!=0x32)return false;
    }
    return true;
  }

  // Evaluate only straight-line decimal quantizers and exact copies. The
  // producer, constant, destination and stack depth are not inferred from
  // source names. Unknown external X cannot seed the quantizer.
  std::optional<Image> before(Id s, unsigned depth=0) {
    if(!fuel || depth>48 || external[s] || incoming[s].empty())return {};
    --fuel;
    if(auto it=facts.x_before_state.find(s);it!=facts.x_before_state.end()){
      const auto& r=it->second;
      if(r.integral && r.lower>=-6 && r.upper<=7 && r.lower<=r.upper) {
        Image values;
        for(auto n=r.lower;n<=r.upper;++n)values.insert(static_cast<int>(n)*100);
        return values;
      }
    }
    Image out;
    for (Id p:incoming[s]) {
      int c=op(p);
      if(c<0 || code[item(p)].manual_interaction)return {};
      if(c>=0x60 && c<=0x6e) {
        auto stores=writers(p);
        if(!stores)return {};
        for(Id w:*stores) {
          auto values=before(w,depth+1);
          if(!values)return {};
          out.insert(values->begin(),values->end());
        }
      } else if(c==0x52 || c==0x53 || c==0x51 || (c&0xf0)==0xa0 || (c&0xf0)==0x80 ||
                (c>=0x40 && c<=0x4e)) {
        auto values=before(p,depth+1);
        if(!values)return {};
        out.insert(values->begin(),values->end());
      } else if(c==0x35) {
        auto div=prior(p);
        if(div && op(*div)==0x13) {
          auto literal=prior(*div);
          if(!literal || !lift[*literal])return {};
          auto trunc=prior(*literal);
          int d=op(*literal);
          if(!trunc || op(*trunc)!=0x34 || !ordinary(*trunc) ||
             d<1 || d>9 || 100%d!=0)return {};
          auto values=fractional_image(d);
          out.insert(values.begin(),values.end());
        } else {
          auto values=before(p,depth+1);
          if(!values)return {};
          for(int n:*values)out.insert(n%100);
        }
      } else if(c>=0x10 && c<=0x12) {
        auto literal=prior(p);
        if(!literal || op(*literal)<0 || op(*literal)>9 || !lift[*literal])return {};
        auto values=before(*literal,depth+1);
        if(!values)return {};
        int d=op(*literal);
        for(int n:*values) {
          int result=c==0x12 ? n*d : n+(c==0x10 ? d : -d)*100;
          if(result < -100000 || result > 100000)return {};
          out.insert(result);
        }
      } else return {};
    }
    if(out.empty() || out.size()>256U)return {};
    return out;
  }
};
} // namespace

std::optional<Code> shift_decade_product(const Code& code, const Graph& g,
    const std::vector<PreloadReport>& loads, Id first, NumericRangeInputPolicy policy) {
  if(!g.proved || first>=code.size() || code.size()-first<5 ||
     opcode(code,first)!=0x15 || opcode(code,first+1)<0x60 || opcode(code,first+1)>0x6e ||
     opcode(code,first+2)<0x67 || opcode(code,first+2)>0x6e ||
     opcode(code,first+3)!=0x13 || opcode(code,first+4)!=0x12)return {};
  const int reg=opcode(code,first+2)&15;
  bool denominator=false;
  for(const auto& w:loads) {
    if(w.register_name.size()!=1 || register_index(w.register_name)!=reg)continue;
    if(denominator || w.value!="10" || w.setup_source_line || w.setup_expression ||
       w.setup_expression_text || w.setup_target_name || w.transposed_setup_home ||
       !w.setup_input_values.empty() || w.retunable_natural_fractional_prefix)return {};
    denominator=true;
  }
  if(!denominator)return {};
  for(Id i=0;i<code.size();++i) {
    if(code[i].kind!=MachineItemKind::Op)continue;
    const int c=opcode(code,i);
    if(c<0 || c==0x40+reg || (c>=0x70 && (c&15)==reg))return {};
    if((c&0xf0)==0xb0) {
      auto row=g.indirect_memory_targets.find(i);
      if(row==g.indirect_memory_targets.end() ||
         std::find(row->second.begin(),row->second.end(),reg)!=row->second.end())return {};
    }
  }
  for(Id i=first+1;i<=first+4;++i)if(!ordinary_cell(code[i]))return {};
  if(code[first].manual_interaction || code[first].formal_opcode || code[first].hidden)return {};
  for(auto& e:g.external_entries)
    if(e.entry.item_index>=first && e.entry.item_index<=first+4)return {};
  auto lift=analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(code,g,200000);
  if(!lift)return {};
  std::vector<Id> demand{first};
  for(Id i=0;i<code.size();++i)if(opcode(code,i)==0x34)demand.push_back(i);
  auto facts=prove_post_layout_bank_stack_numeric_values(code,g,*lift,demand,loads,200000,policy);
  if(facts.exhausted)return {};
  Inputs input(code,g,*lift,facts);
  std::set<Id> exits;
  for(Id s=0;s<g.execution_states.size();++s) {
    const auto& state=g.execution_states[s];
    if(state.operand_item_index && *state.operand_item_index>=first &&
       *state.operand_item_index<=first+4)return {};
    Id i=state.item_index;
    if(i<first || i>first+4)continue;
    if(has_noncanonical_post_layout_counter(state,g.address_space_model))return {};
    if(i>first) {
      if(input.external[s] || input.incoming[s].empty())return {};
      for(Id p:input.incoming[s])if(input.item(p)!=i-1)return {};
    }
    if(i==first) {
      if(!(*lift)[s])return {};
      auto values=input.before(s);
      if(!values || !std::all_of(values->begin(),values->end(),shift_exact))return {};
    }
    if(i==first+1 && !input.unit(s))return {};
    if(g.execution_edges[s].size()!=1U ||
       g.execution_edges[s].front().kind!=PostLayoutExecutionEdgeKind::Fallthrough)return {};
    Id after=g.execution_edges[s].front().target_state;
    if(i==first+4)exits.insert(after);
    else if(input.item(after)!=i+1)return {};
  }
  // The old two pushes lose Z and T. The replacement can retain Z, and
  // neither last-X nor the decimal shadow is interchangeable by assumption.
  if(exits.empty() || !prove_post_layout_stack_state_equality(code,g,{exits.begin(),exits.end()},
       {{true,true,false,false},false,false},{.refine_runtime_selectors=false,
       .numeric_entry_closed=true,.transport_closed_entry_through_control=true,
       .use_indirect_store_entry_facts=true}))return {};
  Code out=code;
  out[first].opcode=1;
  out[first].mnemonic=opcode_by_code(1).name;
  // Keep the entry provenance (including leaf and call-origin markers)
  // on the first physical command, not on the relocated power operation.
  out[first+1]=MachineItem::op(0x11,opcode_by_code(0x11).name);
  out[first+2]=MachineItem::op(0x15,opcode_by_code(0x15).name);
  out[first+3]=code[first+1];
  return out;
}
} // namespace mkpro::core
