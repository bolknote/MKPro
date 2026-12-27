#include "mkpro/core/passes/verify_rewrite.hpp"

#include "mkpro/core/instruction_effects.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string_view>
#include <tuple>

namespace mkpro::core::passes {
namespace {

using Labels = std::map<std::string_view, std::size_t>;

bool direct(IrKind k) {
  return k == IrKind::Jump || k == IrKind::CondJump || k == IrKind::Call || k == IrKind::Loop;
}

bool indirect(IrKind k) {
  return k == IrKind::IndirectCall || k == IrKind::IndirectJump || k == IrKind::IndirectCondJump;
}

enum class Event { Silent, Draw, Prompt, Halt, Error, TerminalError, UnknownStop, Opaque, End };

Event event(const IrOp& op) {
  if (op.kind == IrKind::Plain && op.opcode == 0x3b)
    return Event::Draw;
  const auto effect = interaction(op);
  if (effect.trap)
    return effect.terminal ? Event::TerminalError : Event::Error;
  // Matching the opaque opcodes in isolation is insufficient. Moving
  // one across a stop also changes the external interaction protocol.
  if (op.meta.raw && !op.meta.compiler_scheduled && op.kind != IrKind::Stop && !direct(op.kind) &&
      !indirect(op.kind) && op.kind != IrKind::Return)
    return Event::Opaque;
  if (op.kind != IrKind::Stop)
    return Event::Silent;
  if (effect.terminal_stop())
    return Event::Halt;
  return op.meta.stop_disposition == StopDisposition::Resumable ? Event::Prompt
                                                                : Event::UnknownStop;
}

struct Program {
  const std::vector<IrOp>& ops;
  Labels labels;
  std::vector<const IrOp*> protected_ops;
  std::vector<std::size_t> skeleton;
  std::set<Event> events;
  bool symbolic = true;

  explicit Program(const std::vector<IrOp>& input) : ops(input) {
    for (std::size_t i = 0; i < ops.size(); ++i) {
      const auto& op = ops[i];
      if (op.kind == IrKind::Label)
        labels.emplace(op.name, i);
      // Compiler-owned schedules have an opcode/stack proof and can move a
      // constant recipe into setup. User raw blocks never carry that marker.
      if ((op.meta.raw && !op.meta.compiler_scheduled) || op.meta.manual_interaction)
        protected_ops.push_back(&op);
      const auto e = event(op);
      if (e != Event::Silent)
        events.insert(e);
      if (op.kind == IrKind::Label || direct(op.kind) || indirect(op.kind) ||
          op.kind == IrKind::Return || e != Event::Silent)
        skeleton.push_back(i);
      if (indirect(op.kind) ||
          (direct(op.kind) && !std::holds_alternative<std::string>(op.target)) ||
          op.kind == IrKind::OrphanAddress || e == Event::Error)
        symbolic = false;
    }
  }

  RewriteViolation validate() const {
    std::size_t count = 0;
    const auto resolved = [&](const IrTarget& target) {
      const auto* name = std::get_if<std::string>(&target);
      return !name || labels.contains(*name);
    };
    for (const auto& op : ops) {
      count += op.kind == IrKind::Label;
      if (direct(op.kind) && !resolved(op.target))
        return RewriteViolation::DanglingTarget;
      if (op.meta.indirect_flow_targets &&
          !std::ranges::all_of(*op.meta.indirect_flow_targets, resolved))
        return RewriteViolation::DanglingTarget;
    }
    return count == labels.size() ? RewriteViolation::None : RewriteViolation::DuplicateLabel;
  }

  // Least fixed point over symbolic PCs. A tail-recursive loop without
  // any reachable return cannot observe an arbitrary caller continuation.
  // Pushing a new frame there would incorrectly reject tail-call lowering.
  std::vector<bool> returning() const {
    std::vector<bool> result(ops.size() + 1);
    bool changed = true;
    while (changed) {
      changed = false;
      for (std::size_t pc = ops.size(); pc-- > 0;) {
        const auto& op = ops[pc];
        if (result[pc] || interaction(op).terminal)
          continue;
        bool returns = result[pc + 1];
        if (direct(op.kind)) {
          const bool target = result[labels.at(std::get<std::string>(op.target))];
          if (op.kind == IrKind::Call)
            returns = target && returns;
          else
            returns = target || (op.kind != IrKind::Jump && returns);
        } else if (op.kind == IrKind::Return) {
          returns = true;
        }
        if (returns) {
          result[pc] = true;
          changed = true;
        }
      }
    }
    return result;
  }

  bool returns_immediately(std::size_t pc) const {
    // A chain of unconditional jumps to a return is the identity
    // continuation. Normalize it on BOTH sides of a tail-call rewrite,
    // including mutually recursive procedures. Loops are not returns.
    for (std::size_t n = 0; pc < ops.size() && n < ops.size(); ++n) {
      const auto& op = ops[pc++];
      if (op.meta.raw || op.meta.manual_interaction)
        return false;
      if (op.kind == IrKind::Label)
        continue;
      if (op.kind != IrKind::Jump)
        return op.kind == IrKind::Return;
      pc = labels.at(std::get<std::string>(op.target));
    }
    return false;
  }
};

bool same_skeleton(const Program& a, const Program& b) {
  return std::ranges::equal(a.skeleton, b.skeleton, [&](std::size_t x, std::size_t y) {
    const auto& first = a.ops[x];
    const auto& second = b.ops[y];
    return first.kind == second.kind && first.name == second.name &&
           first.target == second.target && event(first) == event(second);
  });
}

// Compare the possible sequences of observations, not the physical count
// of opcodes. Outlining, sharing a suffix and duplicating a block can all
// legitimately change that count. Both arms of a test are possible here.
using Point = std::pair<std::size_t, std::vector<std::size_t>>;
using States = std::set<Point>;
using Transitions = std::map<Event, States>;

bool advance(const Program& p, const std::vector<bool>& returning, const States& roots,
             Transitions& edges, int& budget) {
  std::vector<Point> pending(roots.begin(), roots.end());
  States visited;
  while (!pending.empty()) {
    if (--budget < 0)
      return false;
    auto point = std::move(pending.back());
    pending.pop_back();
    if (!visited.insert(point).second)
      continue;
    auto& [pc, stack] = point;
    if (pc >= p.ops.size()) {
      edges[Event::End];
      continue;
    }
    const auto& op = p.ops[pc++];
    const auto e = event(op);
    if (e != Event::Silent) {
      auto& next = edges[e];
      if (e != Event::Halt && e != Event::TerminalError)
        next.insert(std::move(point));
      continue;
    }
    if (direct(op.kind)) {
      if (op.kind == IrKind::Loop || op.kind == IrKind::CondJump)
        pending.push_back(point);
      const auto target = p.labels.at(std::get<std::string>(op.target));
      if (!returning[target]) {
        stack.clear();
      } else if (op.kind == IrKind::Call && !p.returns_immediately(pc)) {
        // This is symbolic IR before tail calls have been lowered. The
        // hardware depth constraint applies to the resulting listing.
        if (stack.size() >= p.ops.size())
          return false;
        stack.push_back(pc);
      }
      pc = target;
    } else if (op.kind == IrKind::Return) {
      if (stack.empty()) {
        edges[Event::End];
        continue;
      }
      pc = stack.back();
      stack.pop_back();
    }
    pending.push_back(std::move(point));
  }
  return true;
}

bool same_observations(const Program& a, const Program& b) {
  if (same_skeleton(a, b))
    return true;
  // Physical and indirect entries need the layout pass's own target proof.
  // Still protect the event vocabulary and the exact raw/manual protocol.
  if (!a.symbolic || !b.symbolic)
    return a.events == b.events;
  using Pair = std::pair<States, States>;
  const auto left_returns = a.returning();
  const auto right_returns = b.returning();
  const States start{Point{0, {}}};
  std::vector<Pair> pending{{start, start}};
  std::set<Pair> visited;
  int budget = 8192;
  while (!pending.empty()) {
    auto pair = std::move(pending.back());
    pending.pop_back();
    if (!visited.insert(pair).second)
      continue;
    Transitions left, right;
    if (!advance(a, left_returns, pair.first, left, budget) ||
        !advance(b, right_returns, pair.second, right, budget))
      return false;
    if (left.size() != right.size())
      return false;
    for (const auto& [e, states] : left) {
      const auto other = right.find(e);
      if (other == right.end())
        return false;
      if (!states.empty() || !other->second.empty())
        pending.emplace_back(states, other->second);
    }
  }
  return true;
}

} // namespace

RewriteViolation verify_rewrite(const std::vector<IrOp>& before, const std::vector<IrOp>& after) {
  const Program old(before), next(after);
  if (const auto error = next.validate(); error != RewriteViolation::None)
    return error;
  if (const auto error = old.validate(); error != RewriteViolation::None)
    return error;
  const bool protected_equal =
      std::ranges::equal(old.protected_ops, next.protected_ops, [&](const IrOp* a, const IrOp* b) {
        if (a->meta.manual_interaction != b->meta.manual_interaction)
          return false;
        // A continuous resume labels an entry edge, unlike a single-step
        // command. DSE can carry it over deleted stores to the first
        // surviving instruction, but never over another effect or anchor.
        if (a->meta.manual_interaction &&
            a->meta.manual_interaction->kind == ManualInteractionAnchorKind::ContinuousResume &&
            a->kind == IrKind::Store && !a->meta.raw && !b->meta.raw) {
          IrOp successor = *b;
          successor.meta.manual_interaction.reset();
          for (auto it = a + 1; it != before.data() + before.size(); ++it) {
            if (*it == successor)
              return true;
            if ((it->kind != IrKind::Label && it->kind != IrKind::Store) ||
                it->meta.manual_interaction || it->meta.raw)
              break;
          }
        }
        return a->kind == b->kind && a->opcode == b->opcode &&
               a->register_name == b->register_name && a->target == b->target &&
               a->meta.raw == b->meta.raw && a->meta.stop_disposition == b->meta.stop_disposition;
      });
  if (!protected_equal)
    return RewriteViolation::ProtectedOperation;
  return same_observations(old, next) ? RewriteViolation::None : RewriteViolation::Observation;
}

} // namespace mkpro::core::passes
