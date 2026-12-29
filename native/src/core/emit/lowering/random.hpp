#pragma once

#include "mkpro/core/emit/machine_emitter.hpp"
#include "mkpro/core/emit/lowering_context.hpp"

namespace mkpro::core::emit {

bool needs_extremum_guard(const Expression& expression, const LoweringContext& context);
void collect_operand_origins(LoweringContext& context, const V2Program& program);
std::optional<std::string> singleton_draw_result(const Expression& expression,
                                                 const V2Program* resumable = nullptr);
bool random_operand(const LoweringContext& context, const Expression& expression);
bool random_setup_operand(const Expression& expression, const std::vector<PreloadReport>& preloads);

// Narrow the whole-program set only for a single straight-line statement.
// Calls, raw code and control-flow joins revert to the conservative union.
class RandomBlockOrigins {
public:
  RandomBlockOrigins(LoweringContext& context, const std::vector<V2Statement>& statements)
      : context_(context), statements_(statements), reaching_(context.random_values) {}
  void enter(std::size_t index);
  void leave();

private:
  LoweringContext& context_;
  const std::vector<V2Statement>& statements_;
  std::optional<V2Statement> copied_draw_;
  std::set<std::string> reaching_;
  std::size_t next_ = 0;
  bool active_ = false;
};

// MK-61 hardware bug: using К [x] (0x34) to truncate a К СЧ draw can
// trap the RNG in a short cycle (e.g. 3, 1, 4, 3, 1, 4... on a die).
// Keep x - frac(x) in both setup and main despite the two extra cells.
inline void emit_random_integer(MachineEmitter& emitter, std::optional<int> line = std::nullopt,
                                bool raw = false) {
  emitter.emit_op(0x0e, "В↑", "random int keep scaled draw", line, raw);
  emitter.emit_op(0x35, "К {x}", "random int fractional part", line, raw);
  emitter.emit_op(0x11, "-", "random int floor", line, raw);
}

// Fast paths that already have the operand in X bypass normal call lowering.
void emit_unary_transform(LoweringContext& context, const Expression& operand, int opcode,
                          const std::string& mnemonic, const std::string& comment,
                          std::optional<int> line = std::nullopt);
void emit_decimal_part(MachineEmitter& emitter, bool fraction, bool protect_random, bool guard,
                       const std::string& comment, std::optional<int> line = std::nullopt);

// Unlike a digit or a recall, К СЧ overwrites X without pushing it to Y.
// Check the first emitted instruction to cover wrapped and scaled draws
// without duplicating a preceding load or an explicit seed.
template <typename LowerRight>
bool lower_preserving_x_before_random(MachineEmitter& emitter, LowerRight lower_right) {
  // The pending left operand owns X. A zero on the right must lift it
  // into Y, even when the value in X is already known to be zero.
  emitter.current_x_known_zero = false;
  const auto start = emitter.items.size();
  if (!lower_right())
    return false;
  auto& items = emitter.items;
  if (start >= items.size() || items[start].kind != MachineItemKind::Op ||
      items[start].opcode != 0x3b)
    return true;
  // Setup stores followed by a recall of the same register already put X in Y.
  if (start >= 2 && items[start - 2].raw && items[start - 1].raw &&
      items[start - 2].kind == MachineItemKind::Op &&
      items[start - 1].kind == MachineItemKind::Op && items[start - 2].opcode >= 0x40 &&
      items[start - 2].opcode <= 0x4e && items[start - 1].opcode == items[start - 2].opcode + 0x20)
    return true;
  items.insert(items.begin() + static_cast<std::ptrdiff_t>(start),
               MachineItem{.opcode = 0x0e,
                           .mnemonic = "В↑",
                           .comment = "preserve operand before random",
                           .roles = {"preserve-dependent-current-x"}});
  return true;
}

} // namespace mkpro::core::emit
