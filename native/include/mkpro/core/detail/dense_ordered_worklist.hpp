#pragma once

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mkpro::core::detail {

// A bounded set of ranks. Each upper level marks the nonempty words of
// the level below it. Insertion and minimum extraction need no per-key
// allocation, and can revisit ranks in any order.
class DenseOrderedWorklist {
 public:
  explicit DenseOrderedWorklist(std::size_t capacity) : capacity_(capacity) {
    for (auto size = capacity; size > 0;) {
      const auto words = size / 64U + (size % 64U != 0);
      levels_.emplace_back(words);
      if (words == 1U) break;
      size = words;
    }
  }

  bool empty() const noexcept { return first_word_ == no_word; }

  void insert(std::size_t rank) noexcept {
    assert(rank < capacity_);
    if (rank / 64U < first_word_) first_word_ = rank / 64U;
    for (auto& level : levels_) {
      const auto index = rank / 64U;
      auto& word = level[index];
      const bool occupied = word != 0;
      word |= std::uint64_t{1} << (rank % 64U);
      if (occupied) return;
      rank = index;
    }
  }

  std::size_t pop_min() noexcept {
    assert(!empty());
    auto index = first_word_;
    auto& bits = levels_.front()[index];
    const auto minimum = index * 64U + static_cast<std::size_t>(std::countr_zero(bits));
    bits &= bits - 1U;
    if (bits != 0) return minimum;

    // The old minimum has no occupied siblings to its left at any level.
    // Stop at the first remaining sibling, then descend just that subtree.
    first_word_ = no_word;
    for (std::size_t level = 1; level < levels_.size(); ++level) {
      auto& word = levels_[level][index / 64U];
      word &= ~(std::uint64_t{1} << (index % 64U));
      index /= 64U;
      if (word == 0) continue;
      for (auto depth = level; depth != 0; --depth)
        index = index * 64U + static_cast<std::size_t>(std::countr_zero(levels_[depth][index]));
      first_word_ = index;
      break;
    }
    return minimum;
  }

 private:
  static constexpr auto no_word = static_cast<std::size_t>(-1);
  std::size_t first_word_ = no_word;
  [[maybe_unused]] std::size_t capacity_;
  std::vector<std::vector<std::uint64_t>> levels_;
};

} // namespace mkpro::core::detail
