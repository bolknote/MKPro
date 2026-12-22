#include "mkpro/core/raw_bcd_word.hpp"

#include <cctype>
#include <string>

namespace mkpro::core {

std::optional<RawSingleHexWord> decode_raw_single_hex_word(std::string_view word) {
  while (!word.empty() && std::isspace(static_cast<unsigned char>(word.front())) != 0)
    word.remove_prefix(1);
  while (!word.empty() && std::isspace(static_cast<unsigned char>(word.back())) != 0)
    word.remove_suffix(1);
  if (word.starts_with("0x") || word.starts_with("0X"))
    word.remove_prefix(2);
  const bool negative = word.starts_with("-");
  if (negative)
    word.remove_prefix(1);
  const auto order = word.find_last_of("Ee");
  if (order == std::string_view::npos || order + 3U != word.size() ||
      word[order + 1U] != '-' || word[order + 2U] < '1' || word[order + 2U] > '4')
    return std::nullopt;
  const auto mantissa = word.substr(0, order);
  int digit = 0;
  if (mantissa == "A" || mantissa == "a") digit = 10;
  else if (mantissa == "B" || mantissa == "b") digit = 11;
  else if (mantissa == "C" || mantissa == "c" || mantissa == "\u0421") digit = 12;
  else if (mantissa == "D" || mantissa == "d" || mantissa == "\u0413") digit = 13;
  else return std::nullopt;
  const int exponent = -(word[order + 2U] - '0');
  const auto letter = static_cast<char>('A' + digit - 10);
  return RawSingleHexWord{
      (negative ? "-" : "") + std::string(1, letter) + "E" + std::to_string(exponent),
      digit, exponent, negative};
}

std::optional<RawPower10Seed> decode_raw_power10_seed(std::string_view spelling) {
  if (const auto raw = decode_raw_single_hex_word(spelling))
    return RawPower10Seed{raw->canonical_word, raw->digit, raw->exponent, raw->negative, false};

  // Only accept the exact, keyboard-constructible family covered by the
  // product and selector probes. Never strip F or parse it as a decimal.
  const bool negative = spelling.starts_with('-');
  const auto body = spelling.substr(negative ? 1U : 0U);
  if (body.size() != 7U || body[0] < 'A' || body[0] > 'D' ||
      body.substr(1, 5) != ".0FE-" || (body[6] != '1' && body[6] != '2'))
    return std::nullopt;
  return RawPower10Seed{std::string(spelling), 10 + body[0] - 'A', '0' - body[6], negative, true};
}

std::optional<AddressedDecade> decode_addressed_decade(std::string_view word) {
  const bool negative = word.starts_with('-');
  if (negative)
    word.remove_prefix(1);
  if (word.size() != 12 || word.front() < 'A' || word.front() > 'D' ||
      word.substr(1, 6) != ".F0000" || word[7] < '0' || word[7] > '9' ||
      (word[8] != '0' && word[8] != '9') || word.substr(9) != "E-2")
    return {};
  return AddressedDecade{word.front() - 'A' + 10, 10 * (word[7] - '0') + (word[8] - '0'),
                          negative};
}

namespace {
using DegreeImage = const char* [4][20];

std::optional<std::string> addressed_degree(std::string_view word, const DegreeImage& image) {
  const auto decoded = decode_addressed_decade(word);
  if (!decoded)
    return {};
  // Complete DEG ROM observations, indexed by H and then by the
  // constructible suffixes 00,09,10,19,...,90,99. Keep all digits:
  // sign extension / order alignment is done by the normal decoder.
  const int pair = 2 * (decoded->address / 10) + (decoded->address % 10 == 9 ? 1 : 0);
  return std::string(decoded->negative ? "-" : "") + image[decoded->digit - 10][pair];
}
} // namespace

std::optional<std::string> addressed_decade_sine(std::string_view word) {
  static constexpr DegreeImage image = {
      {"2.6179937E-4", "2.6179954E-4", "2.6179955E-4", "2.6179971E-4",
       "2.6179972E-4", "2.6179989E-4", "2.6179989E-4", "2.6180006E-4",
       "2.6180007E-4", "2.6180024E-4", "2.6180024E-4", "2.6180041E-4",
       "2.6180042E-4", "2.6180058E-4", "2.6180059E-4", "2.6180076E-4",
       "2.6180077E-4", "2.6180093E-4", "2.6180094E-4", "2.6180111E-4"},
      {"4.363323E-4", "4.3633244E-4", "4.3633246E-4", "4.3633263E-4",
       "4.3633263E-4", "4.363328E-4", "4.3633282E-4", "4.3633299E-4",
       "4.3633299E-4", "4.3633314E-4", "4.3633316E-4", "4.3633331E-4",
       "4.3633333E-4", "4.363335E-4", "4.3633354E-4", "4.3633368E-4",
       "4.3633369E-4", "4.3633385E-4", "4.3633387E-4", "4.3633402E-4"},
      {"6.1086526E-4", "6.1086541E-4", "6.1086541E-4", "6.1086552E-4",
       "6.108656E-4", "6.1086575E-4", "6.1086575E-4", "6.1086593E-4",
       "6.1086593E-4", "6.1086608E-4", "6.1086612E-4", "6.1086627E-4",
       "6.108663E-4", "6.1086645E-4", "6.1086645E-4", "6.108666E-4",
       "6.108666E-4", "6.1086675E-4", "6.1086683E-4", "6.1086698E-4"},
      {"7.8539812E-4", "7.8539825E-4", "7.8539831E-4", "7.8539843E-4",
       "7.8539849E-4", "7.8539862E-4", "7.8539862E-4", "7.853988E-4",
       "7.853988E-4", "7.8539899E-4", "7.8539899E-4", "7.8539917E-4",
       "7.8539917E-4", "7.853993E-4", "7.8539936E-4", "7.8539948E-4",
       "7.8539954E-4", "7.8539967E-4", "7.8539967E-4", "7.8539985E-4"},
  };
  return addressed_degree(word, image);
}

std::optional<std::string> addressed_decade_tangent(std::string_view word) {
  static constexpr DegreeImage image = {
      {"2.6179938E-4", "2.6179954E-4", "2.6179956E-4", "2.6179971E-4",
       "2.6179973E-4", "2.6179989E-4", "2.617999E-4", "2.6180006E-4",
       "2.6180008E-4", "2.6180024E-4", "2.6180025E-4", "2.6180041E-4",
       "2.6180043E-4", "2.6180058E-4", "2.618006E-4", "2.6180076E-4",
       "2.6180078E-4", "2.6180093E-4", "2.6180095E-4", "2.6180111E-4"},
      {"4.3633232E-4", "4.3633248E-4", "4.3633249E-4", "4.3633267E-4",
       "4.3633267E-4", "4.3633284E-4", "4.3633286E-4", "4.3633301E-4",
       "4.3633303E-4", "4.3633318E-4", "4.363332E-4", "4.3633335E-4",
       "4.3633337E-4", "4.3633354E-4", "4.3633356E-4", "4.3633369E-4",
       "4.3633373E-4", "4.3633388E-4", "4.363339E-4", "4.3633406E-4"},
      {"6.1086533E-4", "6.1086548E-4", "6.1086548E-4", "6.1086563E-4",
       "6.1086567E-4", "6.1086582E-4", "6.1086582E-4", "6.1086601E-4",
       "6.1086601E-4", "6.1086616E-4", "6.1086619E-4", "6.1086634E-4",
       "6.1086638E-4", "6.1086653E-4", "6.1086653E-4", "6.1086672E-4",
       "6.1086672E-4", "6.1086686E-4", "6.108669E-4", "6.1086705E-4"},
      {"7.8539831E-4", "7.8539843E-4", "7.8539849E-4", "7.8539862E-4",
       "7.8539868E-4", "7.853988E-4", "7.853988E-4", "7.8539899E-4",
       "7.8539899E-4", "7.8539917E-4", "7.8539917E-4", "7.8539936E-4",
       "7.8539936E-4", "7.8539948E-4", "7.8539954E-4", "7.8539967E-4",
       "7.8539973E-4", "7.8539985E-4", "7.8539985E-4", "7.8540004E-4"},
  };
  return addressed_degree(word, image);
}

bool preserves_rounded_decade_update(std::string_view word, int width,
                                     long long lower, long long upper) {
  const auto seed = decode_addressed_decade(word);
  if (!seed || lower <= 0 || lower > upper || upper >= 100000000 || width < 1)
    return false;

  // A positive accumulator of order d is an integral number of 10^(d-7)
  // units. Within that band the rounding of X - 10^e * coefficient is
  // translation invariant. The caller must bound the entire trajectory.
  int order = 0;
  long long next_band = 10;
  while (lower >= next_band) {
    ++order;
    next_band *= 10;
  }
  if (upper >= next_band || width > order + 1) return false;

  // ROM image for the aligned product, NOT equality of the coefficients.
  // Entries count the initial matching suffixes 00,09,10,19,...,90,99
  // at relative exponents -0.9,-0.8,...,0.0, for each sign. At -1.0 or
  // below the entire suffix is discarded; at +1.0 only 00 survives.
  // The maximum exponent is always present, so the latter case already
  // decides every lattice going above the accumulator order.
  if (width > order) return seed->address == 0;
  constexpr int matching[][10] = {
      {3, 20, 20, 20, 20, 20, 13, 7, 8, 11},
      {20, 15, 20, 20, 20, 15, 9, 3, 5, 9},
  };
  const int suffix = 2 * (seed->address / 10) + (seed->address % 10 == 9 ? 1 : 0);
  const auto agrees = [&](int exponent_tenths) {
    const int offset = exponent_tenths - 10 * order;
    return offset <= -10 || suffix < matching[seed->negative ? 1 : 0][offset + 9];
  };
  for (int digit = 1; digit <= 10; ++digit)
    if (!agrees(width * digit) || (digit <= width && !agrees(10 * digit))) return false;
  return true;
}

std::optional<RawRightDecimalScale> evaluate_raw_right_decimal_scale(
    std::string_view right_word) {
  const auto word = decode_raw_single_hex_word(right_word);
  if (!word) return std::nullopt;
  return RawRightDecimalScale{word->exponent + 1, word->negative, word->canonical_word};
}

std::optional<RawPower10Product> evaluate_raw_right_power10_product(
    int left_exponent, std::string_view right_word) {
  const auto word = decode_raw_power10_seed(right_word);
  if (!word || left_exponent < -8 || left_exponent > 8)
    return std::nullopt;
  return RawPower10Product{
      left_exponent + word->exponent + 1, word->negative, word->canonical_word};
}

} // namespace mkpro::core
