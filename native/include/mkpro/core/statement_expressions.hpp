#pragma once

#include "mkpro/core/ast.hpp"

namespace mkpro::core {

void visit_statements(auto& statements, const auto& visit) {
  const auto walk = [&](auto& statement, const auto& self) -> void {
    visit(statement);
    for (auto* body : {&statement.body, &statement.then_body, &statement.else_body}) {
      for (auto& child : *body)
        self(child, self);
    }
    for (auto& branch : statement.cases) {
      if (branch.action)
        self(*branch.action, self);
    }
    if (statement.otherwise)
      self(*statement.otherwise, self);
  };
  for (auto& statement : statements)
    walk(statement, walk);
}

// Visit just the current statement. Callers handle child scopes and control flow.
// Callers rewriting display text must also refresh the cached expression.
void visit_statement_expressions(auto& s, const auto& visit) {
  if (s.target)
    visit(*s.target, s.line);
  if (s.expr)
    visit(*s.expr, s.line);
  if (s.predicate) {
    auto& p = *s.predicate;
    for (auto* text : {&p.left, &p.right, &p.item, &p.collection})
      if (!text->empty())
        visit(*text, s.line);
  }
  for (auto& arg : s.args)
    visit(arg, s.line);
  for (auto& input : s.inputs)
    visit(input.expr, input.line);
  for (auto& output : s.outputs)
    visit(output.target, output.line);
  for (auto& branch : s.cases)
    for (auto& label : branch.values)
      visit(label, branch.line);
  if (s.items)
    for (auto& item : *s.items)
      if (item.kind == "source")
        visit(item.name, item.line);
}

void visit_expression_nodes(auto&& expression, const auto& visit) {
  visit(expression);
  for (auto* child : {&expression.index, &expression.expr, &expression.left, &expression.right})
    if (*child)
      visit_expression_nodes(**child, visit);
  for (auto& arg : expression.args)
    visit_expression_nodes(arg, visit);
}

// Function names, member names and quoted strings do not refer to variables.
void visit_variable_names(auto&& expression, const auto& visit) {
  visit_expression_nodes(expression, [&](auto& node) {
    if (node.kind == "identifier")
      visit(node.name);
    if (node.kind == "indexed")
      visit(node.base);
  });
}

} // namespace mkpro::core
