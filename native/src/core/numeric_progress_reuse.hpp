#pragma once

#include "numeric_progress_screen.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace mkpro::core::detail {

// Private to the ordered progress solver. This is a key for the remaining
// transfer equations, NOT for building a CFG or validating a relocation.
// Lengths and presence tags are part of the key; hashes only select a shard.
struct ProgressTransferKey {
  std::vector<PreloadReport> preloads;
  std::string equations;

  // Unsigned base-128 is prefix free. Small ordinals and flags no longer
  // spend eight bytes apiece out of the replay key's fixed byte budget.
  template<class T>
  void put(T value) {
    auto bits = static_cast<std::uint64_t>(value);
    while (bits >= 0x80U) {
      equations.push_back(static_cast<char>((bits & 0x7fU) | 0x80U));
      bits >>= 7U;
    }
    equations.push_back(static_cast<char>(bits));
  }
  void word(const std::string& value) {
    put(value.size());
    equations.append(value);
  }
  void optional_word(const std::optional<std::string>& value) {
    put(value.has_value());
    if (value) word(*value);
  }
  bool operator==(const ProgressTransferKey&) const = default;
};

struct ProgressFixedPoint {
  std::size_t work = 0;
  ProgressStackRows stack;
  std::vector<std::optional<PostLayoutMemorySelectorFact>> selectors;
  // Dense command ordinals, not the physical positions in the producing layout.
  std::vector<std::pair<std::size_t, OrdinaryNumericRange>> ranges;
};

class ProgressReuse {
 public:
  virtual ~ProgressReuse() = default;
  virtual std::shared_ptr<const ProgressFixedPoint> find(const ProgressTransferKey&) = 0;
  virtual void publish(ProgressTransferKey, ProgressFixedPoint) = 0;
};

std::unique_ptr<ProgressReuse> make_progress_reuse();

} // namespace mkpro::core::detail
