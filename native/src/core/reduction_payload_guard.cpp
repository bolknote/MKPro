#include "mkpro/core/reduction_payload_guard.hpp"
#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/detail/cell_provenance.hpp"
#include "mkpro/core/indirect_addressing.hpp"
#include "mkpro/core/opcodes.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <set>
#include <tuple>

namespace mkpro::core {
namespace {
using Items = std::vector<MachineItem>;
int op(const Items& v, std::size_t i) {
  return i < v.size() && v[i].kind == MachineItemKind::Op && !v[i].raw
      ? v[i].opcode : -1;
}
bool direct_read(int c) { return c >= 0x60 && c <= 0x6e; }
bool direct_store(int c) { return c >= 0x40 && c <= 0x4e; }
bool clean(const MachineItem& i) {
  return !i.raw && !i.manual_interaction && !i.formal_opcode && !i.hidden &&
      std::all_of(i.roles.begin(),i.roles.end(),detail::is_cell_origin_provenance) &&
      !i.indirect_flow_targets && !i.indirect_flow_formal_targets &&
      !i.indirect_memory_targets && i.semantic_call_origins.empty();
}
std::size_t next(const Items& v, std::size_t i) {
  if (i < v.size()) ++i;
  while (i < v.size() && v[i].kind == MachineItemKind::Label) ++i;
  return i;
}
// Ignore only unannotated no-ops when locating the arithmetic spine.
// The proof below still walks each physical edge, including these cells.
std::size_t next_value(const Items& v, std::size_t i) {
  auto j = next(v, i);
  while (j < v.size() && op(v, j) == 0x54 && clean(v[j])) j = next(v, j);
  return j;
}
std::size_t fall_item(const Items& v, std::size_t i) {
  const auto after = next(v,i);
  return after < v.size() && v[after].kind == MachineItemKind::Address ? next(v,after) : after;
}
bool cond(int code, int direct, int indirect) {
  return code == direct || (code >= indirect + 7 && code <= indirect + 14);
}
struct Access { bool reads = false, writes = false, plain_kill = false; };
Access access(const Items& v, const AuthoritativePostLayoutControlFlow& f, std::size_t i, int reg) {
  const int c = op(v,i);
  if (c < 0 || c > 0xee) return {true,true,false};
  if (c == 0x40 + reg) return {false,true,true};
  if (c == 0x60 + reg) return {true,false,false};
  static constexpr std::array<int,4> fl{0x5d,0x5b,0x58,0x5a};
  if (reg < 4 && c == fl[static_cast<std::size_t>(reg)]) return {true,true,false};
  Access a;
  if (c >= 0x70) {
    if ((c & 15) == reg) {
      a.reads = true;
      a.writes = indirect_selector_mutation(reg) != IndirectSelectorMutation::Stable;
    }
    const int family = c & 0xf0;
    if (family == 0xb0 || family == 0xd0) {
      const auto t = f.indirect_memory_targets.find(i);
      if (t == f.indirect_memory_targets.end() ||
          std::find(t->second.begin(),t->second.end(),reg) != t->second.end()) {
        a.reads |= family == 0xd0;
        a.writes |= family == 0xb0;
      }
    }
  }
  return a;
}
using Guard = ReductionPayloadGuard;
enum class Phase { Cold, Hot, Pending, KillKey, KillPayload, KillBoth };

bool prove_row(const Items& v, const AuthoritativePostLayoutControlFlow& f,
    const Guard& h, const PostLayoutExternalEntryContexts& entries,
    const PostLayoutNumericRangeProof& stack, const PostLayoutRegisterNumericProof& regs,
    bool main_negative, std::size_t limit) {
  using Row = std::tuple<std::size_t,Phase,bool>;
  const auto n = f.execution_states.size();
  std::deque<Row> todo;
  std::set<Row> seen;
  const auto push = [&](std::size_t s, Phase p, bool neg) {
    const Row r{s,p,neg};
    if (seen.insert(r).second) todo.push_back(r);
  };
  for (std::size_t s=0;s<n;++s) if (entries.external[s])
    push(s,Phase::Cold,entries.main[s] && main_negative);
  const auto range = [&](std::size_t s) -> std::optional<OrdinaryNumericRange> {
    auto it=stack.stack_before_state.find(s);
    if(it==stack.stack_before_state.end() || !it->second[0].ordinary) return std::nullopt;
    return it->second[0].range;
  };
  const auto only = [&](std::size_t s,std::size_t expected)->std::optional<std::size_t>{
    while (f.execution_edges[s].size() == 1U) {
      const auto& edge = f.execution_edges[s].front();
      const auto item = f.execution_states[edge.target_state].item_index;
      if (edge.kind != PostLayoutExecutionEdgeKind::Fallthrough ||
          item != next(v, f.execution_states[s].item_index)) return std::nullopt;
      if (item == expected) return edge.target_state;
      if (op(v, item) != 0x54 || !clean(v[item])) return std::nullopt;
      s = edge.target_state;
    }
    return std::nullopt;
  };
  const auto max_item = next_value(v,h.key_read);
  bool found_update=false,found_exit=false;
  std::set<std::size_t> live;
  while(!todo.empty()){
    if(seen.size()>limit) return false;
    auto [s,p,negative]=todo.front();todo.pop_front();
    const auto i=f.execution_states[s].item_index;
    const auto c=op(v,i);
    if(i==h.key_read){
      if(p!=Phase::Cold && p!=Phase::Hot) return false;
      const auto sample=range(s);
      if(!sample || sample->lower<=0) return false;
      if(p==Phase::Cold){
        const auto row=regs.values.find(s);
        if(!negative || row==regs.values.end()) return false;
        const auto value=row->second.find(h.payload);
        if(value==row->second.end() || !value->second.ordinary || !value->second.range ||
           value->second.range->lower<=0 || value->second.range->upper>=sample->lower) return false;
      }
      // Recall lifts the same candidate. Kmax retains Y; both maxima are
      // identical even on first use. Minus overwrites the differing last-X.
      std::optional<std::size_t> at=s;
      for(auto site:{max_item,h.key_store,h.compare,h.update_guard}) {
        at=only(*at,site);if(!at) return false;
      }
      found_update=true;
      bool accepted=false;
      for(auto e:f.execution_edges[*at]){
        if(e.kind==PostLayoutExecutionEdgeKind::Fallthrough){accepted=true;push(e.target_state,Phase::Pending,false);}
        else if(e.kind!=PostLayoutExecutionEdgeKind::IndirectTarget && e.kind!=PostLayoutExecutionEdgeKind::DirectTarget)return false;
        else if(p==Phase::Hot) push(e.target_state,p,false);
      }
      if(!accepted && p==Phase::Cold)return false;
      continue;
    }
    if(i==h.payload_store){
      auto value=range(s);
      if(p!=Phase::Pending || !value || value->lower<=0) return false;
      for(auto t:f.execution_successors[s])push(t,Phase::Hot,false);
      continue;
    }
    if(i==h.exit_read){
      if(p!=Phase::Hot && (p!=Phase::Cold || !negative)) return false;
      auto at=only(s,h.exit_guard);if(!at)return false;
      bool continued=false;
      for(auto e:f.execution_edges[*at]){
        const bool success=e.kind==PostLayoutExecutionEdgeKind::Fallthrough;
        if(success!=(p==Phase::Hot))continue;
        continued=true;
        if(!success){push(e.target_state,p,negative);continue;}
        const auto r=e.target_state;
        if(f.execution_states[r].item_index!=h.exit_payload || f.execution_edges[r].size()!=1U ||
           f.execution_edges[r].front().kind!=PostLayoutExecutionEdgeKind::Fallthrough) return false;
        auto t=f.execution_edges[r].front().target_state;
        live.insert(t);push(t,Phase::KillBoth,false);found_exit=true;
      }
      if(!continued)return false;
      continue;
    }
    // Side entrances to either macro cannot borrow its data/stack proof.
    if(i==max_item || i==h.key_store || i==h.compare || i==h.update_guard ||
       i==h.exit_guard || i==h.exit_payload) return false;
    if(c<0 || v[i].raw || v[i].manual_interaction || c==0x50){
      if(p!=Phase::Cold)return false;
      negative=false;
    }
    const auto k=access(v,f,i,h.key), d=access(v,f,i,h.payload);
    if(p==Phase::Pending || p==Phase::Hot){
      if(k.reads||k.writes||d.reads||d.writes)return false;
      if(p==Phase::Pending && f.execution_edges[s].size()!=1U)return false;
    }else{
      bool kd=p==Phase::KillBoth||p==Phase::KillKey;
      bool dd=p==Phase::KillBoth||p==Phase::KillPayload;
      if((kd&&(k.reads||(k.writes&&!k.plain_kill)))||(dd&&(d.reads||(d.writes&&!d.plain_kill))))return false;
      if(k.plain_kill)kd=false;
      if(d.plain_kill)dd=false;
      if(k.writes){const auto x=range(s);negative=k.plain_kill&&x&&x->upper<0;}
      p=kd?(dd?Phase::KillBoth:Phase::KillKey):(dd?Phase::KillPayload:Phase::Cold);
    }
    if(f.execution_successors[s].empty()&&p!=Phase::Cold)return false;
    for(auto t:f.execution_successors[s])push(t,p,negative);
  }
  if(!found_update||!found_exit||live.empty())return false;
  return prove_post_layout_stack_state_equality(v,f,{live.begin(),live.end()},
      {{true,false,false,false},false,true},{.refine_runtime_selectors=false,
      .numeric_entry_closed=true,.transport_closed_entry_through_control=true,
      .use_indirect_store_entry_facts=true,.maximum_work=limit});
}
} // namespace

std::vector<ReductionPayloadGuard> reduction_payload_guard_shapes(const Items& v) {
  std::vector<Guard> out;
  for(std::size_t a=0;a<v.size();++a){
    const auto mx = next_value(v, a), w = next_value(v, mx);
    const auto sub = next_value(v, w), cmp = next_value(v, sub);
    if(!direct_read(op(v,a)) || op(v,mx)!=0x36 || op(v,w)!=op(v,a)-0x20 ||
       op(v,sub)!=0x11 || !cond(op(v,cmp),0x5e,0xe0) || !clean(v[a])||!clean(v[w]))continue;
    int key=op(v,a)&15;
    // The associated value may be computed rather than copied. Its
    // producer is left intact; propose stores up to the first control
    // boundary. Pending/Hot must still prove positivity and independence
    // from both exchanged homes for every path and setup environment.
    for (auto d = fall_item(v, cmp); d < v.size(); d = next(v, d)) {
      const int code = op(v, d);
      if (code < 0 || v[d].manual_interaction) break;
      if (!direct_store(code)) {
        if (code < 0x40 || direct_read(code) || (code == 0x54 && clean(v[d]))) continue;
        break;
      }
      if (!clean(v[d])) break;
      int payload=op(v,d)&15;
      if(payload!=key)for(std::size_t g=0;g<v.size();++g){
        const auto b=next_value(v,g),r=fall_item(v,b);
        if(g==a||op(v,g)!=0x60+key || !cond(op(v,b),0x59,0x90) ||
           op(v,r)!=0x60+payload || !clean(v[r]) || (op(v,b)>=0x70&&
           ((op(v,b)&15)==key||(op(v,b)&15)==payload)) || (op(v,cmp)>=0x70&&
           ((op(v,cmp)&15)==key||(op(v,cmp)&15)==payload)))continue;
        out.push_back({a,w,sub,cmp,d,g,b,r,key,payload});
      }
    }
  }
  return out;
}

bool prove_reduction_payload_guard(const Items& v,const AuthoritativePostLayoutControlFlow& f,
    const std::vector<PreloadReport>& loads,const Guard& h,NumericRangeInputPolicy policy,
    std::size_t limit){
  if(!f.proved||!limit)return false;
  const auto shapes=reduction_payload_guard_shapes(v);
  if(std::none_of(shapes.begin(),shapes.end(),[&](const auto& a){return
      std::tie(a.key_read,a.key_store,a.compare,a.update_guard,a.payload_store,a.exit_read,a.exit_guard,a.exit_payload,a.key,a.payload)==
      std::tie(h.key_read,h.key_store,h.compare,h.update_guard,h.payload_store,h.exit_read,h.exit_guard,h.exit_payload,h.key,h.payload);}))return false;
  auto lift=analyze_post_layout_automatic_entry_lift_with_indirect_flow_facts(v,f,limit);
  const auto external=resolve_post_layout_external_entry_contexts(f);
  if(!lift||!external)return false;
  std::vector<std::size_t> q{h.key_read,h.payload_store};
  for(std::size_t i=0;i<v.size();++i)if(op(v,i)==0x40+h.key)q.push_back(i);
  auto rows=finite_setup_proof_environments(loads);
  if(rows.empty())rows.push_back(loads);
  for(const auto& row:rows){
    auto b=prove_post_layout_bank_stack_numeric_values(v,f,*lift,q,row,limit,policy);
    auto r=prove_post_layout_register_numeric_values(v,f,*lift,{{h.key_read,{h.payload}}},&row,limit,policy);
    if(b.exhausted||r.exhausted)return false;
    const auto domains=evaluate_exact_finite_setup_preload_values(row);
    const auto it=domains.find(h.key);
    bool neg=it!=domains.end()&&!it->second.empty()&&std::all_of(it->second.begin(),it->second.end(),
        [](const auto& s){auto a=bound_ordinary_decimal(s);return a&&a->upper<0;});
    if(!prove_row(v,f,h,*external,b,r,neg,limit))return false;
  }
  return true;
}
} // namespace mkpro::core
