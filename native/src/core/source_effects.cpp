#include "mkpro/core/source_effects.hpp"

#include "compilation_memo.hpp"
#include "mkpro/core/emit/lowering/expr.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/statement_expressions.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <string_view>

namespace mkpro::core {

namespace {

using Names = std::vector<std::string>;

Names unique_union(const Names& first, const Names& second) {
  std::set<std::string> result(first.begin(), first.end());
  result.insert(second.begin(), second.end());
  return {result.begin(), result.end()};
}

struct AccessBuilder {
  const V2Program* program;
  SourceAccess result;

  Names elements(const Expression& e) {
    if (!program)
      return {};
    auto aliases = indexed_state_storage_names(*program, e);
    if (!aliases.empty())
      return aliases;
    result.barrier = true;
    return {};
  }

  void read(const Expression& e) {
    if (e.kind == "identifier")
      result.reads.push_back(e.name);
    for (const auto* part : {&e.index, &e.expr, &e.left, &e.right})
      if (*part)
        read(**part);
    if (e.kind == "indexed") {
      const auto aliases = elements(e);
      result.reads.insert(result.reads.end(), aliases.begin(), aliases.end());
    }
    for (const auto& arg : e.args)
      read(arg);
    if (e.kind == "call")
      result.calls.push_back(e.callee);
  }

  void read_text(const std::string& text, int line) {
    if (text.empty())
      return;
    if (const auto tree = detail::try_parse_expression(text, line))
      read(*tree);
    else
      result.barrier = true;
  }

  void predicate(const V2Predicate& p, int line) {
    for (const auto* part : {&p.left, &p.right, &p.item, &p.collection})
      read_text(*part, line);
  }

  void write(const std::string& text, int line, bool update) {
    const auto target = detail::try_parse_expression(text, line);
    if (!target || (target->kind != "identifier" && target->kind != "indexed")) {
      result.barrier = true;
      return;
    }
    if (target->index)
      read(*target->index); // evaluated once, before the RHS, even in +=
    const auto names = target->kind == "identifier" ? Names{target->name} : elements(*target);
    auto& defs = names.size() == 1 ? result.writes : result.may_write;
    defs.insert(defs.end(), names.begin(), names.end());
    if (update)
      result.reads.insert(result.reads.end(), names.begin(), names.end());
  }

  void local(const V2Statement& s) {
    if (s.target) {
      if (s.kind == "v2_assign" || s.kind == "v2_update" || s.kind == "v2_read")
        write(*s.target, s.line, s.kind == "v2_update");
      else
        read_text(*s.target, s.line);
    }
    if (s.expr)
      read_text(*s.expr, s.line);
    if (s.predicate)
      predicate(*s.predicate, s.line);
    for (const auto& arg : s.args)
      read_text(arg, s.line);
    if (s.kind == "v2_invoke" && s.name)
      result.calls.push_back(*s.name);
    if (s.items)
      for (const auto& item : *s.items) {
        if (item.expr)
          read(*item.expr);
        else if (item.kind == "source" && !item.name.empty())
          result.reads.push_back(item.name);
      }
    for (const auto& branch : s.cases)
      for (const auto& label : branch.values)
        read_text(label, branch.line);
    if (s.kind == "v2_raw") {
      result.barrier = true;
      for (const auto& input : s.inputs)
        read_text(input.expr, input.line);
      for (const auto& output : s.outputs)
        write(output.target, output.line, false);
      result.may_write.insert(result.may_write.end(), s.clobbers.begin(), s.clobbers.end());
    }
  }
};

} // namespace

std::vector<std::string> storage_names_for_state_field(const V2StateField& field) {
  if (!field.bank)
    return {field.name};
  Names names;
  for (int i = field.bank->min; i <= field.bank->max; ++i)
    names.push_back(state_bank_element_name(field, i));
  return names;
}

static const V2StateField* state_bank_field_for_expression(const V2Program& program,
                                                           const Expression& expression) {
  if (expression.kind != "indexed")
    return nullptr;
  const std::string key = bank_member_key(expression.base, expression.field);
  const auto field_it =
      std::find_if(program.state.begin(), program.state.end(), [&](const V2StateField& field) {
        return field.bank.has_value() && state_bank_key(field) == key;
      });
  return field_it == program.state.end() ? nullptr : &*field_it;
}

std::vector<std::string> indexed_state_storage_names(const V2Program& program,
                                                     const Expression& expression) {
  const V2StateField* field = state_bank_field_for_expression(program, expression);
  if (field == nullptr || expression.index == nullptr)
    return {};
  if (const std::optional<int> index = numeric_index_value(*expression.index)) {
    if (*index < field->bank->min || *index > field->bank->max)
      return {};
    return {state_bank_element_name(*field, *index)};
  }
  return storage_names_for_state_field(*field);
}

ExpressionEffects expression_effects(const Expression& expression) {
  static const std::set<std::string_view> reorderable = {
      "abs",          "acos", "asin",     "atg",   "bit_and", "bit_not", "bit_or",
      "bit_xor",      "cos",  "digit_at", "e",     "eq_any",  "exp",     "frac",
      "int",          "inv",  "lg",       "ln",    "max",     "min",     "near_any",
      "packed_digit", "pi",   "pow",      "pow10", "max0",    "min0",    "sign",
      "sin",          "sqr",  "sqrt",     "sum",   "tg"};
  ExpressionEffects effects;
  visit_expression_nodes(expression, [&](const Expression& e) {
    if (e.kind == "call") {
      auto name = e.callee;
      std::transform(name.begin(), name.end(), name.begin(),
                     [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
      effects.draw |= name == "random";
      effects.keyboard |= name == "entered" || name == "read";
      effects.non_reorderable_call |= !reorderable.contains(name);
      // Only a known primitive is repeatable without a callee proof.
      // A function with a pure-looking argument can still mutate state.
      if (!reorderable.contains(name) && name != "random" && name != "read" && name != "entered" &&
          !emit::calculator_builtin_arity(name) && !emit::packed_grid_macro_arity(name) &&
          !emit::is_grid_norm_name(name) && name != "line_count" && name != "neighbor_count" &&
          name != "cell_at")
        effects.unknown = true;
    } else if (e.kind == "indexed") {
      effects.indirect = true;
      effects.unknown |= !e.index;
    } else if (e.kind == "binary") {
      effects.unknown |= !e.left || !e.right;
    } else if (e.kind == "unary") {
      effects.unknown |= !e.expr;
    } else if (e.kind != "identifier" && e.kind != "number" && e.kind != "string") {
      effects.unknown = true;
    }
  });
  return effects;
}

int SourceAccess::read_count(const std::string& name) const {
  return static_cast<int>(std::count(reads.begin(), reads.end(), name));
}

Names SourceAccess::live_uses() const {
  // Retain every unselected value across a possible overwrite.
  return unique_union(reads, may_write);
}

Names SourceAccess::definitions() const {
  return unique_union(writes, may_write);
}

SourceAccess statement_access(const V2Statement& statement, const V2Program* program) {
  AccessBuilder access{program, {}};
  access.local(statement);
  return std::move(access.result);
}

SourceAccess expression_access(const Expression& expression, const V2Program* program) {
  AccessBuilder access{program, {}};
  access.read(expression);
  return std::move(access.result);
}

SourceAccess predicate_access(const V2Predicate& predicate, int line, const V2Program* program) {
  AccessBuilder access{program, {}};
  access.predicate(predicate, line);
  return std::move(access.result);
}

FirstAccess AccessQuery::first(const std::vector<V2Statement>& statements) {
  FirstAccess result = FirstAccess::None;
  for (const auto& stmt : statements) {
    const auto value = first(stmt);
    if (value == FirstAccess::Read || value == FirstAccess::Write)
      return value;
    if (value == FirstAccess::MayWrite)
      result = value;
  }
  return result;
}

FirstAccess AccessQuery::first(const V2Statement& stmt) {
  const auto access = statement_access(stmt, program);
  if (access.read_count(name) || (access.barrier && stmt.kind != "v2_raw"))
    return FirstAccess::Read;
  bool writes = std::ranges::find(access.may_write, name) != access.may_write.end();
  for (const auto& call : access.calls) {
    if (!rules)
      break;
    const auto it = rules->find(call);
    if (it == rules->end() || !it->second)
      continue;
    // Arguments are read by the caller. Conservatively retain an incoming
    // value through recursion or an unresolved parameter binding.
    if (!active.insert(call).second)
      return FirstAccess::Read;
    const auto& params = it->second->params;
    const auto effect = std::ranges::find(params, name) != params.end() ? FirstAccess::Read
                                                                        : first(it->second->body);
    active.erase(call);
    if (effect == FirstAccess::Read)
      return effect;
    if (effect == FirstAccess::Write && stmt.kind == "v2_invoke" && stmt.name == call)
      return effect;
    writes |= effect != FirstAccess::None;
  }
  if (std::ranges::find(access.writes, name) != access.writes.end())
    return FirstAccess::Write;
  // Loop bodies and short-circuit operands may be skipped. Only complete
  // alternatives can unconditionally kill the old value.
  const auto join = [&](FirstAccess path) {
    writes |= path != FirstAccess::None;
    return path == FirstAccess::Read;
  };
  if (join(first(stmt.body)))
    return FirstAccess::Read;
  const auto yes = first(stmt.then_body);
  const auto no = first(stmt.else_body);
  if (join(yes) || join(no))
    return FirstAccess::Read;
  if ((stmt.kind == "v2_if" || stmt.has_logical_condition()) && stmt.kind != "v2_logical_while" &&
      yes == FirstAccess::Write && no == FirstAccess::Write)
    return FirstAccess::Write;
  bool all_write = !stmt.cases.empty() && stmt.otherwise;
  for (const auto& branch : stmt.cases) {
    const auto path = branch.action ? first(*branch.action) : FirstAccess::None;
    if (join(path))
      return FirstAccess::Read;
    all_write &= path == FirstAccess::Write;
  }
  if (stmt.otherwise) {
    const auto path = first(*stmt.otherwise);
    if (join(path))
      return FirstAccess::Read;
    if (all_write && path == FirstAccess::Write)
      return FirstAccess::Write;
  }
  return writes ? FirstAccess::MayWrite : FirstAccess::None;
}

} // namespace mkpro::core
