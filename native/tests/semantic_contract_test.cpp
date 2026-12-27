#include "mkpro/core/instruction_effects.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/passes/verify_rewrite.hpp"
#include "mkpro/core/passes/vp_splice.hpp"
#include "mkpro/core/rule_cfg.hpp"
#include "mkpro/core/source_effects.hpp"

#include "ir_pass_test_support.hpp"
#include "test_support.hpp"

namespace mkpro::tests {

void semantic_contract() {
  using namespace core;
  using namespace core::passes;
  using namespace irbuild;
  auto ast = parse_program(R"(program Footprint {
  state {
    a: packed[1..2] = [3,4]
    i: counter 1..2
    x: packed
  }
  i = read()
  a[i] += x + x
  halt(a[i])
})");
  auto& program = *ast.v2;
  const auto access = statement_access(program.body.at(1), &program);
  require(access.read_count("i") == 1 && access.read_count("x") == 2,
          "one selector evaluation, two scalar reads");
  require(access.writes.empty() && access.may_write.size() == 2,
          "dynamic store cannot kill both members");
  const auto cfg = build_rule_cfg(program);
  const auto live = compute_rule_cfg_liveness(cfg);
  require(live.live_in[static_cast<std::size_t>(cfg.entry_node)].contains("x") &&
              !live.live_in[static_cast<std::size_t>(cfg.entry_node)].contains("i"),
          "input defines i and retains the incoming x");
  for (const auto& member : access.may_write)
    require(live.live_in[static_cast<std::size_t>(cfg.entry_node)].contains(member),
            "old values survive an indirect update");
  const auto raw = statement_access(V2Statement{.kind = "v2_raw",
                                                .inputs = {{.slot = "X", .expr = "i + x"}},
                                                .outputs = {{.target = "y"}},
                                                .clobbers = {"z"}});
  require(raw.barrier && raw.read_count("x") == 1 && raw.read_count("i") == 1 &&
              raw.writes == std::vector<std::string>{"y"},
          "raw input and output directions");
  const auto e = parse_expression("f(g(i), a[read()], random())");
  const auto effects = expression_effects(e);
  require(effects.draw && effects.keyboard && effects.indirect && !effects.reorderable(),
          "nested input and random effects");
  require(expression_access(e).calls == std::vector<std::string>{"g", "read", "random", "f"},
          "left-to-right call order");
  require(expression_effects(parse_expression("abs(x + 1)")).reorderable(),
          "arithmetic has no external effects");
  require(!expression_effects(parse_expression("tick(x)")).repeatable(),
          "unresolved function is not a pure primitive");
  const std::string x = "x";
  AccessQuery query{x, &program};
  const V2Statement read_x{.kind = "v2_raw", .inputs = {{.slot = "X", .expr = "x"}}};
  const V2Statement write_x{.kind = "v2_assign", .target = x, .expr = "2"};
  V2Statement branch{.kind = "v2_if"};
  branch.then_body.push_back(write_x);
  require(query.first(read_x) == FirstAccess::Read &&
              query.first(branch) == FirstAccess::MayWrite &&
              query.first({branch, read_x}) == FirstAccess::Read,
          "fallthrough reads old X");
  branch.else_body.push_back(write_x);
  require(query.first({branch, read_x}) == FirstAccess::Write,
          "both arms overwrite before a later raw input");
  branch.else_body = {read_x};
  require(query.first(branch) == FirstAccess::Read, "a read in either branch is live");

  auto end = halt();
  end.meta.stop_disposition = StopDisposition::Terminal;
  {
    const auto options = noop_options();
    const PassContext context{.options = options};
    auto can_drop_sign = [&](const IrOp& last) {
      const auto result =
          vp_splice_pass().run({plain(5, "5"), plain(0x0c, "ВП"), plain(3, "3"), plain(0x20, "Fπ"),
                                plain(0x0b, "/-/"), plain(4, "4"), last},
                               context);
      return result.applied != 0;
    };
    auto xy = end;
    xy.meta.roles.emplace_back(kTypedDisplayObservationRole);
    auto pause = end;
    pause.meta.stop_disposition = StopDisposition::Resumable;
    require(can_drop_sign(end) && !can_drop_sign(halt()) && !can_drop_sign(pause) &&
                !can_drop_sign(xy),
            "a lifted sign is live in a preview or a continuation");
  }
  end.meta.roles.push_back(kTypedDisplayObservationRole);
  auto prompt = pause();
  prompt.meta.stop_disposition = StopDisposition::Resumable;
  const auto draw = plain(0x3b, "draw");
  require(cuts_fallthrough(end) && !cuts_fallthrough(plain(0x29, "trap")) &&
              !cuts_fallthrough(prompt) && !cuts_fallthrough(halt()),
          "only proved terminals cut flow");
  auto manual = end;
  manual.meta.manual_interaction = ManualInteractionAnchor{};
  require(!cuts_fallthrough(manual), "terminal metadata cannot supersede a manual protocol");
  StackValueEqualityState state{.stack_equal = {true, true, false, false}, .x2_equal = true};
  require(transfer_ir_stack(state, prompt) == StackValueEqualityTransfer::Rejected &&
              transfer_ir_stack(state, end) == StackValueEqualityTransfer::Converged,
          "a resumed prompt can observe hidden differences");
  require(instruction_effects(draw).draw &&
              transfer_ir_stack(state, draw) == StackValueEqualityTransfer::Rejected,
          "draw needs a separate proof");
  const auto verify = [](std::vector<IrOp> a, std::vector<IrOp> b) { return verify_rewrite(a, b); };
  require(verify({prompt, end}, {end}) == RewriteViolation::Observation, "missing pause");
  require(verify({draw, prompt, end}, {prompt, draw, end}) == RewriteViolation::Observation,
          "draw cannot cross input");
  require(verify({prompt, end}, {prompt, prompt, end}) == RewriteViolation::Observation,
          "duplicate prompt");
  require(verify({manual}, {end}) == RewriteViolation::ProtectedOperation, "manual anchor");
  auto anchored = store("2");
  anchored.meta.manual_interaction =
      ManualInteractionAnchor{2, 0, ManualInteractionAnchorKind::ContinuousResume};
  const auto next = recall("3");
  auto moved = next;
  moved.meta.manual_interaction = anchored.meta.manual_interaction;
  require(verify({anchored, next, end}, {moved, end}) == RewriteViolation::None,
          "resume follows a deleted store");
  require(verify({anchored, plain(0x10, "+"), next, end}, {moved, end}) ==
              RewriteViolation::ProtectedOperation,
          "resume cannot skip arithmetic");
  auto opaque = plain(0x14, "swap");
  opaque.meta.raw = true;
  require(verify({opaque, end}, {end}) == RewriteViolation::ProtectedOperation, "raw code");
  require(verify({opaque, prompt, end}, {prompt, opaque, end}) == RewriteViolation::Observation,
          "raw command cannot move across a prompt");
  require(verify({end}, {jump("gone")}) == RewriteViolation::DanglingTarget, "dangling label");
  require(verify({end}, {label("x"), label("x"), end}) == RewriteViolation::DuplicateLabel,
          "ambiguous entry");
  require(verify({cjump("b"), prompt, end, label("b"), prompt, end}, {prompt, end}) ==
              RewriteViolation::None,
          "sharing a suffix keeps both traces");
  require(verify({label("a"), draw, prompt, jump("a")}, {label("b"), draw, prompt, jump("b")}) ==
              RewriteViolation::None,
          "cyclic equivalence");
  require(verify({label("a"), draw, prompt, jump("a")}, {label("a"), draw, prompt, end}) ==
              RewriteViolation::Observation,
          "losing the next iteration");
  require(verify({label("a"), prompt, call("b"), ret(), label("b"), draw, call("a"), ret()},
                 {label("a"), prompt, draw, jump("a")}) == RewriteViolation::None,
          "mutually recursive non-returning tails");
}
} // namespace mkpro::tests
