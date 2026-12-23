#include "mkpro/core/passes/dead_store_elimination.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::tests {

namespace {

IrOp label(std::string name) {
  IrOp op;
  op.kind = IrKind::Label;
  op.name = std::move(name);
  return op;
}

IrOp store(std::string register_name) {
  IrOp op;
  op.kind = IrKind::Store;
  op.register_name = std::move(register_name);
  op.opcode = 0x40;
  op.meta.mnemonic = "X->П";
  return op;
}

IrOp entered_store(std::string register_name, ManualInteractionAnchorKind kind) {
  IrOp op = store(std::move(register_name));
  op.meta.manual_interaction = ManualInteractionAnchor{
      .protocol_id = 7,
      .phase = 1,
      .kind = kind,
  };
  return op;
}

IrOp recall(std::string register_name) {
  IrOp op;
  op.kind = IrKind::Recall;
  op.register_name = std::move(register_name);
  op.opcode = 0x60;
  op.meta.mnemonic = "П->X";
  return op;
}

IrOp plain(int opcode, std::string mnemonic) {
  IrOp op;
  op.kind = IrKind::Plain;
  op.opcode = opcode;
  op.meta.mnemonic = std::move(mnemonic);
  return op;
}

IrOp call_to(std::string target) {
  IrOp op;
  op.kind = IrKind::Call;
  op.opcode = 0x53;
  op.target = std::move(target);
  op.meta.mnemonic = "ПП";
  return op;
}

IrOp numeric_call(int target) {
  IrOp op;
  op.kind = IrKind::Call;
  op.opcode = 0x53;
  op.target = target;
  op.meta.mnemonic = "ПП";
  return op;
}

IrOp known_target_indirect_jump(std::string selector, int target) {
  IrOp op;
  op.kind = IrKind::IndirectJump;
  op.register_name = std::move(selector);
  op.opcode = 0x80;
  op.meta.mnemonic = "К БП";
  op.meta.comment = "indirect-target=" + std::to_string(target);
  return op;
}

IrOp unknown_target_indirect_jump(std::string selector) {
  IrOp op;
  op.kind = IrKind::IndirectJump;
  op.register_name = std::move(selector);
  op.opcode = 0x80;
  op.meta.mnemonic = "К БП";
  return op;
}

IrOp known_target_indirect_call(std::string selector, int target) {
  IrOp op;
  op.kind = IrKind::IndirectCall;
  op.register_name = std::move(selector);
  op.opcode = 0xa0;
  op.meta.mnemonic = "К ПП";
  op.meta.comment = "indirect-target=" + std::to_string(target);
  return op;
}

IrOp known_target_indirect_store(std::string selector, std::string target) {
  IrOp op;
  op.kind = IrKind::IndirectStore;
  op.register_name = std::move(selector);
  op.opcode = 0xb0;
  op.meta.mnemonic = "К X->П";
  op.meta.comment = "indirect-memory-target=" + target;
  return op;
}

IrOp halt() {
  IrOp op;
  op.kind = IrKind::Stop;
  op.opcode = 0x50;
  op.semantic = "halt";
  op.meta.mnemonic = "С/П";
  return op;
}

IrOp ret() {
  IrOp op;
  op.kind = IrKind::Return;
  op.opcode = 0x52;
  op.meta.mnemonic = "В/О";
  return op;
}

core::passes::PassResult run_dead_store_elimination(const std::vector<IrOp>& ops) {
  const CompileOptions options;
  return core::passes::dead_store_elimination(ops, core::passes::PassContext{.options = options});
}

core::passes::PassResult run_exact_stack_dead_store_elimination(const std::vector<IrOp>& ops) {
  CompileOptions options;
  options.exact_stack_dead_store_elimination = true;
  return core::passes::early_exact_stack_dead_store_elimination(
      ops, core::passes::PassContext{.options = options});
}

int store_count(const std::vector<IrOp>& ops) {
  return static_cast<int>(std::count_if(ops.begin(), ops.end(), [](const IrOp& op) {
    return op.kind == IrKind::Store || op.kind == IrKind::IndirectStore;
  }));
}

} // namespace

void dead_store_elimination_matches_typescript_contract() {
  {
    const auto result = run_dead_store_elimination(
        {plain(1, "1"), store("1"), label("middle"), store("2"), plain(1, "1"), halt()});
    require(result.applied == 1 && store_count(result.ops) == 1,
            "deleting adjacent stores must not concatenate two literals");
    IrOp branch;
    branch.kind = IrKind::CondJump;
    branch.opcode = 0x5e;
    branch.target = std::string{"join"};
    std::vector<IrOp> digits{branch, plain(0, "0"), store("1"), label("join"), store("2"),
                             plain(4, "4"), halt()};
    require(store_count(run_dead_store_elimination(digits).ops) == 0,
            "a leading zero can share digit entry if the extra lift is dead");
    digits.insert(digits.end() - 1, plain(0x10, "+"));
    require(store_count(run_dead_store_elimination(digits).ops) == 1,
            "the separator is required when the old Y value is observed");
  }
  const auto logical = [](std::vector<IrOp> ops) {
    for (IrOp& op : ops)
      op.meta.logical_register_analysis = true;
    return ops;
  };
  {
    const auto result = run_dead_store_elimination(
        logical({store("unused-value"), recall("persistent-value"), halt()}));
    require(result.applied == 1 && result.ops.front().kind == IrKind::Recall,
            "logical stores must be tested by identity, not their provisional opcode register");
    const auto live = run_dead_store_elimination(
        logical({store("persistent-value"), recall("persistent-value"), halt()}));
    require(live.applied == 0, "logical cleanup must preserve an observed stored value");
  }
  {
    IrOp input = halt();
    input.semantic = "input";
    const auto result = run_dead_store_elimination(
        logical({input, store("unused-value"), plain(5, "5"), halt()}));
    require(result.applied == 0,
            "dead logical storage may still be needed to close interactive number entry");
    const auto vp = run_dead_store_elimination(
        logical({store("unused-value"), plain(0x0c, "VP"), halt()}));
    require(vp.applied == 0, "logical cleanup must retain a VP restoration-context store");
  }
  {
    const auto single_step = run_dead_store_elimination(logical({
        entered_store("unused-value", ManualInteractionAnchorKind::SingleStepCommand), halt()}));
    require(single_step.applied == 0, "logical cleanup must retain an external PP command");
    const auto resume = run_dead_store_elimination(logical({
        entered_store("unused-value", ManualInteractionAnchorKind::ContinuousResume),
        recall("persistent-value"), halt()}));
    require(resume.applied == 1 && resume.ops.front().meta.manual_interaction.has_value(),
            "logical cleanup must transfer, not discard, a continuous-resume anchor");
  }
  {
    for (const std::string selector : {"b", "opaque-selector"}) {
      auto indirect = known_target_indirect_store(selector, "2");
      indirect.meta.logical_indirect_memory_targets = std::vector<std::string>{"payload"};
      const auto result = run_dead_store_elimination(logical({indirect, halt()}));
      require(result.applied == 0,
              "a logical selector name must never authorize dropping a physical indirect write");
    }
    IrOp indirect;
    indirect.kind = IrKind::IndirectRecall;
    indirect.register_name = "opaque-selector";
    indirect.opcode = 0xd7;
    const auto unknown = run_dead_store_elimination(
        logical({store("payload"), indirect, halt()}));
    require(unknown.applied == 0, "unknown indirect reads must observe the logical namespace");
    indirect.meta.logical_indirect_memory_targets = std::vector<std::string>{"other-payload"};
    const auto disjoint = run_dead_store_elimination(
        logical({store("payload"), indirect, halt()}));
    require(disjoint.applied == 1, "typed logical targets may prove an unrelated store dead");
  }
  {
    const core::passes::PassResult result = run_dead_store_elimination(
        {store("1"), plain(0x0d, "Cx"), store("1"), recall("1"), halt()});
    require(result.applied == 1, "dead-store-elimination did not remove overwritten store");
    require(store_count(result.ops) == 1,
            "dead-store-elimination left wrong store count after overwrite");
  }

  {
    IrOp raw = plain(0x0d, "raw");
    raw.meta.raw = true;
    const std::vector<IrOp> program = {store("1"), raw, store("1"), recall("1"), halt()};
    const core::passes::PassResult result = run_dead_store_elimination(program);
    require(result.applied == 1 && store_count(result.ops) == 1,
            "known raw opcode was incorrectly treated as an all-register memory barrier");
  }

  {
    IrOp raw_recall = recall("0");
    raw_recall.opcode = 0x6f;
    raw_recall.meta.raw = true;
    const std::vector<IrOp> program = {store("0"), raw_recall, store("0"), halt()};
    const core::passes::PassResult result = run_dead_store_elimination(program);
    require(result.applied == 1 && result.ops.front().kind == IrKind::Store,
            "raw R0 recall alias did not preserve the reaching R0 store");
  }

  {
    const core::passes::PassResult result =
        run_dead_store_elimination({known_target_indirect_store("8", "2"), halt()});
    require(result.applied == 1,
            "dead-store-elimination did not remove stable indirect dead store");
    require(result.ops.size() == 1 && result.ops.at(0).kind == IrKind::Stop,
            "dead-store-elimination stable indirect result mismatch");
  }

  {
    const std::vector<IrOp> program = {known_target_indirect_store("4", "2"), halt()};
    const core::passes::PassResult result = run_dead_store_elimination(program);
    require(result.applied == 0, "dead-store-elimination removed mutating indirect dead store");
    require(result.ops.size() == program.size(),
            "dead-store-elimination changed mutating indirect program");
  }

  {
    const core::passes::PassResult result =
        run_dead_store_elimination({store("1"), plain(0x0d, "Cx"), recall("1"), halt()});
    require(result.applied == 0, "dead-store-elimination removed store read later");
  }

  {
    const core::passes::PassResult result =
        run_dead_store_elimination({store("1"), halt(), recall("1"), halt()});
    require(result.applied == 0, "dead-store-elimination ignored halt/resume liveness edge");
  }

  {
    const core::passes::PassResult result = run_dead_store_elimination(
        {store("8"), numeric_call(4), store("8"), halt(), recall("8"), ret()});
    require(result.ops.at(0).kind == IrKind::Store,
            "dead-store-elimination missed numeric call callee read");
  }

  {
    const std::vector<IrOp> program = {store("1"),  known_target_indirect_jump("8", 3),
                                       halt(),      label("target"),
                                       recall("1"), halt()};
    const core::passes::PassResult result = run_dead_store_elimination(program);
    require(result.applied == 0, "dead-store-elimination missed proved indirect jump read");
  }

  {
    const std::vector<IrOp> program = {store("1"),  unknown_target_indirect_jump("8"),
                                       halt(),      label("target"),
                                       recall("1"), halt()};
    const core::passes::PassResult result = run_dead_store_elimination(program);
    require(result.applied == 0,
            "dead-store-elimination removed store before unknown indirect jump");
  }

  {
    const std::vector<IrOp> program = {store("1"),  known_target_indirect_call("8", 3),
                                       halt(),      label("callee"),
                                       recall("1"), ret()};
    const core::passes::PassResult result = run_dead_store_elimination(program);
    require(result.applied == 0, "dead-store-elimination missed proved indirect call read");
  }

  {
    const core::passes::PassResult result = run_dead_store_elimination(
        {label("main"), call_to("bump"), recall("1"), halt(), label("bump"), store("1"), ret()});
    require(result.applied == 0,
            "dead-store-elimination removed subroutine store read after return");
  }

  {
    const std::vector<IrOp> program = {
        entered_store("1", ManualInteractionAnchorKind::ContinuousResume),
        call_to("pure"),
        store("1"),
        halt(),
        call_to("pure"),
        recall("1"),
        halt(),
        label("pure"),
        plain(0x00, "0"),
        ret(),
    };
    const core::passes::PassResult ordinary =
        run_dead_store_elimination(program);
    const core::passes::PassResult exact =
        run_exact_stack_dead_store_elimination(program);
    require(exact.applied == 0,
            "the early exact-stack phase must leave stores already proved dead by ordinary "
            "matched-call liveness to the ordinary phase");
    const core::passes::PassResult ordinary_after_exact =
        run_dead_store_elimination(exact.ops);
    CompileOptions options;
    const core::passes::PassResult finalized =
        core::passes::finalization_dead_store_elimination(
            program, core::passes::PassContext{.options = options});
    for (const core::passes::PassResult* result : {&ordinary, &ordinary_after_exact, &finalized}) {
      require(result->applied == 1 && result->ops.front().kind == IrKind::Call &&
                  result->ops.front().meta.manual_interaction.has_value() &&
                  result->ops.front().meta.manual_interaction->kind ==
                      ManualInteractionAnchorKind::ContinuousResume,
              "matched call continuations must ignore another caller and transfer "
              "the continuous-resume anchor in ordinary, composed and finalization DSE");
    }
  }

  {
    const std::vector<IrOp> program = {plain(0x20, "F pi"), plain(0x35, "К {x}"), store("1"),
                                       plain(0x0c, "ВП"), halt()};
    const core::passes::PassResult result = run_dead_store_elimination(program);
    require(result.applied == 0,
            "dead-store-elimination removed store that provides VP restore context");
  }

  {
    const core::passes::PassResult result = run_dead_store_elimination(
        {entered_store("1", ManualInteractionAnchorKind::ContinuousResume), recall("2"), halt()});
    require(result.applied == 1 && result.ops.front().kind == IrKind::Recall &&
                result.ops.front().meta.manual_interaction.has_value() &&
                result.ops.front().meta.manual_interaction->kind ==
                    ManualInteractionAnchorKind::ContinuousResume,
            "dead continuous-resume store should transfer its entry anchor forward");
  }

  {
    const core::passes::PassResult result = run_dead_store_elimination(
        {entered_store("1", ManualInteractionAnchorKind::SingleStepCommand), halt()});
    require(result.applied == 0 && result.ops.front().kind == IrKind::Store,
            "PP single-step store is an externally executed command and must remain");
  }

  {
    const core::passes::PassResult result = run_dead_store_elimination(
        {entered_store("1", ManualInteractionAnchorKind::ContinuousResume)});
    require(result.applied == 0 && result.ops.front().kind == IrKind::Store,
            "continuous-resume anchor must not wrap at the pre-layout IR boundary");
  }

  {
    IrOp address;
    address.kind = IrKind::OrphanAddress;
    address.target = 42;
    const core::passes::PassResult result = run_dead_store_elimination(
        {entered_store("1", ManualInteractionAnchorKind::ContinuousResume), address, halt()});
    require(result.applied == 0 && result.ops.front().kind == IrKind::Store,
            "continuous-resume anchor must not move onto or across an address operand");
  }

  // A physical indirect target is not relocatable by the early pass. Removing
  // address 4 would move the helper from 13 to 12 while leaving the selector's
  // `indirect-target=13` proof stale. Finalization may still remove it because
  // its caller performs selector retargeting and a final-CFG proof.
  {
    const std::vector<IrOp> program = {
        recall("2"),                            // addr 0
        recall("1"),                            // addr 1
        halt(),                                 // addr 2
        store("1"),                             // addr 3
        store("2"),                             // addr 4: dead raw store
        known_target_indirect_call("b", 13),    // addr 5
        store("2"),                             // addr 6
        recall("1"),                            // addr 7
        known_target_indirect_call("b", 13),    // addr 8
        store("1"),                             // addr 9
        recall("2"),                            // addr 10
        recall("1"),                            // addr 11
        halt(),                                 // addr 12
        label("grid_norm"),
        plain(0x34, "К [x]"),                   // addr 13
        plain(0x04, "4"),                       // addr 14
        plain(0x13, "÷"),                       // addr 15
        ret(),                                  // addr 16
    };
    const core::passes::PassResult ordinary = run_dead_store_elimination(program);
    require(ordinary.applied == 0,
            "ordinary DSE must preserve geometry until materialized targets can be retargeted");
    const core::passes::PassResult exact = run_exact_stack_dead_store_elimination(program);
    CompileOptions options;
    const core::passes::PassResult finalized =
        core::passes::finalization_dead_store_elimination(
            program, core::passes::PassContext{.options = options});
    require(exact.applied == 0 && exact.ops.size() == program.size(),
            "early exact-stack DSE must not invalidate a materialized indirect target");
    require(finalized.applied == 1 && store_count(finalized.ops) == store_count(program) - 1,
            "finalization DSE should prove the raw store dead across the resolved "
            "indirect call to a register-free helper");

    auto symbolic = program;
    for (IrOp& operation : symbolic) {
      if (operation.kind != IrKind::IndirectCall) continue;
      operation = call_to("grid_norm");
    }
    const auto relocatable = run_dead_store_elimination(symbolic);
    require(relocatable.applied == 1 && store_count(relocatable.ops) == store_count(program) - 1,
            "the same dead value must be removed while helper identities are still symbolic");
  }

  {
    const std::vector<IrOp> program = {
        store("2"),
        numeric_call(5),
        store("2"),
        halt(),
        halt(),
        ret(),
    };
    const core::passes::PassResult exact =
        run_exact_stack_dead_store_elimination(program);
    require(exact.applied == 0 && exact.ops.size() == program.size(),
            "early exact-stack DSE must fail closed on numeric direct targets");
    const auto ordinary = run_dead_store_elimination(program);
    require(ordinary.applied == 0 && ordinary.ops.size() == program.size(),
            "ordinary DSE must not shift a numeric direct target either");
  }

  // The same shape with a helper that reads the stored register on one branch
  // must fail closed: the exact walk reaches the read before the overwrite.
  {
    const std::vector<IrOp> program = {
        store("2"),                             // addr 0: NOT dead
        known_target_indirect_call("b", 5),     // addr 1
        store("2"),                             // addr 2
        recall("2"),                            // addr 3
        halt(),                                 // addr 4
        label("reader"),
        recall("2"),                            // addr 5
        ret(),                                  // addr 6
    };
    const core::passes::PassResult exact = run_exact_stack_dead_store_elimination(program);
    require(exact.applied == 0,
            "the exact proof must keep a store the callee reads before the overwrite");
  }
}

} // namespace mkpro::tests
