#include "mkpro/core/callee_hole_boundary_normalization.hpp"
#include "mkpro/core/detail/dense_ordered_worklist.hpp"
#include "mkpro/core/detail/post_layout_proof_cache.hpp"
#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/layout_search_artifact.hpp"
#include "mkpro/core/joint_representation_search.hpp"
#include "mkpro/core/passes/finite_mode_representation.hpp"
#include "mkpro/core/post_layout_numeric_ranges.hpp"
#include "mkpro/core/post_layout_progress_bounds.hpp"
#include "../src/core/numeric_progress_reuse.hpp"
#include "mkpro/core/post_layout_packed_sign.hpp"
#include "mkpro/emulator/mk61.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <future>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace mkpro::core {
PostLayoutNumericRangeProof bounded_numeric_uncached_for_testing(
    const std::vector<MachineItem>&, const AuthoritativePostLayoutControlFlow&,
    const std::vector<bool>&, const std::vector<std::size_t>&,
    const std::vector<PreloadReport>&, std::size_t, NumericRangeInputPolicy);
PostLayoutNumericRangeProof bounded_numeric_sparse_for_testing(
    const std::vector<MachineItem>&, const AuthoritativePostLayoutControlFlow&,
    const std::vector<bool>&, const std::vector<std::size_t>&,
    const std::vector<PreloadReport>&, std::size_t, NumericRangeInputPolicy);
}

namespace {
using namespace mkpro;
using namespace mkpro::core;
using mkpro::tests::require;

void append(std::vector<MachineItem>& items, std::initializer_list<int> codes) {
  for (const int code : codes)
    items.push_back(MachineItem::op(code, "quantized range contract"));
}
void target(std::vector<MachineItem>& items, int code, const std::string& label) {
  append(items, {code});
  items.push_back(MachineItem::address(label));
}
void stop(std::vector<MachineItem>& items) {
  append(items, {0x50});
  items.back().stop_disposition = StopDisposition::Terminal;
}
std::vector<int> bytecode(const std::vector<MachineItem>& items) {
  const auto resolved = resolve_machine_items(items);
  require(resolved.diagnostics.empty(), "quantized fixture must resolve");
  std::vector<int> codes;
  for (const auto& step : resolved.steps)
    codes.push_back(step.opcode);
  return codes;
}
PostLayoutNumericRangeProof ranges(
    const std::vector<MachineItem>& items, const std::vector<std::size_t>& requested,
    const std::vector<PreloadReport>& preloads = {}) {
  const auto flow = build_post_layout_control_flow(items);
  require(flow.proved, "quantized fixture needs an authoritative CFG");
  const auto lift = analyze_post_layout_automatic_entry_lift(items, flow, 100000);
  require(lift.has_value(), "quantized fixture needs entry-lift facts");
  return prove_post_layout_numeric_ranges(
      items, flow, *lift, requested, &preloads, 100000,
      NumericRangeInputPolicy::ValidatedRegisterTransport);
}
double number(std::string value) {
  std::replace(value.begin(), value.end(), ',', '.');
  std::istringstream stream(value);
  double mantissa = 0;
  int exponent = 0;
  require(static_cast<bool>(stream >> mantissa), "ROM must return an ordinary number: " + value);
  if (stream >> exponent)
    mantissa *= std::pow(10.0, exponent);
  return mantissa;
}
struct Fixture {
  std::vector<MachineItem> items;
  std::vector<PreloadReport> preloads{
      {.register_name="7", .value="3"},
      {.register_name="8", .value="0"},
      {.register_name="9", .value="0"}};
  std::size_t query = 0;
};
Fixture fixture(bool interactive, bool coefficient=false) {
  Fixture f; auto& v=f.items;
  append(v,{0x45});
  if(coefficient) {
    append(v,{1,0x42});
    for(int i=0;i<3;++i) append(v,{0x6b,0x62,1,0,0x13,0x12,0x4a});
  }
  v.push_back(MachineItem::label("body"));
  append(v,{0x69,0x68,0x38,0x49,0x11});
  target(v,0x5e,"changed");
  append(v,{0x67});
  f.query=v.size();
  if(coefficient) {
    append(v,{0x62,0x36,0x42,0x62,0x44,0x6b,0x6c,0x6d,0x6e,0x6b,0x10});
  }
  stop(v);
  v.push_back(MachineItem::label("changed"));
  append(v,{0x67,1,0x10,0x47});
  if(interactive){
    append(v,{0x50});v.back().stop_disposition=StopDisposition::Resumable;
    append(v,{0x48});
  }
  target(v,0x51,"body");
  return f;
}
int cells(const std::vector<MachineItem>& v){
  return static_cast<int>(std::count_if(v.begin(),v.end(),[](const auto& x){return x.kind!=MachineItemKind::Label;}));
}
MonotoneProgressProof progress(const Fixture& f, std::size_t budget=100000) {
  const auto control=build_post_layout_control_flow(f.items);
  require(control.proved,"progress fixture must have a complete CFG");
  const auto lift=analyze_post_layout_automatic_entry_lift(f.items,control,100000);
  require(lift.has_value(),"progress fixture needs lift facts");
  return prove_post_layout_monotone_progress(f.items,control,*lift,f.preloads,budget);
}

void shared_progress_numeric_proofs() {
  const auto f = fixture(false);
  const auto flow = build_post_layout_control_flow(f.items);
  const auto lift = analyze_post_layout_automatic_entry_lift(f.items, flow, 100000);
  require(flow.proved && lift.has_value(), "numeric sharing needs a complete input graph");
  const std::vector<std::size_t> queries{f.query};
  const auto policy = NumericRangeInputPolicy::ValidatedRegisterTransport;
  const auto reference = bounded_numeric_uncached_for_testing(
      f.items, flow, *lift, queries, f.preloads, 2000000, policy);
  const auto owner = detail::make_post_layout_proof_cache();
  const detail::PostLayoutProofCacheScope scope(owner);
  const auto run = [&] {
    return prove_post_layout_bounded_stack_numeric_values(
        f.items, flow, *lift, queries, f.preloads, 2000000, policy);
  };
  auto worker = std::async(std::launch::async, [&] {
    const detail::PostLayoutProofCacheScope inherited(owner);
    return run();
  });
  const auto local = run();
  const auto other = worker.get();
  const auto stats = [&] { return detail::post_layout_proof_cache_stats(*owner); };
  require(!reference.exhausted && reference.work > 0 && local.work == reference.work &&
              other.work == reference.work && local.x_before_state == reference.x_before_state &&
              other.x_before_state == reference.x_before_state &&
              stats().numeric_builds == 1 && stats().numeric_hits == 1,
          "independent workers must share a complete proof without changing logical work");
  auto changed = f.preloads;
  changed.front().value = "4";
  const auto expected = bounded_numeric_uncached_for_testing(
      f.items, flow, *lift, queries, changed, 2000000, policy);
  const auto actual = prove_post_layout_bounded_stack_numeric_values(
      f.items, flow, *lift, queries, changed, 2000000, policy);
  require(stats().numeric_builds == 2 && actual.x_before == expected.x_before &&
              actual.work == expected.work, "a changed initial register requires a new proof");
  auto scheduled = f.items;
  scheduled.front().compiler_scheduled = true;
  require(!same_layout_search_items(scheduled, f.items),
          "compiler-owned schedules are distinct layout inputs");
  (void)prove_post_layout_bounded_stack_numeric_values(
      scheduled, flow, *lift, queries, f.preloads, 2000000, policy);
  auto different = flow;
  ++different.explored_states;
  (void)prove_post_layout_bounded_stack_numeric_values(
      f.items, different, *lift, queries, f.preloads, 2000000, policy);
  require(stats().numeric_builds == 4, "typed schedule and exact graph must both participate");
  for (int repeat = 0; repeat < 2; ++repeat) {
    const auto limited = prove_post_layout_bounded_stack_numeric_values(
        f.items, flow, *lift, queries, f.preloads, 1, policy);
    require(limited.exhausted && limited.x_before.empty(), "no budget may be borrowed on replay");
  }
  require(stats().numeric_builds == 6, "exhausted proofs must not be retained");
  const auto fresh = detail::make_post_layout_proof_cache();
  const detail::PostLayoutProofCacheScope nested(fresh);
  (void)run();
  require(detail::post_layout_proof_cache_stats(*fresh).numeric_builds == 1,
          "independent compilations must not inherit another owner's numeric proof");
}

void relocated_progress_numeric_proofs() {
  {
    detail::ProgressTransferKey small, wide, other;
    small.put(127U);
    small.put(0U);
    wide.put(128U);
    other.put(0U);
    other.put(1U);
    require(small.equations.size() == 2U && wide.equations.size() == 2U &&
            small != wide && other != wide,
            "compact transfer keys must retain integer boundaries");
    detail::ProgressTransferKey left, right;
    left.put(-1);
    right.put(255U);
    left.word(std::string("a\0", 2));
    right.word(std::string("a\0", 2));
    require(left != right, "transfer keys must preserve all bits of signed values");
  }
  auto memo = detail::make_progress_reuse();
  constexpr auto ordinary = NumericRangeInputPolicy::ValidatedOrdinaryDecimalInput;
  constexpr auto transport = NumericRangeInputPolicy::ValidatedRegisterTransport;
  const auto run = [&](const Fixture& f, NumericRangeInputPolicy policy, bool expect_hit,
                       std::size_t budget, bool reject) {
    const auto flow = build_post_layout_control_flow(f.items);
    const auto lift = analyze_post_layout_automatic_entry_lift(f.items, flow, 100000);
    require(flow.proved && lift.has_value(), "relocated input needs a valid CFG");
    std::vector<std::size_t> queries;
    for (std::size_t i = 0; i < f.items.size(); ++i)
      if (f.items[i].kind == MachineItemKind::Op) queries.push_back(i);
    bool visited = false;
    const auto actual = detail::bounded_stack_unless_rejected(
        f.items, flow, *lift, queries, f.preloads, budget, policy,
        [&](const auto&) { visited = true; return reject; }, memo.get());
    if (reject) {
      require(visited && !actual, "an early rejection must not publish a fixed point");
      return std::size_t{0};
    }
    const auto ref = bounded_numeric_uncached_for_testing(
        f.items, flow, *lift, queries, f.preloads, budget, policy);
    require(actual && actual->work == ref.work && actual->exhausted == ref.exhausted &&
                actual->x_before == ref.x_before && actual->x_before_state == ref.x_before_state &&
                actual->stack_before_state.size() == ref.stack_before_state.size() &&
                actual->memory_selector_before_state.size() == ref.memory_selector_before_state.size(),
            "replay must preserve local positions, matched contexts and logical work");
    require(ref.exhausted || (visited != expect_hit), "unexpected progress memo hit or miss");
    for (const auto& [state, slots] : ref.stack_before_state) {
      const auto& row = actual->stack_before_state.at(state);
      for (std::size_t slot = 0; slot < slots.size(); ++slot)
        require(slots[slot].range == row[slot].range && slots[slot].ordinary == row[slot].ordinary &&
                    slots[slot].enclosure == row[slot].enclosure &&
                    slots[slot].excludes_pow10_faults == row[slot].excludes_pow10_faults,
                "replay cannot borrow another context's stack");
    }
    return ref.work;
  };
  constexpr std::size_t budget = 2000000;
  auto original = fixture(false);
  // An uncompressed product exceeds the key budget here. The visits to
  // any one origin are separated by the intervening loop instructions.
  const auto body = std::find_if(original.items.begin(), original.items.end(), [](const auto& op) {
    return op.kind == MachineItemKind::Label && op.name == "body";
  });
  require(body != original.items.end(), "missing progress loop");
  original.items.insert(std::next(body), 112, MachineItem::op(0x54, "neutral loop work"));
  run(original, transport, false, budget, true);
  // Replay only a counterexample. An independent consumer receives
  // the closed rows and may disagree, forcing the complete solution.
  run(original, transport, false, budget, true);
  run(original, transport, false, budget, false);
  auto moved = original;
  moved.items.insert(moved.items.begin(), MachineItem::label("new_entry"));
  const auto exit = std::find_if(moved.items.begin(), moved.items.end(), [](const auto& op) {
    return op.kind == MachineItemKind::Label && op.name == "changed";
  });
  require(exit != moved.items.end(), "missing progress target");
  moved.items.insert(exit, MachineItem::op(0x54, "unreachable padding"));
  const auto work = run(moved, transport, true, budget, false);
  require(work > 1U, "fixed point must have a nontrivial work charge");
  run(moved, transport, false, work - 1U, false);
  run(moved, ordinary, false, budget, false);
  moved.preloads.front().value = "6";
  run(moved, transport, false, budget, false);
  const auto increment = std::find_if(moved.items.begin(), moved.items.end(), [](const auto& op) {
    return op.kind == MachineItemKind::Op && op.opcode == 0x10;
  });
  require(increment != moved.items.end(), "missing numeric consumer");
  increment->opcode = 0x11;
  run(moved, transport, false, budget, false);
}

void dense_progress_numeric_equivalence() {
  {
    detail::DenseOrderedWorklist work(20001);
    require(work.empty(), "the ordered bit queue starts empty");
    for (const std::size_t rank : {20000U, 4096U, 64U, 63U, 0U, 4096U})
      work.insert(rank);
    require(work.pop_min() == 0 && work.pop_min() == 63, "queue orders bits within a word");
    work.insert(2);
    require(work.pop_min() == 2 && work.pop_min() == 64 && work.pop_min() == 4096 &&
                work.pop_min() == 20000 && work.empty(),
            "queue supports reinsertion below the current minimum, deduplication and multiple levels");
  }
  {
    constexpr std::size_t capacity = 345001;
    detail::DenseOrderedWorklist work(capacity);
    std::set<std::size_t> reference;
    const auto pop = [&] {
      require(!work.empty() && work.pop_min() == *reference.begin(),
              "cached minimum must follow the ordered set through every level");
      reference.erase(reference.begin());
      require(work.empty() == reference.empty(), "worklist must track empty transitions");
    };
    for (std::size_t i = 0; i < 8192; ++i) {
      const auto rank = i % 9 == 0 ? i % 65 : (i * 65537U) % capacity;
      work.insert(rank);
      work.insert(rank);
      reference.insert(rank);
      if (i % 3 != 0) pop();
    }
    while (!reference.empty()) pop();
    work.insert(capacity - 1U);
    require(work.pop_min() == capacity - 1U && work.empty(), "reuse after a complete drain");
  }
  // Include a loop carrying a computed coefficient through direct stores.
  // Run each variant with and without the extra copy chain.
  for (const auto& baseline : {fixture(false), fixture(true), fixture(false, true)}) {
    for (const bool with_copies : {false, true}) {
      auto f = baseline;
      if (with_copies) {
        // Both directions of a stack exchange, then a complete rotation.
        // Copies must remain independent as R7 changes on the backedge.
        const auto body = std::find_if(f.items.begin(), f.items.end(), [](const auto& item) {
          return item.kind == MachineItemKind::Label && item.name == "body";
        });
        require(body != f.items.end(), "missing loop entry for numeric transfers");
        std::vector<MachineItem> transfers;
        append(transfers, {0x14, 0x14, 0x25, 0x25, 0x25, 0x25});
        f.items.insert(std::next(body), transfers.begin(), transfers.end());
      }
      const auto flow = build_post_layout_control_flow(f.items);
      const auto lift = analyze_post_layout_automatic_entry_lift(f.items, flow, 100000);
      require(flow.proved && lift.has_value(), "dense progress fixture needs a proved CFG and entry mode");
      std::vector<std::size_t> queries;
      for (std::size_t at = 0; at < f.items.size(); ++at)
        if (f.items[at].kind == MachineItemKind::Op) queries.push_back(at);
      constexpr auto policy = NumericRangeInputPolicy::ValidatedRegisterTransport;
      const auto dense = bounded_numeric_uncached_for_testing(
          f.items, flow, *lift, queries, f.preloads, 2000000, policy);
      const auto sparse = bounded_numeric_sparse_for_testing(
          f.items, flow, *lift, queries, f.preloads, 2000000, policy);
      require(!dense.exhausted && dense.work == sparse.work && dense.exhausted == sparse.exhausted &&
                  dense.x_before == sparse.x_before && dense.x_before_state == sparse.x_before_state &&
                  dense.canonical_small_integer_states == sparse.canonical_small_integer_states &&
                  dense.canonical_memory_load_states == sparse.canonical_memory_load_states &&
                  dense.unreachable_states == sparse.unreachable_states &&
                  dense.nonnegative_words_before == sparse.nonnegative_words_before &&
                  dense.nonnegative_words_before_state == sparse.nonnegative_words_before_state &&
                  dense.stack_before_state.size() == sparse.stack_before_state.size() &&
                  dense.memory_selector_before_state.size() == sparse.memory_selector_before_state.size(),
              "dense and sparse progress analysis must retain identical state facts and work");
      for (const auto& [state, slots] : dense.stack_before_state) {
        const auto found = sparse.stack_before_state.find(state);
        require(found != sparse.stack_before_state.end(), "sparse stack state must exist");
        for (std::size_t slot = 0; slot < slots.size(); ++slot)
          require(slots[slot].range == found->second[slot].range &&
                      slots[slot].ordinary == found->second[slot].ordinary &&
                      slots[slot].enclosure == found->second[slot].enclosure &&
                      slots[slot].excludes_pow10_faults == found->second[slot].excludes_pow10_faults,
                  "dense and sparse stack slots must agree");
      }
      for (const auto& [state, word] : dense.memory_selector_before_state) {
        const auto found = sparse.memory_selector_before_state.find(state);
        require(found != sparse.memory_selector_before_state.end() && word.range == found->second.range &&
                    word.integer_selector_word == found->second.integer_selector_word &&
                    word.normalized_or_payload == found->second.normalized_or_payload,
                "dense and sparse selector-word facts must agree");
      }
      if (with_copies) {
        require(dense.work > 1U, "transfer fixture must do measurable work");
        const auto limited = bounded_numeric_uncached_for_testing(
            f.items, flow, *lift, queries, f.preloads, dense.work - 1U, policy);
        const auto limited_sparse = bounded_numeric_sparse_for_testing(
            f.items, flow, *lift, queries, f.preloads, dense.work - 1U, policy);
        require(limited.exhausted && limited_sparse.exhausted &&
                    limited.work == limited_sparse.work && limited.stack_before_state.empty() &&
                    limited.x_before.empty() && limited.memory_selector_before_state.empty(),
                "sharing transfers cannot change the budget or export partial proofs");
      }
    }
  }
}
std::string word(const std::array<unsigned,7>& digits) {
  static const std::array<const char*,16> names{
    "0","1","2","3","4","5","6","7","8","9","-","L","\u0421","\u0413","\u0415","_"};
  std::string result="8.";
  for(const auto digit:digits)result+=names.at(digit);
  return result;
}
void native_rank_facts() {
  for(unsigned left=0;left<16;++left)
    for(unsigned right=0;right<16;++right) {
      std::array<unsigned,7> a{},b{},c{};
      bool grows=false;
      for(std::size_t i=0;i<7;++i) {
        a[i]=(left+static_cast<unsigned>(3*i))%16;
        b[i]=(right+static_cast<unsigned>(5*i))%16;
        c[i]=a[i]|b[i];grows=grows||c[i]!=a[i];
      }
      emulator::MK61 calc;
      require(calc.load_program({0x61,0x62,0x38,0x43,0x11,0x44,0x63,0x63,0x11,0x50}).diagnostics.empty(),
              "native OR rank fact must load");
      calc.set_register("1",word(a));calc.set_register("2",word(b));calc.set_register("5",word(c));
      calc.press_sequence({"\u0412/\u041e","\u0421/\u041f"});
      require(calc.run_until_stable(2000,8).stopped,"native OR rank fact must stop");
      require(calc.read_register("3")==calc.read_register("5"),
              "OR must retain every existing payload bit and canonicalize its result");
      require(number(calc.read_register("X"))==0,
              "subtracting identical canonical words must yield zero, including raw BCD digits");
      if(!grows)require(number(calc.read_register("4"))==0,
              "a nonzero retained-operand comparison must imply payload growth");
    }
}
void bounded_ranges_and_input() {
  for(bool interactive:{false,true}) {
    auto f=fixture(interactive);
    const auto p=progress(f);
    require(p.witness && p.witness->register_index==9 && p.witness->maximum_traversals==29,
            "OR feedback must yield its finite payload resource");
    const auto proof=ranges(f.items,{f.query},f.preloads);
    require(!proof.exhausted && proof.x_before.at(f.query)==OrdinaryNumericRange{3,32,true},
            "a bounded growth loop must preserve an ordinary accumulator range");
    auto again=progress(f);
    require(again.work==p.work && again.witness->source_state==p.witness->source_state &&
            again.witness->target_state==p.witness->target_state,
            "progress witnesses and work counts must be deterministic");
    require(progress(f,1).exhausted && !progress(f,1).witness,
            "resource analysis exhaustion must not export a witness");
    const auto control=build_post_layout_control_flow(f.items);
    const auto lift=analyze_post_layout_automatic_entry_lift(f.items,control,100000);
    require(!expand_post_layout_progress(f.items,control,*lift,*p.witness,1),
            "state-product exhaustion must fail closed");
    const auto product = expand_post_layout_progress(f.items, control, *lift, *p.witness, 100000);
    require(product.has_value(), "a bounded fixture must have a reachable state product");
    const auto& origin = product->original_states;
    const auto& rank = product->analysis_order;
    const auto& graph = product->control;
    const auto last = p.witness->maximum_traversals + 1U;
    std::size_t advances = 0, cut = 0;
    for (std::size_t i = 0; i < graph.execution_states.size(); ++i) {
      require(i == 0 || rank[i - 1] < rank[i] ||
                  (rank[i - 1] == rank[i] && origin[i - 1] < origin[i]),
              "rows must retain original priority inside each progress layer");
      require(graph.execution_states[i] == control.execution_states[origin[i]] &&
                  product->automatic_entry_lift[i] == (*lift)[origin[i]],
              "rank packing must preserve execution contexts and lift facts");
      const auto& edges = graph.execution_edges[i];
      auto next = edges.begin();
      for (const auto& edge : control.execution_edges[origin[i]]) {
        const bool growth = origin[i] == p.witness->source_state &&
            edge.target_state == p.witness->target_state && edge.kind == p.witness->edge_kind;
        if (growth && rank[i] == last) {
          ++cut;
          continue;
        }
        require(next != edges.end() && next->target_state < origin.size(),
                "every feasible typed edge must survive packing");
        const auto to = next->target_state;
        auto projected = *next++;
        projected.target_state = origin[to];
        require(projected == edge, "the typed edge must project to its original target");
        if (growth) {
          require(rank[to] == rank[i] + 1U, "growth must advance one layer");
          ++advances;
        } else if (rank[i] > 0 && rank[i] <= last && rank[to] > 0 && rank[to] <= last) {
          require(rank[to] == rank[i], "ordinary intra-loop edges cannot advance progress");
        }
      }
      require(next == edges.end(), "rank packing cannot invent an edge");
    }
    require(advances == p.witness->maximum_traversals && cut == 1,
            "only the final infeasible growth edge may be omitted");
  }

  auto f=fixture(true);
  emulator::MK61 calc;
  require(calc.load_program(bytecode(f.items)).diagnostics.empty(),"rank loop ROM load");
  for(const auto& p:f.preloads)calc.set_register(p.register_name,p.value);
  calc.press_sequence({"\u0412/\u041e","\u0421/\u041f"});
  require(calc.run_until_stable(2000,8).stopped && number(calc.read_register("X"))==4,
          "the first OR can canonicalize zero without setting a payload bit");
  int expected=4;
  for(std::size_t position=0;position<7;++position)
    for(unsigned bit=0;bit<4;++bit) {
      std::array<unsigned,7> digits{};digits[position]=1U<<bit;
      calc.input_number(word(digits));
      calc.press("\u0421/\u041f");
      require(calc.run_until_stable(2000,8).stopped &&
                  number(calc.read_register("X"))==++expected,
              "each new payload bit must fund exactly one guarded update");
    }
  calc.input_number("0");calc.press("\u0421/\u041f");
  require(calc.run_until_stable(2000,8).stopped && number(calc.read_register("X"))==32,
          "all 28 bits plus canonicalization must exhaust the proved 29-step resource");
}
void indirect_progress_contracts() {
  for(const int condition:{0x7e,0xee}) {
    Fixture f;auto& v=f.items;append(v,{0x45});
    v.push_back(MachineItem::label("body"));append(v,{0x69,0x68,0x38,0x49,0x11,0x43});
    const auto guard=v.size();append(v,{condition});
    v.back().indirect_flow_targets=std::vector<IrTarget>{condition==0x7e?"done":"changed"};
    const auto done=[&]{v.push_back(MachineItem::label("done"));append(v,{0x67});stop(v);};
    if(condition==0xee)done();
    v.push_back(MachineItem::label("changed"));append(v,{0x32,0x67,1,0x10,0x47});
    target(v,0x51,"body");if(condition==0x7e)done();
    int pc=0,target_pc=-1;
    for(const auto& item:v)if(item.kind==MachineItemKind::Label){
      if(item.name==(condition==0x7e?"done":"changed"))target_pc=pc;
    }else ++pc;
    require(target_pc>=0,"indirect progress target resolves");
    f.preloads.push_back({.register_name="e",.value=std::to_string(target_pc)});
    const auto witness=progress(f);
    require(witness.witness && witness.witness->register_index==9 &&
        witness.witness->edge_kind==(condition==0x7e?PostLayoutExecutionEdgeKind::Fallthrough:
            PostLayoutExecutionEdgeKind::IndirectTarget),"indirect predicates retain exact growth polarity");
    const auto flow=build_post_layout_control_flow(v);
    const auto lift=analyze_post_layout_automatic_entry_lift(v,flow,100000);
    require(lift.has_value(),"indirect progress entry facts");
    std::vector<std::size_t> queries;
    for(std::size_t s=0;s<flow.execution_states.size();++s)
      if(v[flow.execution_states[s].item_index].opcode==0x32)queries.push_back(s);
    const auto sign=prove_post_layout_packed_sign_inputs(v,flow,*lift,queries,&f.preloads);
    require(!queries.empty() && sign.signs.size()==queries.size() &&
        std::all_of(sign.signs.begin(),sign.signs.end(),[](const auto& row){return row.second==-1;}),
        "a transparent store and indirect guard retain the negative producer certificate");
    emulator::MK61 calc;require(calc.load_program(bytecode(v)).diagnostics.empty(),"indirect progress ROM load");
    for(const auto& word:f.preloads)calc.set_register(word.register_name,word.value);
    calc.press_sequence({"В/О","С/П"});
    require(calc.run_until_stable(2000,8).stopped && number(calc.read_register("X"))==4,
        "ROM executes exactly one canonicalizing growth and takes the zero exit");
    auto aliased=f;aliased.items[guard].opcode=(condition&0xf0)+9;
    require(!progress(aliased).witness,"a progress carrier cannot be its own flow selector");
    auto wrong=f;wrong.items[guard].opcode=0x9e;
    require(!progress(wrong).witness,"a sign predicate cannot borrow an equality growth theorem");
    auto reversed=f;
    reversed.items.insert(reversed.items.begin()+static_cast<std::ptrdiff_t>(guard-2U),MachineItem::op(0x14,"reverse comparison"));
    const auto reverse_flow=build_post_layout_control_flow(reversed.items);
    const auto reverse_lift=analyze_post_layout_automatic_entry_lift(reversed.items,reverse_flow,100000);
    require(reverse_lift.has_value(),"reversed comparison entry facts");
    std::vector<std::size_t> reverse_queries;
    for(std::size_t s=0;s<reverse_flow.execution_states.size();++s)
      if(reversed.items[reverse_flow.execution_states[s].item_index].opcode==0x32)reverse_queries.push_back(s);
    require(prove_post_layout_packed_sign_inputs(reversed.items,reverse_flow,*reverse_lift,reverse_queries,&reversed.preloads).signs.empty(),
        "new-minus-old cannot inherit an old-minus-new negative certificate");
    const auto exhausted=progress(f,1);
    require(exhausted.exhausted && !exhausted.witness,"indirect progress exhaustion exports no partial witness");
  }
}

void negative_witnesses() {
  for(int variant=0;variant<8;++variant) {
    auto f=fixture(false);
    if(variant==0) {
      for(auto& i:f.items)if(i.kind==MachineItemKind::Op && i.opcode==0x38)i.opcode=0x39;
    } else if(variant==1) {
      f.preloads.pop_back();
    } else if(variant==2) {
      f.preloads.push_back({.register_name="9",.value="-0"});
    } else if(variant==3) {
      f.preloads.back().value="A-2";
    } else if(variant==4) {
      auto at=std::find_if(f.items.begin(),f.items.end(),[](const auto& i){
        return i.kind==MachineItemKind::Label && i.name=="changed";});
      f.items.insert(at+1,{MachineItem::op(0,"reset"),MachineItem::op(0x49,"reset")});
    } else if(variant==5) {
      auto at=std::find_if(f.items.begin(),f.items.end(),[](const auto& i){
        return i.kind==MachineItemKind::Label && i.name=="changed";});
      auto alias=MachineItem::op(0xb6,"possible alias");
      alias.indirect_memory_targets=std::vector<int>{7,9};
      f.items.insert(at+1,alias);
    } else if(variant==6) {
      auto at=std::find_if(f.items.begin(),f.items.end(),[](const auto& i){
        return i.kind==MachineItemKind::Op && i.opcode==0x5e;});
      f.items.insert(at,MachineItem::label("reused"));
      f.items.back().target=std::string("reused");
    } else {
      f.items[0].raw=true;
    }
    require(!progress(f).witness,"reset, stale guard, alias or unsupported input must reject rank proof: "+
            std::to_string(variant));
  }

  // Both outcomes have the same physical successor. Only the nonzero edge
  // spends the resource; the zero edge may execute arbitrary many updates.
  auto f=fixture(false);
  const auto branch=std::find_if(f.items.begin(),f.items.end(),[](const auto& i){
    return i.kind==MachineItemKind::Op && i.opcode==0x5e;});
  const auto changed=std::find_if(f.items.begin(),f.items.end(),[](const auto& i){
    return i.kind==MachineItemKind::Label && i.name=="changed";});
  f.items.erase(branch+2,changed);
  f.query=f.items.size()-2;
  const auto p=progress(f);
  require(p.witness.has_value(),"coincident branch destinations still have a valid growth edge");
  require(ranges(f.items,{f.query},f.preloads).x_before.empty(),
          "the non-consuming alternative must not inherit the growth edge budget");

  auto inverted=fixture(false);
  auto b=std::find_if(inverted.items.begin(),inverted.items.end(),[](const auto& i){
    return i.kind==MachineItemKind::Op && i.opcode==0x5e;});
  const auto index=static_cast<std::size_t>(b-inverted.items.begin());
  b->opcode=0x57;
  inverted.items[index+1].target=std::string("unchanged");
  std::vector<MachineItem> jump{MachineItem::op(0x51,"inverted growth"),
                               MachineItem::address("changed"),MachineItem::label("unchanged")};
  inverted.items.insert(inverted.items.begin()+static_cast<std::ptrdiff_t>(index+2),jump.begin(),jump.end());
  inverted.query+=jump.size();
  const auto inv=progress(inverted);
  require(inv.witness && inv.witness->edge_kind==PostLayoutExecutionEdgeKind::Fallthrough &&
              ranges(inverted.items,{inverted.query},inverted.preloads).x_before.at(inverted.query)==
                  OrdinaryNumericRange{3,32,true},
          "inverted zero tests must use the fallthrough growth edge");
}
std::vector<std::string> observations(
    const std::vector<MachineItem>& items,const std::vector<PreloadReport>& preloads,
    const char* mask) {
  emulator::MK61 calc;
  require(calc.load_program(bytecode(items)).diagnostics.empty(),"composed rank ROM load");
  constexpr std::array<const char*,15> names{
    "0","1","2","3","4","5","6","7","8","9","a","b","c","d","e"};
  for(std::size_t i=0;i<names.size();++i)calc.set_register(names[i],std::to_string(i+2U));
  for(const auto& p:preloads)calc.set_register(p.register_name,p.value);
  calc.set_register("8",mask);
  calc.press_sequence({"\u0412/\u041e","\u0421/\u041f"});
  require(calc.run_until_stable(15000,8).stopped,"composed rank fixture must stop");
  std::vector<std::string> values{calc.display_text(true)};
  calc.press(".");values.push_back(calc.display_text(true));
  for(const char* name:{"X","Y","Z","T","X1"})values.push_back(calc.read_register(name));
  for(const char* name:names)values.push_back(calc.read_register(name));
  return values;
}
bool mixed(const passes::PassResult& r) {
  return std::any_of(r.optimizations.begin(),r.optimizations.end(),[](const auto& o){
    return o.name=="mixed-epoch-coefficient-state-carrier";});
}
void compiler_composition_and_size() {
  CompileOptions options;options.defer_return_suffix_until_callee_hole=true;
  for(int carrier:{2,6}) {
    auto f=fixture(false,true);
    for(auto& i:f.items) {
      if(i.kind==MachineItemKind::Op && i.opcode==0x42)i.opcode=0x40+carrier;
      else if(i.kind==MachineItemKind::Op && i.opcode==0x62)i.opcode=0x60+carrier;
    }
    const auto cs=passes::finite_mode_representation_candidates(raise_machine_to_ir(f.items),{options},
        {.maximum_candidates=32,.runtime_preloads=&f.preloads});
    const auto found=std::find_if(cs.begin(),cs.end(),mixed);
    require(found!=cs.end(),"rank bounds must enable the independent coefficient-carrier proof");
    const auto after=lower_ir_to_machine(found->ops);
    require(cells(f.items)==50 && cells(after)==43 && found->preloads.empty(),
            "composed finite-resource baseline must shrink 50 to 43 without additional setup");
    require(build_post_layout_control_flow(after).proved,"composed rank final CFG must remain valid");
    for(const char* mask:{"0","8.0000001","8.8888888","-13"})
      require(observations(f.items,f.preloads,mask)==observations(after,f.preloads,mask),
              "rank-enabled recoding must preserve all registers, X1, stack and decimal entry");
    f.preloads.front().value="0";
    const auto unsafe=passes::finite_mode_representation_candidates(raise_machine_to_ir(f.items),{options},
        {.maximum_candidates=32,.runtime_preloads=&f.preloads});
    require(std::none_of(unsafe.begin(),unsafe.end(),mixed),
            "a bounded loop must not imply a positive lower bound it does not prove");
  }
  auto f=fixture(false,true);
  const LayoutSearchArtifact root{.items=f.items,.preloads=f.preloads};
  const auto incomplete=expand_joint_representation_transactions(root,{},false);
  require(std::none_of(incomplete.begin(),incomplete.end(),[](const auto& edge){
    return std::any_of(edge.node.optimizations.begin(),edge.node.optimizations.end(),[](const auto& o){
      return o.name=="mixed-epoch-coefficient-state-carrier";});}),
      "an incomplete preload environment must not borrow a rank certificate");
  const auto edges=expand_joint_representation_transactions(root,{},true);
  require(std::any_of(edges.begin(),edges.end(),[](const auto& edge){
    return cells(edge.node.items)==43 &&
       std::any_of(edge.node.optimizations.begin(),edge.node.optimizations.end(),[](const auto& o){
         return o.name=="mixed-epoch-coefficient-state-carrier";});}),
      "the joint search must combine finite-resource analysis with representation changes");
}
void matched_call_contexts() {
  const auto inline_form=fixture(false,true);
  Fixture called;
  const auto body=std::find_if(inline_form.items.begin(),inline_form.items.end(),[](const auto& i){
    return i.kind==MachineItemKind::Label && i.name=="body";});
  const auto end=std::find_if(inline_form.items.begin()+static_cast<std::ptrdiff_t>(inline_form.query),
      inline_form.items.end(),[](const auto& i){return i.kind==MachineItemKind::Op && i.opcode==0x50;})+1;
  called.items.assign(inline_form.items.begin(),body);
  target(called.items,0x53,"body");
  called.query=called.items.size();
  called.items.insert(called.items.end(),
      inline_form.items.begin()+static_cast<std::ptrdiff_t>(inline_form.query),end);
  called.items.insert(called.items.end(),body,
      inline_form.items.begin()+static_cast<std::ptrdiff_t>(inline_form.query));
  append(called.items,{0x52});
  called.items.insert(called.items.end(),end,inline_form.items.end());
  require(ranges(called.items,{called.query},called.preloads).x_before.at(called.query)==
              OrdinaryNumericRange{3,32,true},
          "a bounded callee must return its range through the matched caller frame");
  CompileOptions options;options.defer_return_suffix_until_callee_hole=true;
  const auto cs=passes::finite_mode_representation_candidates(raise_machine_to_ir(called.items),{options},
      {.maximum_candidates=32,.runtime_preloads=&called.preloads});
  const auto found=std::find_if(cs.begin(),cs.end(),mixed);
  require(found!=cs.end(),"a bounded callee must enable the same carrier representation");
  const auto after=lower_ir_to_machine(found->ops);
  require(cells(called.items)==53 && cells(after)==46,
          "matched-return composition must retain the seven-cell saving");
  require(observations(called.items,called.preloads,"8.0000001")==
              observations(after,called.preloads,"8.0000001"),
          "resource expansion must preserve matched returns and all final machine observations");
}
void setup_expression_progress_and_sign_contracts() {
  // Verify on the real MK-61 ROM that a canonical leading-8 ordinary word
  // satisfies old - (old OR mask) < 0 whenever old != new, while 9.0 does not.
  for (const std::string& seed : {"8.0005", "8.9999999"}) {
    for (unsigned nibble = 0; nibble < 16U; ++nibble) {
      std::array<unsigned, 7> mask{};
      mask[3] = nibble;
      emulator::MK61 calc;
      require(calc.load_program({0x61, 0x62, 0x38, 0x43, 0x11, 0x32, 0x44, 0x50}).diagnostics.empty(),
              "leading-8 OR sign ROM fact must load");
      calc.set_register("1", seed);
      calc.set_register("2", word(mask));
      calc.press_sequence({"\u0412/\u041e", "\u0421/\u041f"});
      require(calc.run_until_stable(2000, 8).stopped, "leading-8 OR sign ROM fact must stop");
      const double sign = number(calc.read_register("4"));
      if (calc.read_register("3") == calc.read_register("1")) {
        require(sign == 0, "unchanged leading-8 OR must yield zero difference");
      } else {
        require(sign == -1, "changed leading-8 OR must yield negative old-minus-new sign");
      }
    }
  }
  {
    emulator::MK61 calc;
    require(calc.load_program({0x61, 0x62, 0x38, 0x43, 0x11, 0x32, 0x44, 0x50}).diagnostics.empty(),
            "9.0 counterexample must load");
    calc.set_register("1", "9");
    calc.set_register("2", "0");
    calc.press_sequence({"\u0412/\u041e", "\u0421/\u041f"});
    require(calc.run_until_stable(2000, 8).stopped && number(calc.read_register("4")) == 1,
            "9.0 OR 0 yields positive 9 - 8 = +1 and must be rejected as a negative-sign seed");
  }

  Fixture f;
  auto& v = f.items;
  append(v, {0x45});
  v.push_back(MachineItem::label("body"));
  append(v, {0x69, 0x68, 0x38, 0x49, 0x11});
  target(v, 0x5e, "changed");
  append(v, {0x67});
  stop(v);
  v.push_back(MachineItem::label("changed"));
  append(v, {0x32, 0x67, 1, 0x10, 0x47});
  target(v, 0x51, "body");
  f.preloads = {
      {.register_name = "7", .value = "3"},
      {.register_name = "2",
       .value = "stack.X",
       .setup_target_name = std::string("mode"),
       .setup_input_values = {0, 1}},
      {.register_name = "9",
       .value = "8.0005 * mode",
       .setup_target_name = std::string("mask"),
       .setup_expression = true,
       .setup_expression_text = std::string("8.0005 * mode")},
  };
  const auto evaluated = evaluate_exact_finite_setup_preload_values(f.preloads);
  require(evaluated.contains(9) && evaluated.at(9) == std::vector<std::string>{"0", "8.0005"},
          "exact setup preload evaluator must resolve finite checked setup expressions");
  auto grouped = f.preloads;
  grouped.push_back({.register_name="3", .value="stack.X", .setup_target_name="copy",
                     .setup_input_values={0,1}});
  auto cases = finite_setup_proof_environments(grouped);
  require(cases.size() == 2 && cases[0][1].value == cases[0][3].value &&
              cases[1][1].value == cases[1][3].value &&
              cases[0][2].value == "0" && cases[1][2].value == "8.0005",
          "each proof row fixes all aliases and derived words from one actual startup slot");
  grouped.back().value = "stack.Y";
  cases = finite_setup_proof_environments(grouped);
  require(cases.size() == 4 && std::any_of(cases.begin(), cases.end(), [](const auto& row) {
            return row[1].value != row[3].value;
          }), "independent startup slots require their Cartesian product");
  grouped.back().value = "stack.X";
  grouped.back().setup_input_values = {0,2};
  require(finite_setup_proof_environments(grouped).empty(),
          "contradictory declarations must not produce a narrowed proof");
  const auto p = progress(f);
  require(p.witness && p.witness->register_index == 9 && p.witness->maximum_traversals == 29,
          "finite ordinary-decimal setup expression must admit monotone OR progress proof");
  const auto flow = build_post_layout_control_flow(v);
  const auto lift = analyze_post_layout_automatic_entry_lift(v, flow, 100000);
  require(lift.has_value(), "setup expression progress fixture lift");
  std::vector<std::size_t> sign_queries;
  for (std::size_t s = 0; s < flow.execution_states.size(); ++s)
    if (v[flow.execution_states[s].item_index].opcode == 0x32) sign_queries.push_back(s);
  const auto sign = prove_post_layout_packed_sign_inputs(v, flow, *lift, sign_queries, &f.preloads);
  require(!sign_queries.empty() && sign.signs.size() == sign_queries.size() &&
              std::all_of(sign.signs.begin(), sign.signs.end(),
                          [](const auto& row) { return row.second == -1; }),
          "finite {0, 8.0005} setup expression must certify negative old-minus-new sign");

  auto unsafe_seed = f;
  unsafe_seed.preloads.back().value = "9 * mode";
  unsafe_seed.preloads.back().setup_expression_text = std::string("9 * mode");
  require(progress(unsafe_seed).witness.has_value(),
          "finite ordinary {0, 9} still obeys the 29-step OR progress bound");
  require(prove_post_layout_packed_sign_inputs(v, flow, *lift, sign_queries, &unsafe_seed.preloads)
              .signs.empty(),
          "finite {0, 9} setup expression must NOT certify negative old-minus-new sign");

  auto unproved = f;
  unproved.preloads.back().value = "8.0005 * unknown_var";
  unproved.preloads.back().setup_expression_text = std::string("8.0005 * unknown_var");
  require(!evaluate_exact_finite_setup_preload_values(unproved.preloads).contains(9) &&
              !progress(unproved).witness.has_value() &&
              prove_post_layout_packed_sign_inputs(v, flow, *lift, sign_queries, &unproved.preloads)
                  .signs.empty(),
          "unchecked setup expressions must fail closed for both progress and sign proofs");
}
void expansion_limit_preserves_direct_facts() {
  auto f = fixture(false);
  f.preloads.push_back({.register_name = "6", .value = "23"});
  f.items.insert(f.items.begin() + static_cast<std::ptrdiff_t>(f.query),
                 MachineItem::op(0x66, "recall untouched register"));
  const auto body = std::find_if(f.items.begin(), f.items.end(), [](const auto& item) {
    return item.kind == MachineItemKind::Label && item.name == "body";
  });
  require(body != f.items.end(), "loop entry");
  f.items.insert(std::next(body), 740, MachineItem::op(0x54, "nop"));
  const auto query = f.query + 741U;
  const auto flow = build_post_layout_control_flow(f.items);
  const auto lift = analyze_post_layout_automatic_entry_lift(f.items, flow);
  require(flow.proved && lift.has_value(), "large loop has a complete ordinary CFG");
  const auto witness = prove_post_layout_monotone_progress(f.items, flow, *lift, f.preloads, 200000);
  require(witness.witness && !expand_post_layout_progress(f.items, flow, *lift, *witness.witness, 20000),
          "the optional product really exceeds its state cap");
  const auto bounds = prove_post_layout_bounded_stack_numeric_values(
      f.items, flow, *lift, {query}, f.preloads, 200000);
  require(!bounds.exhausted && bounds.x_before.contains(query) &&
              bounds.x_before.at(query) == OrdinaryNumericRange{23, 23, true} &&
              bounds.work > witness.work, "a failed optional unroll must retain the direct proof");
}
}
int main() {
  try {
    shared_progress_numeric_proofs();
    relocated_progress_numeric_proofs();
    dense_progress_numeric_equivalence();
    expansion_limit_preserves_direct_facts();
    native_rank_facts();
    bounded_ranges_and_input();
    indirect_progress_contracts();
    negative_witnesses();
    compiler_composition_and_size();
    matched_call_contexts();
    setup_expression_progress_and_sign_contracts();
    std::cout<<"finite-resource range compiler and ROM contracts passed\n";
    return 0;
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
