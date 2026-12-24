#include "mkpro/core/flow_sensitive_call_domains.hpp"

#include "mkpro/core/parser.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core {
namespace {

// A decision tree over a single scalar. A missing child falls through to
// the next statement. No other reads, writes, calls or stops are allowed.
struct Decision {
  std::string op;
  int literal = 0;
  bool negated = false;
  std::vector<Decision> yes;
  std::vector<Decision> no;
};

struct DecisionTree {
  std::vector<Decision> body;
  int low = std::numeric_limits<int>::max();
  int high = std::numeric_limits<int>::min();
  int cells = 0;
  bool tests_sign_at_zero = false;
};

std::optional<int> exact_literal(const Expression& e) {
  if (e.kind == "unary" && e.op == "-" && e.expr) {
    const auto value = exact_literal(*e.expr);
    if (!value || *value == 0)
      return std::nullopt;
    return -*value;
  }
  if (e.kind != "number")
    return std::nullopt;
  const auto& text = e.raw.empty() ? e.text : e.raw;
  int value = 0;
  const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
      value < -99999999 || value > 99999999 || (value == 0 && text.starts_with("-")))
    return std::nullopt;
  return value;
}

bool parse_decisions(const std::vector<V2Statement>& block, const std::string& param,
                     DecisionTree& tree, std::vector<Decision>& out, bool& terminal) {
  for (const auto& stmt : block) {
    if (terminal)
      return false;
    Decision node;
    if (stmt.kind == "v2_return" && stmt.expr) {
      const auto n = exact_literal(parse_expression(*stmt.expr, stmt.line));
      if (!n)
        return false;
      node.literal = *n;
      tree.low = std::min(tree.low, *n);
      tree.high = std::max(tree.high, *n);
      tree.cells += 1 + static_cast<int>(std::to_string(*n).size());
      terminal = true;
    } else if (stmt.kind == "v2_if" && stmt.predicate &&
               stmt.predicate->kind == "v2_compare" && stmt.body.empty()) {
      auto a = parse_expression(stmt.predicate->left, stmt.line);
      auto b = parse_expression(stmt.predicate->right, stmt.line);
      node.op = stmt.predicate->op;
      if (b.kind == "identifier" && b.name == param) {
        std::swap(a, b);
        if (node.op == "<") node.op = ">";
        else if (node.op == ">") node.op = "<";
        else if (node.op == "<=") node.op = ">=";
        else if (node.op == ">=") node.op = "<=";
      }
      const auto n = exact_literal(b);
      if (a.kind != "identifier" || a.name != param || !n ||
          (node.op != "==" && node.op != "!=" && node.op != "<" && node.op != ">" &&
           node.op != "<=" && node.op != ">="))
        return false;
      node.literal = *n;
      node.negated = stmt.negated;
      tree.tests_sign_at_zero |= *n == 0 && node.op != "==" && node.op != "!=";
      tree.cells += *n == 0 ? 2 : 4;
      bool yes = false, no = false;
      if (!parse_decisions(stmt.then_body, param, tree, node.yes, yes) ||
          !parse_decisions(stmt.else_body, param, tree, node.no, no))
        return false;
      terminal = yes && no;
    } else {
      return false;
    }
    out.push_back(std::move(node));
  }
  return true;
}

std::optional<int> lookup(const std::vector<Decision>& nodes, int x) {
  for (const auto& node : nodes) {
    const int k = node.literal;
    if (node.op.empty())
      return k;
    const bool test = node.op == "==" ? x == k : node.op == "!=" ? x != k :
                      node.op == "<" ? x < k : node.op == ">" ? x > k :
                      node.op == "<=" ? x <= k : x >= k;
    if (const auto value = lookup(test != node.negated ? node.yes : node.no, x))
      return value;
  }
  return std::nullopt;
}

struct DecimalTable {
  int first;
  int width;
  int bias;
  std::string fraction;
  int cells;

  std::string read(const std::string& value) const {
    std::string shift = value;
    if (first != 0)
      shift = "(" + value + " - (" + std::to_string(first) + "))";
    if (width != 1)
      shift += " * " + std::to_string(width);
    const auto radix = "1" + std::string(static_cast<std::size_t>(width), '0');
    auto result = "int(frac(" + fraction + " * pow10(" + shift + ")) * " + radix + ")";
    if (bias != 0)
      result = "(" + result + (bias < 0 ? " - " : " + ") +
               std::to_string(bias < 0 ? -bias : bias) + ")";
    return result;
  }
};

std::optional<DecimalTable> pack(const DecisionTree& tree, const FlowSensitiveCallDomainProof& proof) {
  const auto& domain = proof.domain;
  if (!proof.valid || !proof.decimal_derivation_exact || !domain.valid() ||
      domain.minimum < -99999999 || domain.maximum > 99999999 ||
      domain.maximum <= domain.minimum || domain.maximum - domain.minimum >= 8 ||
      (tree.tests_sign_at_zero && !proof.zero_canonical_positive))
    return std::nullopt;
  const int first = static_cast<int>(domain.minimum);
  std::vector<int> values;
  for (int i = first; i <= static_cast<int>(domain.maximum); ++i) {
    const auto value = lookup(tree.body, i);
    if (!value)
      return std::nullopt;
    values.push_back(*value);
  }
  const auto [low, high] = std::minmax_element(values.begin(), values.end());
  if (*low == *high)
    return std::nullopt;
  // Shifting a word with at most eight digits by an integral power of ten
  // is exact. The fractional part discards only complete preceding groups;
  // multiplying by the radix brings just the selected group above the point.
  const int bias = *low > 0 && std::to_string(*high).size() == std::to_string(*high - *low).size()
                       ? 0 : *low;
  const auto width = std::to_string(*high - bias).size();
  if (width * values.size() > 8U)
    return std::nullopt;
  std::string digits;
  for (int value : values) {
    const auto slot = std::to_string(value - bias);
    digits.append(width - slot.size(), '0');
    digits += slot;
  }
  while (!digits.empty() && digits.back() == '0')
    digits.pop_back();
  // Count literal entry, even though a preloaded constant can be cheaper.
  const int cost = 1 + (first == 0 ? 0 : 1 + static_cast<int>(std::to_string(first).size())) +
                   (width == 1 ? 0 : 2) + 1 + 2 + static_cast<int>(digits.size()) + 2 +
                   static_cast<int>(width) + 1 + 2 +
                   (bias == 0 ? 0 : 1 + static_cast<int>(std::to_string(bias).size()));
  if (cost >= tree.cells + 2)
    return std::nullopt;
  return DecimalTable{first, static_cast<int>(width), bias, "0." + digits, cost};
}

// Substitute only direct scalar arguments. Each occurrence reads the same
// argument once. An unmatched site leaves the entire function unmodified.
void find_sites(std::vector<V2Statement>& block, const std::string& name, const DecimalTable& table,
                std::vector<std::pair<std::string*, std::string>>& rewrites) {
  for (auto& s : block) {
    if (s.expr && (s.kind == "v2_assign" || s.kind == "v2_update" || s.kind == "v2_return")) {
      const auto value = parse_expression(*s.expr, s.line);
      if (value.kind == "call" && value.callee == name && value.args.size() == 1U &&
          value.args.front().kind == "identifier")
        rewrites.emplace_back(&*s.expr, table.read(value.args.front().name));
    }
    find_sites(s.body, name, table, rewrites);
    find_sites(s.then_body, name, table, rewrites);
    find_sites(s.else_body, name, table, rewrites);
  }
}

} // namespace

int fold_finite_return_tables(V2Program& program, bool frames, FrameFieldDomains& fields) {
  std::map<std::string, DecisionTree> trees;
  std::map<std::string, ExactIntegralDomain> pure_results;
  std::vector<FlowSensitiveExpressionCallTarget> targets;
  for (const auto& rule : program.rules) {
    if (rule.params.size() != 1U || rule.body.empty() || !rule.body.front().is_if())
      continue;
    DecisionTree tree;
    bool terminal = false;
    if (!parse_decisions(rule.body, rule.params.front(), tree, tree.body, terminal) || !terminal)
      continue;
    pure_results.emplace(rule.name, ExactIntegralDomain{tree.low, tree.high, true});
    trees.emplace(rule.name, std::move(tree));
    targets.push_back({.proof_key = rule.name, .callee = rule.name});
  }
  if (frames) {
    for (const auto& field : program.state) {
      if (field.type != "counter" || field.bank || field.initial_stack)
        continue;
      for (const std::string name : {"frame", "at"}) {
        targets.push_back({.proof_key = name + ":" + field.name, .callee = name,
                           .argument_index = name == "frame" ? 1U : 0U,
                           .argument_name = field.name});
      }
    }
  }
  if (targets.empty())
    return 0;
  const auto proofs = prove_finite_expression_domains(program, targets, pure_results);
  int applied = 0;
  for (const auto& target : targets) {
    const auto& proof = proofs.at(target.proof_key);
    if (target.argument_name) {
      // Do not specialize a display to a single startup value. Only use
      // bounds that cover all observed sites and a nontrivial loop range.
      if (proof.valid && proof.decimal_derivation_exact &&
          (target.callee != "frame" || proof.zero_canonical_positive) &&
          proof.domain.minimum >= -99999999 &&
          proof.domain.maximum <= 99999999 && proof.domain.minimum < proof.domain.maximum)
        fields[{target.callee, *target.argument_name}] =
            {static_cast<int>(proof.domain.minimum), static_cast<int>(proof.domain.maximum)};
      continue;
    }
    const auto& tree = trees.at(target.callee);
    const auto table = pack(tree, proof);
    if (!table || table->cells * static_cast<long long>(proof.call_sites) >=
                      tree.cells + 2LL * proof.call_sites)
      continue;
    std::vector<std::pair<std::string*, std::string>> rewrites;
    find_sites(program.body, target.callee, *table, rewrites);
    for (auto& rule : program.rules)
      find_sites(rule.body, target.callee, *table, rewrites);
    if (rewrites.size() != static_cast<std::size_t>(proof.call_sites))
      continue;
    for (auto& [expr, replacement] : rewrites)
      *expr = std::move(replacement);
    ++applied;
  }
  return applied;
}

} // namespace mkpro::core
