#include "mkpro/core/passes/hardware_representations.hpp"

#include "mkpro/core/parser.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core::passes {
namespace {

// A deliberately small exact sublanguage. No rounded intermediate, raw
// operation, extra variable, unknown call, division by zero or input can
// participate in a truth table. Eight digits also bound every int64 product.
using Word = std::int64_t;
std::optional<Word> eval(const Expression& e, const std::string& home, Word value) {
  if (e.kind == "identifier" && e.name == home) return value;
  if (e.kind == "number") {
    Word n = 0;
    const auto end = e.raw.data() + e.raw.size();
    const auto parsed = std::from_chars(e.raw.data(), end, n);
    if (parsed.ec == std::errc{} && parsed.ptr == end && n >= 0 && n <= 99999999) return n;
  }
  if (e.kind == "unary" && e.op == "-" && e.expr) {
    if (auto v = eval(*e.expr, home, value)) return -*v;
  }
  if (e.kind == "call" && e.args.size() == 1) {
    const auto v = eval(e.args.front(), home, value);
    if (!v) return {};
    if (e.callee == "abs") return *v < 0 ? -*v : *v;
    if (e.callee == "sign") return (*v > 0) - (*v < 0);
    if (e.callee == "int") return *v;
    if (e.callee == "sqr" && *v >= -9999 && *v <= 9999) return *v * *v;
  }
  if (e.kind != "binary" || !e.left || !e.right) return {};
  const auto a = eval(*e.left, home, value);
  const auto b = eval(*e.right, home, value);
  if (!a || !b) return {};
  Word result;
  if (e.op == "+") result = *a + *b;
  else if (e.op == "-") result = *a - *b;
  else if (e.op == "*") result = *a * *b;
  else if (e.op == "/" && *b && *a % *b == 0) result = *a / *b;
  else return {};
  if (result < -99999999 || result > 99999999) return {};
  return result;
}

std::optional<bool> compare(Word a, const std::string& op, Word b) {
  if (op == "==") return a == b;
  if (op == "!=") return a != b;
  if (op == "<") return a < b;
  if (op == ">") return a > b;
  if (op == "<=") return a <= b;
  if (op == ">=") return a >= b;
  return {};
}

struct Definition {
  V2Statement* statement;
  Expression expression;
};

struct Carrier {
  std::string name;
  std::vector<Definition> stores;
  std::vector<V2Predicate*> tests;

  bool collect(std::vector<V2Statement>& body) {
    for (auto& s : body) {
      // Shared match actions and foreign writes need a separate ownership
      // proof. Never mutate a subtree shared with a competing lowering.
      if (!s.cases.empty() || s.otherwise || !s.outputs.empty() ||
          !s.clobbers.empty() || !s.lines.empty() || s.kind == "v2_raw") return false;
      if (s.target == name) {
        if (!s.expr) return false;
        auto rhs = parse_expression(*s.expr, s.line);
        if (s.kind == "v2_update" && s.op &&
            (*s.op == "+=" || *s.op == "-=" || *s.op == "*=" || *s.op == "/=")) {
          // Model the read of the OLD carrier explicitly. A bare RHS is
          // not the value stored by a compound update.
          Expression self;
          self.kind = "identifier";
          self.name = name;
          Expression update;
          update.kind = "binary";
          update.op = s.op->substr(0, 1);
          update.left = std::make_shared<Expression>(std::move(self));
          update.right = std::make_shared<Expression>(std::move(rhs));
          rhs = std::move(update);
        } else if (s.kind != "v2_assign") {
          return false;
        }
        stores.push_back({&s, std::move(rhs)});
      }
      if (s.predicate && s.predicate->collection.empty() && !s.predicate->right.empty())
        tests.push_back(&*s.predicate);
      if (!collect(s.body) || !collect(s.then_body) || !collect(s.else_body)) return false;
    }
    return true;
  }

  void reduce(V2Program& program) {
    const auto field = std::find_if(program.state.begin(), program.state.end(),
        [&](const auto& f) { return f.name == name; });
    if (field == program.state.end() || field->bank || field->initial_stack ||
        !field->initial || !collect(program.body)) return;
    for (auto& rule : program.rules) {
      if (std::find(rule.params.begin(), rule.params.end(), name) != rule.params.end() ||
          !collect(rule.body)) return;
    }
    const auto initial = eval(parse_expression(*field->initial, field->line), "", 0);
    if (!initial || !*initial || stores.size() > 32U) return;

    // Close under every assignment, regardless of which branch executes it.
    // Include both polarities even for a flag that happens to start constant.
    std::set<Word> domain{*initial, -*initial};
    std::vector<Word> pending(domain.begin(), domain.end());
    while (!pending.empty()) {
      const auto x = pending.back();
      pending.pop_back();
      for (const auto& store : stores) {
        const auto next = eval(store.expression, name, x);
        if (!next || !*next) return;
        if (domain.insert(*next).second) pending.push_back(*next);
        if (domain.size() > 64U) return;
      }
    }

    for (auto* p : tests) {
      const auto a = parse_expression(p->left);
      const auto b = parse_expression(p->right);
      bool negative = true, positive = true;
      for (const auto x : domain) {
        const auto l = eval(a, name, x);
        const auto r = eval(b, name, x);
        const auto truth = l && r ? compare(*l, p->op, *r) : std::nullopt;
        if (!truth) { negative = positive = false; break; }
        negative &= *truth == (x < 0);
        positive &= *truth == (x > 0);
      }
      if (negative || positive) {
        p->left = name;
        p->op = negative ? "<" : ">=";
        p->right = "0";
      }
    }
    for (auto& store : stores) {
      // Only replace an assignment by an expression with the same value
      // on every reachable magnitude and both signs. Never turn *= into
      // a second multiplication by the folded value.
      const auto agrees = [&](auto projection) {
        return std::all_of(domain.begin(), domain.end(), [&](Word x) {
          return eval(store.expression, name, x) == projection(x);
        });
      };
      std::string replacement;
      if (agrees([](Word x) { return -x; })) replacement = "-" + name;
      else if (agrees([](Word x) { return x < 0 ? -x : x; }))
        replacement = "abs(" + name + ")";
      else if (agrees([](Word x) { return x > 0 ? -x : x; }))
        replacement = "-abs(" + name + ")";
      else continue;
      store.statement->kind = "v2_assign";
      store.statement->op.reset();
      store.statement->expr = std::move(replacement);
    }
  }
};

} // namespace

void reduce_sign_projections(V2Program& program, const std::vector<SignPackedStatePlan>& plans) {
  for (const auto& plan : plans) {
    // The existing sign packer owns field and bit assignment. This phase
    // consumes its numeric representation, never the source boolean name.
    try {
      Carrier{.name = plan.carrier, .stores = {}, .tests = {}}.reduce(program);
    } catch (const std::exception&) {
      // A predicate may belong to a domain-specific sublanguage. Keep the
      // generic packed operations when it cannot be parsed here.
      continue;
    }
  }
}

} // namespace mkpro::core::passes
