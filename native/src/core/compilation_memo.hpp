#pragma once

#include "mkpro/core/parser.hpp"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>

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

  // One exact input per search. Recursive compilations of other sources
  // bypass this table rather than evicting the parent's program.
  std::string source;
  std::map<std::tuple<bool, bool, bool>, ProgramAst> programs;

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

// A ProgramAst copy still shares operands and match actions. A lowering is
// free to edit either, so never expose those nodes from the stored parse.
inline void detach_candidate_nodes(Expression& expr) {
  for (auto* child : {&expr.index, &expr.expr, &expr.left, &expr.right}) {
    if (!*child) continue;
    *child = std::make_shared<Expression>(**child);
    detach_candidate_nodes(**child);
  }
  for (auto& arg : expr.args) detach_candidate_nodes(arg);
}

inline void detach_candidate_nodes(V2Statement& statement) {
  for (auto* body : {&statement.body, &statement.then_body, &statement.else_body})
    for (auto& child : *body) detach_candidate_nodes(child);
  if (statement.items)
    for (auto& item : *statement.items)
      if (item.expr) detach_candidate_nodes(*item.expr);
  const auto detach = [](V2StatementPtr& child) {
    if (!child) return;
    child = std::make_shared<V2Statement>(*child);
    detach_candidate_nodes(*child);
  };
  for (auto& branch : statement.cases) detach(branch.action);
  detach(statement.otherwise);
}

inline ProgramAst parse_candidate_program(const std::string& source, ParseOptions options = {}) {
  auto* memo = CompilationMemo::current();
  if (!memo || (!memo->programs.empty() && memo->source != source))
    return parse_program(source, options);

  // The binding deliberately requires every ParseOptions field. Checks on
  // bound (pre-lowering) source are not replayable and use parse_program.
  const auto [pairs, siblings, bitplanes] = options;
  const auto key = std::make_tuple(pairs, siblings, bitplanes);
  auto it = memo->programs.find(key);
  if (it == memo->programs.end()) {
    auto parsed = parse_program(source, options);
    if (memo->programs.empty()) memo->source = source;
    it = memo->programs.emplace(key, std::move(parsed)).first;
  }
  ProgramAst copy = it->second;
  for (auto& state : copy.states)
    for (auto& field : state.fields)
      if (field.initial) detach_candidate_nodes(*field.initial);
  if (copy.v2) {
    for (auto& statement : copy.v2->body) detach_candidate_nodes(statement);
    for (auto& rule : copy.v2->rules)
      for (auto& statement : rule.body) detach_candidate_nodes(statement);
  }
  return copy;
}

} // namespace mkpro::core::detail
