#include "mkpro/core/passes/hardware_domains.hpp"
#include "mkpro/core/parser.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <exception>
#include <iterator>
#include <string_view>

namespace mkpro::core::passes {
namespace {

using Statements = std::vector<V2Statement>;

bool mentions(std::string_view text, std::string_view name) {
  // Over-approximating a mention in an expression only forfeits a candidate.
  return text.find(name) != std::string_view::npos;
}

// The physical FL counter is one, not zero, on exit. Prove privacy of
// the whole lifetime, including subsequent invocations, displays, actual
// parameters and raw/indirect accesses. No inference from argument names.
bool private_counter(const Statements& block, const V2Statement& seed,
                     const V2Statement& loop, const V2Statement& step,
                     std::string_view name) {
  for (const auto& stmt : block) {
    if (&stmt == &seed || &stmt == &step) continue;
    if (stmt.kind == "v2_raw" || !stmt.inputs.empty() || !stmt.outputs.empty() ||
        !stmt.lines.empty() || !stmt.cases.empty() || stmt.otherwise ||
        (stmt.expr && mentions(*stmt.expr, name)) ||
        (stmt.target && mentions(*stmt.target, name))) return false;
    for (const auto& arg : stmt.args)
      if (mentions(arg, name)) return false;
    if (stmt.predicate && &stmt != &loop) {
      const auto& p = *stmt.predicate;
      if (mentions(p.left, name) || mentions(p.right, name) ||
          mentions(p.collection, name) || mentions(p.item, name)) return false;
    }
    if (stmt.items) {
      for (const auto& item : *stmt.items)
        if (item.expr || mentions(item.name, name) || mentions(item.text, name))
          return false;
    }
    if (!private_counter(stmt.body, seed, loop, step, name) ||
        !private_counter(stmt.then_body, seed, loop, step, name) ||
        !private_counter(stmt.else_body, seed, loop, step, name)) return false;
  }
  return true;
}

// The moved update must be executed once per iteration. A nested loop
// is a separate control region, but a call could re-enter this region.
bool straight_iteration(const Statements& block) {
  for (const auto& stmt : block) {
    if (stmt.kind != "v2_assign" && stmt.kind != "v2_update" &&
        stmt.kind != "v2_if" && stmt.kind != "v2_while")
      return false;
    if (!straight_iteration(stmt.body) || !straight_iteration(stmt.then_body) ||
        !straight_iteration(stmt.else_body)) return false;
  }
  return true;
}

bool unit_decrement(const V2Statement& step, const std::string& name) {
  if (step.target != name || !step.expr) return false;
  if (step.kind == "v2_update") return step.op == "-=" && *step.expr == "1";
  if (step.kind != "v2_assign") return false;
  try {
    const auto expr = parse_expression(*step.expr, step.line);
    return expr.kind == "binary" && expr.op == "-" && expr.left && expr.right &&
        expr.left->kind == "identifier" && expr.left->name == name &&
        expr.right->kind == "number" && expr.right->raw == "1";
  } catch (const std::exception&) {
    return false;
  }
}

bool normalize(const V2Program& program, const V2Statement& seed, V2Statement& loop) {
  if (seed.kind != "v2_assign" || !seed.expr || !seed.target ||
      loop.kind != "v2_while" || loop.negated || !loop.predicate ||
      !loop.then_body.empty() || !loop.else_body.empty() || loop.body.empty())
    return false;
  const auto& name = *seed.target;
  auto& test = *loop.predicate;
  if (test.kind != "v2_compare") return false;
  const bool forward = test.left == name &&
      ((test.right == "0" && (test.op == "!=" || test.op == ">")) ||
       (test.right == "1" && test.op == ">="));
  const bool reverse = test.right == name &&
      ((test.left == "0" && (test.op == "!=" || test.op == "<")) ||
       (test.left == "1" && test.op == "<="));
  if (!forward && !reverse) return false;
  int initial = 0;
  const auto& text = *seed.expr;
  const auto end = text.data() + text.size();
  const auto parsed = std::from_chars(text.data(), end, initial);
  if (parsed.ec != std::errc{} || parsed.ptr != end || initial < 1 || initial > 99999999)
    return false;
  const auto field = std::find_if(program.state.begin(), program.state.end(),
      [&](const auto& state) { return state.name == name; });
  if (field == program.state.end() || field->type != "counter" || field->bank ||
      (field->min && *field->min > 0) || (field->max && initial > *field->max))
    return false;
  const auto step = std::find_if(loop.body.begin(), loop.body.end(), [&](const auto& stmt) {
    return unit_decrement(stmt, name);
  });
  if (step != loop.body.end() && std::next(step) == loop.body.end() &&
      step->kind == "v2_update" && forward && test.op == ">=") return false;
  if (step == loop.body.end() || !straight_iteration(loop.body) ||
      !private_counter(program.body, seed, loop, *step, name)) return false;
  for (const auto& rule : program.rules) {
    if (std::find(rule.params.begin(), rule.params.end(), name) != rule.params.end() ||
        !private_counter(rule.body, seed, loop, *step, name)) return false;
  }

  // At entry c=n>0. Every path executes the one independent decrement,
  // so the reachable tests are n,n-1,...,0. Lowering already knows how
  // to realize the trailing decrement with FL if allocation permits it.
  step->kind = "v2_update";
  step->op = "-=";
  step->expr = "1";
  std::rotate(step, std::next(step), loop.body.end());
  test.left = name;
  test.op = ">=";
  test.right = "1";
  return true;
}

std::size_t visit_block(const V2Program& program, Statements& block) {
  std::size_t changed = 0;
  for (std::size_t i = 0; i < block.size(); ++i) {
    auto& stmt = block[i];
    changed += visit_block(program, stmt.body);
    changed += visit_block(program, stmt.then_body);
    changed += visit_block(program, stmt.else_body);
    if (stmt.kind != "v2_while" || !stmt.predicate) continue;
    // Look past independent assignments, never past a control boundary.
    // private_counter checks every intervening read and clobber as well.
    for (auto j = i; j > 0; --j) {
      const auto& seed = block[j - 1U];
      if (seed.kind != "v2_assign" && seed.kind != "v2_update") break;
      if (normalize(program, seed, stmt)) {
        ++changed;
        break;
      }
    }
  }
  return changed;
}

} // namespace

std::size_t normalize_private_countdowns(V2Program& program) {
  std::size_t changed = visit_block(program, program.body);
  for (auto& rule : program.rules) changed += visit_block(program, rule.body);
  return changed;
}

} // namespace mkpro::core::passes
