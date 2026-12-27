#include "mkpro/core/indirect_addressing.hpp"

#include "mkpro/core/int128.hpp"
#include "mkpro/core/opcodes.hpp"
#include "mkpro/core/raw_bcd_word.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <regex>
#include <stdexcept>
#include <string>

namespace mkpro::core {

namespace {

constexpr std::array<int, 16> k_memory_target_with_zero_tens = {
    0x0, 0x1, 0x2, 0x3, 0x4, 0x5, 0x6, 0x7,
    0x8, 0x9, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0,
};

constexpr std::array<int, 16> k_memory_target_with_nonzero_tens = {
    0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0, 0x0, 0x1,
    0x2,  0x3,  0x4,  0x5,  0x6,  0x7, 0x8, 0x9,
};

std::string trim_ascii(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0)
    value.erase(value.begin());
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0)
    value.pop_back();
  return value;
}

std::string lower_ascii(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return value;
}

std::string normalize_selector_value(std::string_view value) {
  std::string normalized = lower_ascii(trim_ascii(std::string(value)));
  if (normalized.starts_with("0x"))
    normalized.erase(0, 2);
  std::replace(normalized.begin(), normalized.end(), ',', '.');
  return normalized;
}

bool parses_finite_number(std::string_view value, double& parsed) {
  const std::string text(value);
  char* end = nullptr;
  parsed = std::strtod(text.c_str(), &end);
  return end != text.c_str() && *end == '\0' && std::isfinite(parsed);
}

bool is_positive_fractional(double value) {
  return value > 0 && value < 1;
}

bool is_positive_fractional(std::string_view value) {
  double parsed = 0.0;
  return parses_finite_number(normalize_selector_value(value), parsed) && is_positive_fractional(parsed);
}

int mutation_delta(IndirectSelectorMutation mutation) {
  if (mutation == IndirectSelectorMutation::PreDecrement)
    return -1;
  if (mutation == IndirectSelectorMutation::PreIncrement)
    return 1;
  return 0;
}

std::string int128_to_string(Int128 value) {
  if (value == 0)
    return "0";
  const bool negative = value < 0;
  if (negative)
    value = -value;
  std::string digits;
  while (value > 0) {
    digits.push_back(static_cast<char>('0' + static_cast<int>(value % 10)));
    value /= 10;
  }
  if (negative)
    digits.push_back('-');
  std::reverse(digits.begin(), digits.end());
  return digits;
}

std::string negative_integer_mantissa(long long value) {
  std::string digits = std::to_string(value);
  if (!digits.empty() && digits.front() == '-')
    digits.erase(digits.begin());
  if (digits.size() > 8)
    digits = digits.substr(digits.size() - 8);
  if (digits.size() < 8)
    digits = std::string(8 - digits.size(), '9') + digits;
  return digits;
}

std::string pad_left_8(int value) {
  // This helper receives only nonnegative eight-digit mantissas. Their
  // ROM representation uses ASCII digits, independent of a stream locale.
  auto digits = std::to_string(value);
  if (digits.size() < 8U) digits.insert(0, 8U - digits.size(), '0');
  return digits;
}

std::optional<std::string> transform_decimal_selector_value(
    double value, IndirectSelectorMutation mutation) {
  if (!std::isfinite(value))
    return std::nullopt;
  const long double truncated = std::trunc(static_cast<long double>(value));
  if (truncated < static_cast<long double>(std::numeric_limits<long long>::min()) ||
      truncated > static_cast<long double>(std::numeric_limits<long long>::max())) {
    return std::nullopt;
  }
  const long long integer = static_cast<long long>(truncated);
  const int delta = mutation_delta(mutation);
  if (!std::signbit(value)) {
    if (integer == 0 && delta < 0)
      return std::string("-99999999");
    return int128_to_string(static_cast<Int128>(integer) + static_cast<Int128>(delta));
  }

  const int transformed = std::stoi(negative_integer_mantissa(integer));
  if (delta == 0)
    return "-" + std::to_string(transformed);
  const int next = transformed + delta;
  if (next <= 0 || next >= 100000000)
    return std::string("0");
  return "-" + pad_left_8(next);
}

struct SelectorProjection {
  std::string transformed;
  std::string result_value;
  bool negative_order_mantissa = false;
};

bool selector_value_text_is_valid(std::string_view normalized) {
  // Already lowercased. Hex nibbles are permitted only before the point.
  if (normalized.starts_with('-')) normalized.remove_prefix(1);
  const auto point = normalized.find('.');
  const auto integral = normalized.substr(0, point);
  if (integral.empty() || !std::all_of(integral.begin(), integral.end(), [](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
      })) return false;
  if (point == std::string_view::npos) return true;
  const auto fraction = normalized.substr(point + 1U);
  return !fraction.empty() && std::all_of(fraction.begin(), fraction.end(),
      [](char ch) { return ch >= '0' && ch <= '9'; });
}

bool contains_hex_alpha(std::string_view value) {
  return std::any_of(value.begin(), value.end(), [](char ch) {
    const char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return lower >= 'a' && lower <= 'f';
  });
}

std::optional<SelectorProjection> transform_selector_value(
    std::string_view value, IndirectSelectorMutation mutation) {
  if (decode_addressed_decade(value)) {
    if (mutation != IndirectSelectorMutation::Stable)
      return std::nullopt;
    const auto body = value.substr(value.starts_with('-') ? 1U : 0U);
    return SelectorProjection{lower_ascii(std::string(body.substr(0, 1)) +
                                          std::string(body.substr(2, 7))),
                              std::string(value), true};
  }
  // A raw power seed is not an ordinary decimal scientific literal.
  // For stable selectors, orders -1..-3 retain all eight mantissa nibbles,
  // including the sign and order, and address their low pair (00). Order -4
  // shifts/sign-fills the word; do not claim preservation for that family.
  if (const auto word = decode_raw_power10_seed(value)) {
    if (mutation != IndirectSelectorMutation::Stable || word->exponent < -3)
      return std::nullopt;
    const auto digit = static_cast<char>('a' + word->digit - 10);
    return SelectorProjection{std::string(1, digit) + (word->spaced_f ? "0f00000" : "0000000"),
                              trim_ascii(std::string(value)), true};
  }
  const bool explicit_hex = lower_ascii(trim_ascii(std::string(value))).starts_with("0x");
  const std::string normalized = normalize_selector_value(value);
  // Scientific notation must be recognized before hexadecimal mantissa
  // digits: an ordinary setup literal such as 1E3 means 1000, not raw 1/E/3.
  // A 0x prefix keeps an ambiguous raw BCD word explicit.
  static const std::regex scientific(
      R"(^(-?)([0-9]+)(?:\.([0-9]*))?e([+-]?[0-9]+)$)");
  std::smatch match;
  if (!explicit_hex && normalized.find('e') != std::string::npos &&
      std::regex_match(normalized, match, scientific)) {
    const std::string exponent_text = match[4].str();
    const std::size_t exponent_digits =
        exponent_text.size() - (exponent_text.front() == '-' ? 1U : 0U);
    if (exponent_text.front() == '+' || exponent_digits > 2U)
      return std::nullopt;
    const int exponent = std::stoi(exponent_text);
    // The ROM word loader encodes a negative order as 100 - magnitude.
    // A negative zero order would require 100 and is not representable.
    if (exponent == 0 && exponent_text.front() == '-')
      return std::nullopt;
    const std::string integral = match[2].str();
    const std::string fractional = match[3].matched ? match[3].str() : "";
    if (integral.size() + fractional.size() > 8U)
      return std::nullopt;
    if (exponent < 0) {
      // ROM uses the units digit of the negative BCD order. In each decade,
      // orders 1..3 retain the mantissa; 4..10 shift it right to order 3.
      // Vacated digits are sign-extended with 0 or 9 before counter mutation.
      const int order_units = ((-exponent - 1) % 10) + 1;
      const int shift = std::max(0, order_units - 3);
      const bool denormalized_boundary =
          integral.size() == 1U && integral.front() == '0' && order_units == 3;
      if (integral.size() != 1U ||
          (integral.front() == '0' && !denormalized_boundary))
        return std::nullopt;
      std::string digits = integral + fractional;
      digits.append(8U - digits.size(), '0');
      if (shift != 0) {
        const auto count = static_cast<std::size_t>(shift);
        digits = std::string(count, match[1].str().empty() ? '0' : '9') +
                 digits.substr(0, 8U - count);
      }
      const int next = std::stoi(digits) + mutation_delta(mutation);
      // Carry/wrap and a normalized leading-digit borrow remain unproved.
      // Leading zeroes produced by the order shift are exact ROM words and
      // must survive a subsequent evaluation of result_value.
      if (next < 0 || next > 99999999 ||
          (shift == 0 && !denormalized_boundary && next < 10000000))
        return std::nullopt;
      const std::string transformed = pad_left_8(next);
      std::string result_value = normalized;
      if (mutation != IndirectSelectorMutation::Stable || shift != 0) {
        result_value = match[1].str() + transformed.substr(0, 1) + "." +
                       transformed.substr(1) + "e" + std::to_string(exponent + shift);
      }
      return SelectorProjection{transformed, result_value, true};
    }
    double decimal = 0.0;
    if (!parses_finite_number(normalized, decimal) ||
        std::fabs(decimal) > 99999999.0)
      return std::nullopt;
    const auto transformed = transform_decimal_selector_value(decimal, mutation);
    return transformed.has_value()
               ? std::optional<SelectorProjection>{{*transformed, *transformed, false}}
               : std::nullopt;
  }
  if (!selector_value_text_is_valid(normalized))
    return std::nullopt;
  if (mutation == IndirectSelectorMutation::Stable && !normalized.starts_with("-") &&
      contains_hex_alpha(normalized)) {
    // result_value is replayed by value-flow analysis. Retain the raw-word
    // type even when its mantissa also spells a decimal exponent (1E3).
    return SelectorProjection{normalized, "0x" + normalized, false};
  }
  if (explicit_hex && contains_hex_alpha(normalized))
    return std::nullopt; // Mutating nondecimal BCD words need their own proof.
  double decimal = 0.0;
  if (!parses_finite_number(normalized, decimal))
    return std::nullopt;
  const auto transformed = transform_decimal_selector_value(decimal, mutation);
  return transformed.has_value()
             ? std::optional<SelectorProjection>{{*transformed, *transformed, false}}
             : std::nullopt;
}

struct TailPair {
  int tens = 0;
  int ones = 0;
  bool hex = false;
};

std::optional<TailPair> integral_tail(std::string_view spelling) {
  const bool negative = spelling.starts_with('-');
  if (negative) spelling.remove_prefix(1);
  if (spelling.empty()) return std::nullopt;
  const auto hex_digit = [](char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
  };
  const auto digits = spelling.size();
  const int tens = digits == 1U ? (negative ? 9 : 0) : hex_digit(spelling[digits - 2U]);
  const int ones = hex_digit(spelling.back());
  if (tens < 0 || ones < 0 || std::any_of(spelling.begin(), spelling.end(),
          [&](char ch) { return hex_digit(ch) < 0; })) return std::nullopt;
  return TailPair{.tens = tens, .ones = ones, .hex = tens >= 10 || ones >= 10};
}

std::optional<TailPair> transformed_tail_pair(std::string_view transformed) {
  const std::string normalized = lower_ascii(trim_ascii(std::string(transformed)));
  return integral_tail(normalized);
}

int flow_target_from_transformed(std::string_view transformed) {
  const std::optional<TailPair> tail = transformed_tail_pair(transformed);
  if (!tail.has_value())
    return 0;
  return tail->hex ? tail->tens * 16 + tail->ones : tail->tens * 10 + tail->ones;
}

int formal_opcode_for_flow_target(std::string_view transformed, int flow_target,
                                  AddressSpaceModel model) {
  const std::string normalized = lower_ascii(trim_ascii(std::string(transformed)));
  // Only the two consumed nibbles select a raw opcode. Higher nibbles
  // may carry data; their spelling cannot turn a decimal pair into hex.
  if (const auto tail = integral_tail(normalized); tail && tail->hex)
    return flow_target;
  return official_address_to_opcode(flow_target, model);
}

IndirectAddressEvaluation r0_fractional_result(std::string selector,
                                                IndirectOperationKind operation) {
  IndirectAddressEvaluation result;
  result.selector = std::move(selector);
  result.mutation = IndirectSelectorMutation::PreDecrement;
  result.operation = operation;
  result.transformed = "99";
  result.result_value = "-99999999";
  if (operation == IndirectOperationKind::Flow) {
    const FormalAddressInfo info = formal_address_info(0x99);
    result.formal_address = info;
    result.flow_target = 99;
    result.actual_flow_target = info.actual;
  } else {
    result.memory_target = 3;
  }
  return result;
}

}  // namespace

std::optional<std::string> normalized_finite_ordinary_word(const std::string& spelling){
  std::string word=spelling;bool negative=false;
  if(!word.empty()&&word.front()=='-'){negative=true;word.erase(0,1);}
  const auto exponent_at=word.find_first_of("eE");int exponent=0;
  if(exponent_at!=std::string::npos){
    auto suffix=word.substr(exponent_at+1U);word.resize(exponent_at);bool minus=false;
    if(!suffix.empty()&&(suffix.front()=='-'||suffix.front()=='+')){minus=suffix.front()=='-';suffix.erase(0,1);}
    if(suffix.empty()||suffix.size()>2U)return std::nullopt;
    for(const char c:suffix){if(c<'0'||c>'9')return std::nullopt;exponent=exponent*10+c-'0';}
    if(minus)exponent=-exponent;
  }
  std::string digits;std::optional<int> point;
  for(const char c:word){
    if(c=='.'){if(point)return std::nullopt;point=static_cast<int>(digits.size());}
    else if(c>='0'&&c<='9')digits+=c;else return std::nullopt;
  }
  if(digits.empty())return std::nullopt;
  const int integer_digits=point.value_or(static_cast<int>(digits.size()));
  const auto first=digits.find_first_not_of('0');if(first==std::string::npos)return std::nullopt;
  exponent+=integer_digits-static_cast<int>(first)-1;digits.erase(0,first);
  while(digits.size()>1U&&digits.back()=='0')digits.pop_back();
  if(digits.size()>8U||exponent<-99||exponent>99)return std::nullopt;
  digits.append(8U-digits.size(),'0');
  return std::string(negative?"-":"")+digits.substr(0,1)+"."+digits.substr(1)+"e"+std::to_string(exponent);
}

IndirectSelectorMutation indirect_selector_mutation(int register_index_value) {
  if (register_index_value <= 3)
    return IndirectSelectorMutation::PreDecrement;
  if (register_index_value <= 6)
    return IndirectSelectorMutation::PreIncrement;
  return IndirectSelectorMutation::Stable;
}

IndirectSelectorMutation indirect_selector_mutation(std::string_view register_name) {
  return indirect_selector_mutation(register_index(register_name));
}

bool is_stable_indirect_selector(std::string_view register_name) {
  return indirect_selector_mutation(register_name) == IndirectSelectorMutation::Stable;
}

std::optional<IndirectAddressEvaluation> evaluate_indirect_address(
    std::string_view selector, double value, IndirectOperationKind operation,
    AddressSpaceModel model) {
  if (selector == "0" && is_positive_fractional(value))
    return r0_fractional_result(std::string(selector), operation);
  return evaluate_indirect_address(selector, std::to_string(value), operation, model);
}

std::optional<IndirectAddressEvaluation> evaluate_indirect_address(
    std::string_view selector, std::string_view value, IndirectOperationKind operation,
    AddressSpaceModel model) {
  const IndirectSelectorMutation mutation = indirect_selector_mutation(selector);
  const auto ordinary_integer = [](std::string_view spelling) {
    return !spelling.empty() && spelling.size() <= 8U &&
        std::all_of(spelling.begin(), spelling.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
  };
  // Exactly representable without a host float, no scientific/order or
  // negative sign-fill ambiguity. Preserve the former decimal spelling and
  // mutation result; every other word keeps its established parser.
  if (ordinary_integer(value)) {
    int integer = 0;
    for (const char digit : value) integer = integer * 10 + digit - '0';
    int next = integer + mutation_delta(mutation);
    const bool underflow = next < 0;
    if (underflow) next = 99999999;
    const int tail = next % 100;
    IndirectAddressEvaluation result;
    result.selector = std::string(selector);
    result.mutation = mutation;
    result.operation = operation;
    result.transformed = underflow ? "-99999999" : std::to_string(next);
    result.result_value = result.transformed;
    if (operation == IndirectOperationKind::Flow) {
      result.formal_address = formal_address_info(official_address_to_opcode(tail, model), model);
      result.flow_target = tail;
      result.actual_flow_target = tail;
    } else {
      const auto ones = static_cast<std::size_t>(tail % 10);
      result.memory_target = tail < 10 ? k_memory_target_with_zero_tens[ones]
                                       : k_memory_target_with_nonzero_tens[ones];
    }
    return result;
  }
  const auto projection = transform_selector_value(value, mutation);
  if (!projection.has_value())
    return std::nullopt;
  if (selector == "0" && !projection->negative_order_mantissa &&
      is_positive_fractional(value))
    return r0_fractional_result(std::string(selector), operation);

  const std::string& transformed = projection->transformed;
  IndirectAddressEvaluation result;
  result.selector = std::string(selector);
  result.mutation = mutation;
  result.operation = operation;
  result.transformed = transformed;
  result.result_value = projection->result_value;

  if (operation == IndirectOperationKind::Flow) {
    const int flow_target = flow_target_from_transformed(transformed);
    const FormalAddressInfo info =
        formal_address_info(formal_opcode_for_flow_target(transformed, flow_target, model), model);
    result.formal_address = info;
    result.flow_target = flow_target;
    result.actual_flow_target = info.actual;
    if (info.kind == FormalAddressKind::SuperDark && info.extra)
      result.super_dark = SuperDarkIndirectTarget{
          .formal = info.opcode, .entry_address = info.actual, .continuation_address = *info.extra};
    return result;
  }

  const std::optional<int> memory_target = memory_target_from_transformed(transformed);
  if (!memory_target.has_value())
    return std::nullopt;
  result.memory_target = *memory_target;
  return result;
}

bool indirect_writeback_preserves_literal_value(
    const IndirectAddressEvaluation& evaluation, std::string_view original_value) {
  if (evaluation.mutation != IndirectSelectorMutation::Stable ||
      !evaluation.result_value.has_value())
    return false;
  const std::string before = normalize_selector_value(original_value);
  const std::string after = normalize_selector_value(*evaluation.result_value);
  const auto raw_word = [](std::string_view spelling, const std::string& normalized) {
    double parsed = 0.0;
    return contains_hex_alpha(normalized) &&
           (lower_ascii(trim_ascii(std::string(spelling))).starts_with("0x") ||
            !parses_finite_number(normalized, parsed));
  };
  if (raw_word(original_value, before) != raw_word(*evaluation.result_value, after))
    return false;
  if (before == after)
    return true;
  // Ordinary nonnegative integer spellings may differ (1E3 versus 1000).
  // Do not extend this numeric equivalence to fractional or signed words:
  // their order and sign-fill can change addressing and observable data.
  double original = 0.0;
  double result = 0.0;
  return parses_finite_number(before, original) &&
         parses_finite_number(after, result) && original >= 0.0 &&
         std::trunc(original) == original && original == result;
}

bool indirect_writeback_preserves_literal_word(
    const IndirectAddressEvaluation& evaluation, std::string_view original_value) {
  if (!indirect_writeback_preserves_literal_value(evaluation, original_value))
    return false;
  // The selector model retains all eight raw nibbles, sign and order in
  // this no-shift family. Compare complete decoded words, never numbers.
  if (decode_addressed_decade(original_value))
    return evaluation.mutation == IndirectSelectorMutation::Stable &&
           evaluation.result_value && *evaluation.result_value == original_value;
  if (const auto raw = decode_raw_power10_seed(original_value)) {
    const auto after = evaluation.result_value ? decode_raw_power10_seed(*evaluation.result_value) : std::nullopt;
    return raw->exponent >= -3 && after && raw->canonical_word == after->canonical_word;
  }
  const std::string spelling = lower_ascii(trim_ascii(std::string(original_value)));
  if (spelling.starts_with("0x"))
    return false;
  const std::string normalized = normalize_selector_value(original_value);
  double ordinary = 0.0;
  if (!parses_finite_number(normalized, ordinary))
    return false;
  // Positive-order addressing right-aligns the integer mantissa to order 7.
  // Only an already full-width ordinary integer is a word fixed point.
  if (std::trunc(ordinary) == ordinary && std::fabs(ordinary) >= 10000000.0 &&
      std::fabs(ordinary) <= 99999999.0)
    return true;
  // The negative-order model explicitly preserves the complete scientific
  // word only in its no-shift/no-fill cases. Do not identify equal decimals
  // written in another order, nor infer preservation from a rounded value.
  static const std::regex scientific(R"(^-?[1-9](?:\.[0-9]{0,7})?e-[0-9]{1,2}$)");
  return std::regex_match(normalized, scientific) && evaluation.result_value &&
      normalized == normalize_selector_value(*evaluation.result_value);
}

std::optional<std::vector<int>> noncanonical_indirect_flow_entries(
    const std::optional<IndirectAddressEvaluation>& evaluation) {
  if (!evaluation.has_value() || evaluation->operation != IndirectOperationKind::Flow ||
      !evaluation->formal_address.has_value() ||
      !evaluation->actual_flow_target.has_value() ||
      evaluation->formal_address->actual != *evaluation->actual_flow_target) {
    return std::vector<int>{};
  }
  if (evaluation->formal_address->kind == FormalAddressKind::Official)
    return std::nullopt;
  return std::vector<int>{evaluation->formal_address->opcode};
}

std::optional<int> memory_target_from_transformed(std::string_view transformed) {
  const std::optional<TailPair> tail = transformed_tail_pair(transformed);
  if (!tail.has_value())
    return std::nullopt;
  return tail->tens == 0 ? k_memory_target_with_zero_tens.at(static_cast<std::size_t>(tail->ones))
                         : k_memory_target_with_nonzero_tens.at(static_cast<std::size_t>(tail->ones));
}

std::optional<SuperDarkIndirectTarget> super_dark_target(int formal_target,
                                                        AddressSpaceModel model) {
  const FormalAddressInfo info = formal_address_info(formal_target, model);
  if (info.kind != FormalAddressKind::SuperDark || !info.extra.has_value())
    return std::nullopt;
  return SuperDarkIndirectTarget{
      .formal = info.opcode,
      .entry_address = info.actual,
      .continuation_address = *info.extra,
  };
}

std::string indirect_selector_mutation_name(IndirectSelectorMutation mutation) {
  switch (mutation) {
    case IndirectSelectorMutation::PreDecrement:
      return "pre-decrement";
    case IndirectSelectorMutation::PreIncrement:
      return "pre-increment";
    case IndirectSelectorMutation::Stable:
      return "stable";
  }
  return "stable";
}

}  // namespace mkpro::core
