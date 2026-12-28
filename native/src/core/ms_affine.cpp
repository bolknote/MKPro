#include "ms_affine.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace mkpro::core {
namespace {

bool exact_mantissa(std::int64_t scaled) {
  while (scaled && scaled % 10 == 0) scaled /= 10;
  return scaled >= -99999999 && scaled <= 99999999;
}

// Use integer arithmetic throughout. Even a terminating decimal is not
// sufficient: a displaced subtraction with order zero can substitute U
// for the surviving operand, and an order carry can signal an error.
std::optional<std::string> exact_bias(int origin, int weight, int factor, int scale) {
  std::int64_t unit = 1;
  for (std::size_t places = 0; places < 8; ++places, unit *= 10) {
    const auto magnitude = origin * unit;
    if (magnitude % weight != 0) continue;
    const auto bias = magnitude / weight;
    if (bias < 10 * unit || bias > 99999999) return std::nullopt;
    std::int64_t order_limit = 10 * unit;
    while (order_limit <= bias) order_limit *= 10;
    if (bias + 9 * unit >= order_limit) return std::nullopt;

    // Check both the displaced subtraction and every intermediate in
    // the factored expression, including a non-unit outer multiplier.
    for (int z = 0; z < 10; ++z) {
      const auto difference = bias + z * unit;
      const auto product = difference * factor;
      if (!exact_mantissa(difference) || !exact_mantissa(product)) return std::nullopt;
      for (int y = 0; y < 10; ++y) {
        const auto sum = product + y * unit;
        if (!exact_mantissa(sum) || !exact_mantissa(sum * scale) ||
            sum * scale != magnitude + (std::int64_t{weight} * z +
                                        std::int64_t{scale} * y) * unit)
          return std::nullopt;
      }
    }

    auto digits = std::to_string(bias);
    if (places) digits.insert(digits.size() - places, 1, '.');
    return "-" + digits;
  }
  return std::nullopt;
}

} // namespace

std::optional<MsAffine> plan_ms_affine(int origin, const std::array<int, 4>& weights) {
  if (origin <= 0 || origin > 99999999) return std::nullopt;
  MsAffine plan;
  int primary = 0;
  int secondary = 0;
  for (std::size_t slot = 0; slot < weights.size(); ++slot) {
    const int weight = weights[slot];
    if (!weight) continue;
    // The marker primitive preserves exactly one independent addend.
    if (weight < 0 || weight > 99999999 || secondary) return std::nullopt;
    if (weight > primary) {
      secondary = primary;
      plan.addend = plan.variable;
      primary = weight;
      plan.variable = static_cast<int>(slot);
    } else {
      secondary = weight;
      plan.addend = static_cast<int>(slot);
    }
  }
  plan.scale = std::max(secondary, 1);
  if (!primary || primary % plan.scale) return std::nullopt;
  plan.multiplier = -(primary / plan.scale);
  auto u = exact_bias(origin, primary, -plan.multiplier, plan.scale);
  if (!u) return std::nullopt;
  plan.u = std::move(*u);
  return plan;
}

static std::vector<std::string> charge_keys(const std::optional<std::string>& word) {
  // At phase 1 each key occupies three frames. The pause is additional.
  // Only the marker lives past setup; the transfer scratch is reusable.
  const auto tag = std::to_string(MsConstant::marker);
  const auto tmp = std::to_string(MsConstant::scratch);
  std::vector<std::string> keys;
  if (!word) keys.insert(keys.end(), {"X→П", tmp});
  keys.insert(keys.end(), {"Сx", "K", "-", "@12", "ВП", "K", "0", "X→П", tag, "Сx"});
  if (word) {
    const bool negative = word->starts_with('-');
    for (char digit : word->substr(negative ? 1U : 0U))
      keys.emplace_back(1, digit == '.' ? ',' : digit);
    if (negative) keys.emplace_back("/-/");
    keys.insert(keys.end(), {"X→П", tmp});
  }
  keys.insert(keys.end(), {"П→X", tag, "0", "П→X", tmp,
                           "В↑", "В↑", "В↑", "В↑", "В↑", "Сx"});
  return keys;
}

std::vector<std::string> MsConstant::startup_keys() const {
  return charge_keys(u);
}

std::vector<std::string> MsConstant::startup_keys_from_x() {
  return charge_keys(std::nullopt);
}

} // namespace mkpro::core
