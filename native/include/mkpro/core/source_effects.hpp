#pragma once

#include "mkpro/core/ast.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace mkpro::core {

// Direct effects only. A call whose definition is not available here is
// separately visible to clients doing interprocedural analysis.
struct ExpressionEffects {
  bool keyboard = false;
  bool draw = false;
  bool indirect = false;
  bool unknown = false;
  bool non_reorderable_call = false;

  bool repeatable() const {
    return !keyboard && !draw && !unknown;
  }
  bool reorderable() const {
    return repeatable() && !non_reorderable_call;
  }
};

ExpressionEffects expression_effects(const Expression& expression);

// One source instruction, excluding child statements. Preserve duplicates
// for single-use proofs. A dynamic bank write is a may-write of each member,
// never a kill of the whole bank. Calls are recorded in evaluation order.
struct SourceAccess {
  std::vector<std::string> reads;
  std::vector<std::string> writes;
  std::vector<std::string> may_write;
  std::vector<std::string> calls;
  bool barrier = false;

  int read_count(const std::string& name) const;
  std::vector<std::string> live_uses() const;
  std::vector<std::string> definitions() const;
};

// Supplying a program resolves indirect accesses to physical bank members.
// Scalar-only queries still see every selector expression.
SourceAccess statement_access(const V2Statement& statement, const V2Program* program = nullptr);
SourceAccess expression_access(const Expression& expr, const V2Program* program = nullptr);
SourceAccess predicate_access(const V2Predicate& predicate, int line,
                              const V2Program* program = nullptr);
std::vector<std::string> indexed_state_storage_names(const V2Program& program,
                                                     const Expression& expression);
std::vector<std::string> storage_names_for_state_field(const V2StateField& field);

// For erasing a store a possible read wins over a write on another path.
// For motion even a possible write is a dependency.
enum class FirstAccess { None, Read, Write, MayWrite };
struct AccessQuery {
  const std::string& name;
  const V2Program* program = nullptr;
  const std::map<std::string, const V2Rule*>* rules = nullptr;
  std::set<std::string> active;

  FirstAccess first(const V2Statement& statement);
  FirstAccess first(const std::vector<V2Statement>& statements);
};

} // namespace mkpro::core
