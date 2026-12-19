#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace mkpro::core {

// A deliberately finite, ROM-checked representation family, not a conversion
// of an arbitrary BCD word into a host floating-point value.
struct RawSingleHexWord {
  std::string canonical_word;
  int digit = 0;
  int exponent = 0;
  bool negative = false;
};

// Signed A..D with order -1..-4. Accepts the corresponding calculator glyphs
// for C/D and an explicit 0x tag; emits unambiguous ASCII scientific spelling.
std::optional<RawSingleHexWord> decode_raw_single_hex_word(std::string_view word);

// Seeds certified for a power of ten in Y. The spaced F is a real nibble,
// not display padding: H.0F and H have different unary projections.
struct RawPower10Seed {
  std::string canonical_word;
  int digit;
  int exponent;
  bool negative;
  bool spaced_f;
};

std::optional<RawPower10Seed> decode_raw_power10_seed(std::string_view word);

// H.F0000xy * 10^-2 is NOT an exact decimal scale. Its low digits can
// address code, but the data view is only valid at a certified consumer.
struct AddressedDecade {
  int digit;
  int address;
  bool negative;
};

std::optional<AddressedDecade> decode_addressed_decade(std::string_view word);
std::optional<std::string> addressed_decade_sine(std::string_view word);
std::optional<std::string> addressed_decade_tangent(std::string_view word);

// Exponents are integral or width * k/10, 0 < k <= 10. Bounds are for
// the whole recurrent trajectory, not just for the initial accumulator.
bool preserves_rounded_decade_update(std::string_view word, int width,
                                     long long lower, long long upper);

// Documented H-in-X multiplication law for a single A..D mantissa and an
// ordinary normalized decimal in Y: the raw digit acts as 10, so its order
// supplies this decimal scale. E/F, multi-digit raw mantissas, arbitrary raw Y
// and reversed operands are NOT covered. This certifies only the product;
// physical last-X remains the raw X operand and needs a separate live-state
// proof. Normal decimal underflow/zero behavior is part of the ROM contract.
struct RawRightDecimalScale {
  int exponent = 0;
  bool negative = false;
  std::string last_x_word;
};
std::optional<RawRightDecimalScale> evaluate_raw_right_decimal_scale(
    std::string_view right_word);

struct RawPower10Product {
  int exponent = 0;
  bool negative = false;
  std::string last_x_word;
};

// Exact finite operand domain: positive 10^p, -8 <= p <= 8, in Y, and the
// decoded raw word in X (single H or H.0F of order -1 or -2, H=A..D).
// Operand order is part of the contract. X1 receives
// the raw operand, NOT the ordinary coefficient with the same product.
// This certifies a numeric observation only, not stack/X2 equivalence or a
// rewrite on unknown inputs. Every admitted pair is covered by ROM tests.
std::optional<RawPower10Product> evaluate_raw_right_power10_product(
    int left_exponent, std::string_view right_word);

} // namespace mkpro::core
