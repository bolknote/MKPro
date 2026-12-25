#pragma once

#include "mkpro/core/parser.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

namespace mkpro::core::detail {

// A layout search can recursively enter another profile or lowering. Share
// syntax and catalog lookups within that search, never between compilations.
// Worker threads have their own scope; there is no shared mutable table.
class CompilationMemo {
 public:
  CompilationMemo() {
    if (!active_)
      active_ = this;
  }
  ~CompilationMemo() {
    if (active_ == this)
      active_ = nullptr;
  }
  CompilationMemo(const CompilationMemo&) = delete;
  CompilationMemo& operator=(const CompilationMemo&) = delete;

  static CompilationMemo* current() { return active_; }

  using Tree = std::shared_ptr<const Expression>;
  std::unordered_map<std::string, Tree> expressions;
  std::unordered_map<std::string, std::optional<int>> reference_spans;

  void remember(const std::string& text, const Tree& tree) {
    // Admission limits only: never evict a tree while a visitor is using it.
    if (expressions.size() < 4096 && text.size() <= remaining_text_ &&
        expressions.emplace(text, tree).second)
      remaining_text_ -= text.size();
  }

 private:
  inline static thread_local CompilationMemo* active_ = nullptr;
  std::size_t remaining_text_ = 256 * 1024;
};

// For read-only visitors of optional fields, not for rewriting. A null tree
// means absent or invalid; callers must retain their conservative fallback.
CompilationMemo::Tree try_parse_expression(const std::string& text, int line);

} // namespace mkpro::core::detail
