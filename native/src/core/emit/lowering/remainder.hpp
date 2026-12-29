#pragma once

#include "mkpro/core/emit/lowering_context.hpp"
#include "mkpro/core/integer_bounds.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/statement_expressions.hpp"
#include "mkpro/core/rule_cfg.hpp"
#include "random.hpp"

#include <cmath>
#include <functional>
#include <optional>
#include <set>
#include <string>

namespace mkpro::core::emit {

inline bool latest_draw(const Expression& value, const LoweringContext& context) {
  if (!context.preceding_draw || !context.preceding_draw->target)
    return false;
  const auto& target = *context.preceding_draw->target;
  if (value.kind == "identifier")
    return target == value.name;
  if (value.kind != "indexed" || !value.index || value.index->kind != "identifier")
    return false;
  const auto store = parse_expression(target, context.preceding_draw->line);
  return store.kind == "indexed" && store.base == value.base && store.field == value.field &&
         store.index && store.index->kind == "identifier" && store.index->name == value.index->name;
}

// Track a draw through exact arithmetic, including commutative operands
// reordered during scheduling. Project the reaching definition only for
// analysis. The emitted expression still evaluates the draw exactly once.
inline const Expression* draw_operand(const Expression& e) {
  if (!e.left || !e.right)
    return nullptr;
  if (e.right->kind == "number" &&
      (e.op == "+" || e.op == "-" || e.op == "*" || e.op == "%"))
    return e.left.get();
  if (e.left->kind == "number" && (e.op == "+" || e.op == "*"))
    return e.right.get();
  return nullptr;
}

inline bool active_draw(const Expression& value, const LoweringContext& context) {
  static const std::set<std::string> draws{"random"};
  if (expression_calls_any(value, draws))
    return true;
  if (context.preceding_draw)
    for (auto* p = &value; p; p = draw_operand(*p))
      if (latest_draw(*p, context))
        return true;
  return false;
}

inline std::optional<IntegerBounds> dividend_bounds(const Expression& value,
                                                    const LoweringContext& context) {
  const auto range = runtime_integer_bounds(value, context);
  if (range || !context.preceding_draw)
    return range;
  const auto& previous = *context.preceding_draw;
  auto projected = value;
  auto* node = &projected;
  while (!latest_draw(*node, context)) {
    const auto* operand = draw_operand(*node);
    if (!operand)
      return std::nullopt;
    auto& child = operand == node->left.get() ? node->left : node->right;
    child = std::make_shared<Expression>(*operand);
    node = child.get();
  }
  *node = parse_expression(*previous.expr, previous.line);
  return runtime_integer_bounds(projected, context);
}

inline std::optional<int> roll_offset(const Expression& roll, const Expression& bound,
                                      const LoweringContext& context) {
  if (bound.kind != "number" || !active_draw(roll, context))
    return std::nullopt;
  const auto d = numeric_index_value(bound);
  const auto range = dividend_bounds(roll, context);
  if (d && *d >= 0 && *d <= 9 && range && range->first >= 0 && range->second <= 99 &&
      range->first < *d && *d < range->second)
    return d;
  return std::nullopt;
}

// A second К {x}, К |x| or К ЗН on the integer roll can disturb the next
// К СЧ, even when no К [x] is present. Use at most sixteen subtractions for
// small rolls. Zero tests must retain this operation through lowering.
inline bool small_roll_remainder(const Expression& value, std::optional<double> divisor,
                                 const LoweringContext& context) {
  if (!divisor || *divisor < 2 || *divisor > 10 || std::trunc(*divisor) != *divisor ||
      !random_operand(context, value))
    return false;
  if (!active_draw(value, context))
    return false;
  const auto range = dividend_bounds(value, context);
  return range && range->first >= 0 && range->second < 16 * static_cast<int>(*divisor);
}

inline void emit_small_roll_remainder(MachineEmitter& emitter, int divisor) {
  const auto loop = emitter.fresh_label("roll_remainder");
  const auto digit = std::to_string(divisor);
  emitter.emit_label(loop, {.hidden = true});
  emitter.emit_number(digit);
  emitter.emit_op(0x11, "-", "reduce roll");
  emitter.emit_jump(0x5c, "F x<0", loop, "repeat while nonnegative");
  emitter.emit_number(digit);
  emitter.emit_op(0x10, "+", "restore remainder");
}

// A terminating decimal is insufficient: 99999999 / 2 loses its last
// digit on the MK-61. For d = 2^p * 5^q, a / d is a decimal shift of
// a * 5^(p-q) or a * 2^(q-p). Prove that product fits the mantissa.
inline bool fractional_remainder_safe(const Expression& dividend, std::optional<double> divisor,
                                      const LoweringContext* context, bool zero_test = false) {
  if (!divisor || !std::isfinite(*divisor) || *divisor == 0 ||
      std::trunc(*divisor) != *divisor)
    return false;
  if (context && zero_test && small_roll_remainder(dividend, divisor, *context))
    return false;
  double n = std::abs(*divisor);
  while (std::fmod(n, 10) == 0)
    n /= 10;
  if (n == 1)
    return true;
  if (!context)
    return false;
  const auto range = runtime_integer_bounds(dividend, *context);
  if (!range)
    return false;
  const auto magnitude = std::max(std::abs(range->first), std::abs(range->second));
  // With at most seven integral digits the quotient error is smaller
  // than 1 / |d|, so a nonzero residue cannot disappear in a zero test.
  if (zero_test && magnitude < 10000000)
    return true;
  return exact_decimal_division(magnitude, n);
}

// The dividend is in X. Evaluate each operand exactly once, including calls.
// Use frac(a / b) * b for exact quotients. Otherwise compute
// a - int(a / b) * b, since frac(7 / 3) * 3 gives 0.9999999 on the MK-61.
template <typename LowerDivisor>
bool emit_remainder(MachineEmitter& emitter, std::optional<double> divisor, bool scale,
                    bool protect_random, LowerDivisor lower_divisor,
                    const std::function<void()>& recall_dividend = {}, bool guard = false) {
  if (scale && std::abs(*divisor) == 1) {
    emit_decimal_part(emitter, true, protect_random, guard, "remainder modulo one");
    return true;
  }
  const bool on_stack = !scale && !recall_dividend;
  if (on_stack) {
    emitter.emit_op(0x0e, "В↑", "preserve dividend");
    emitter.items.back().roles.push_back("preserve-dependent-current-x");
    // A digit immediately after В↑ overwrites X. Request a separator only
    // when the next operand starts with numeric entry.
    emitter.machine_entry_open = true;
  }
  auto start = emitter.items.size();
  if (!lower_divisor())
    return false;
  if (start < emitter.items.size() && emitter.items[start].kind == MachineItemKind::Op &&
      emitter.items[start].opcode == 0x0e) {
    if (on_stack)
      emitter.items[start].roles.push_back("preserve-dependent-current-x");
    ++start;
  }
  // The divisor may start by loading the same variable, e.g. a % (a - 1).
  // This read puts a third live value on the stack.
  if (on_stack && start < emitter.items.size() && emitter.items[start].kind == MachineItemKind::Op &&
      emitter.items[start].opcode >= 0x60 && emitter.items[start].opcode <= 0x6e)
    emitter.items[start].roles.push_back("preserve-dependent-current-x");
  // Re-enter a single digit or recall a register in one cell. A longer
  // divisor costs only two cells to recover from X1 just after division.
  std::optional<MachineItem> reload;
  if (start + 1 == emitter.items.size()) {
    const auto& item = emitter.items[start];
    if (item.kind == MachineItemKind::Op &&
        (item.opcode <= 9 || (item.opcode >= 0x60 && item.opcode <= 0x6e)))
      reload = item;
  }
  const auto restore = [&] {
    recall_dividend();
    emitter.emit_op(0x14, "<->", "restore remainder operand order");
  };
  if (!scale && recall_dividend)
    restore();
  emitter.emit_op(0x13, "/", "remainder quotient");
  // With the guarded dividend still in Z there is no room to carry a
  // second value through the magnitude test. Only repeatable operands
  // take this path. Simple recalls and single digits use reload below.
  const bool reenter = !reload && on_stack && guard;
  if (!reload && !reenter) {
    emitter.emit_op(0x0f, "F Вx", "restore divisor");
    emitter.emit_op(0x14, "<->", "restore quotient");
  }
  emit_decimal_part(emitter, scale, protect_random, guard,
                    scale ? "remainder fractional part" : "truncate quotient");
  if (reenter && !lower_divisor())
    return false;
  if (reload)
    emitter.emit_op(reload->opcode, reload->mnemonic, reload->comment, reload->source_line,
                    reload->raw);
  emitter.emit_op(0x12, "*", "remainder scale");
  if (!scale) {
    if (recall_dividend)
      restore();
    emitter.emit_op(0x11, "-", "remainder");
  }
  return true;
}

} // namespace mkpro::core::emit
