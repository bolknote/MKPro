#pragma once

#include "random.hpp"

#include <array>

namespace mkpro::core::emit {

// A random mantissa must leave the padding between decimal rows empty.
// Build an ordinary setup expression so its constants and stack effects
// participate in the same planning as any other initializer.
inline std::string random_board_plane(const V2Board& board, int plane) {
  std::array<int, 7> excluded{};
  int valid = 0;
  for (int bit = 0; bit < 25; ++bit) {
    const int cell = plane * 25 + bit;
    if (cell % 10 >= board.x_min && cell % 10 <= board.x_max &&
        cell / 10 >= board.y_min && cell / 10 <= board.y_max) {
      ++valid;
    } else {
      excluded.at(static_cast<std::size_t>(bit / 4)) |= 1 << (bit % 4);
    }
  }
  if (!valid)
    return "0";
  std::string result = "random() + 8";
  // A nibble from A to F needs two decimal masks. The leading 1 anchors
  // the mask, so trailing zeroes can be dropped from its keyboard entry.
  for (int part = 0; part < 2; ++part) {
    std::string digits = "1";
    for (int nibble : excluded) {
      const int high = nibble > 9 ? 8 : 0;
      digits += std::to_string(part == 0 ? nibble - high : high);
    }
    while (digits.back() == '0')
      digits.pop_back();
    if (digits.size() > 1)
      result = "bit_and(" + result + ", bit_not(" + digits + "))";
  }
  return result;
}

// A 10x10 board occupies four consecutive registers. The integer part
// of cell / 25 selects the register. Scale the remainder to quarters:
// its integer part selects a mantissa digit and its fraction the bit.
// F x^y leaves y in Y on the MK-61. Adding that fraction back before
// truncating rounds 16^y to 1, 2, 4 or 8 and restores the digit anchor. Adding
// 10^(digit + 1) anchors that bit at its position for the K bitwise ops.
template <class Number, class Store>
void emit_board_mask(MachineEmitter& emitter, int base, Number number, Store store_selector,
                     bool random_setup, int line = 0) {
  const auto op = [&](int code, const char* mnemonic, const char* comment) {
    emitter.emit_op(code, mnemonic, comment, line, random_setup);
  };
  const auto truncate = [&] {
    if (random_setup)
      emit_random_integer(emitter, line, true);
    else
      op(0x34, "К [x]", "board mask integer part");
  };
  number("25");
  op(0x13, "/", "board register offset");
  if (base) {
    number(std::to_string(base));
    op(0x10, "+", "board register base");
  }
  store_selector();
  op(0x35, "К {x}", "board local coordinate");
  number("6.25");
  op(0x12, "*", "board digit and bit");
  op(0x0e, "В↑", "keep board bit");
  truncate();
  number("1");
  op(0x10, "+", "board digit");
  op(0x15, "F 10^x", "board digit anchor");
  op(0x14, "<->", "board bit");
  op(0x35, "К {x}", "board bit fraction");
  number("16");
  op(0x24, "F x^y", "board bit value");
  op(0x10, "+", "round board bit with retained exponent");
  truncate();
  op(0x10, "+", "board cell mask");
}

} // namespace mkpro::core::emit
