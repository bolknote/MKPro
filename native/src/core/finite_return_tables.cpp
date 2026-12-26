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

// Small integer projections, costed including their register read. Keep
// their semantics beside the printer: max0 is NOT an ordinary lower bound.
struct Projection {
  enum Kind { Identity, Square, Scale, RawMax } kind;
  int digit = 0;

  int cells() const { return kind == Identity ? 1 : kind == Square ? 2 : 3; }

  std::int64_t evaluate(std::int64_t x) const {
    switch (kind) {
    case Square: return x * x;
    case Scale: return x * digit;
    case RawMax: return x == 0 ? 0 : std::max(x, static_cast<std::int64_t>(digit));
    case Identity: return x;
    }
    return x;
  }

  std::string read(const std::string& x) const {
    switch (kind) {
    case Square: return "sqr(" + x + ")";
    case Scale: return "(" + x + " * " + std::to_string(digit) + ")";
    case RawMax: return "max0(" + x + ", " + std::to_string(digit) + ")";
    case Identity: return x;
    }
    return x;
  }
};

struct ProjectionPair {
  Projection left;
  Projection right;
  bool subtract;

  std::string read(const std::string& x) const {
    return "(" + left.read(x) + (subtract ? " - " : " + ") + right.read(x) + ")";
  }
};

// A small, completely enumerated integer function can be cheaper than
// digit extraction. Search the instruction vocabulary, not source shapes:
// one-digit translations, a linear or squared argument, a positive decimal
// multiplier, truncation, and either orientation of the output translation.
struct ArithmeticMap {
  int shift;
  bool square;
  std::string factor;
  bool truncate;
  int bias;
  bool reflected;
  int cells;
  int loaded_cells;
  std::optional<ProjectionPair> pair = std::nullopt;

  std::string read(const std::string& argument) const {
    auto add = [](std::string x, int n) {
      if (n == 0)
        return x;
      return "(" + x + (n > 0 ? " + " : " - ") + std::to_string(n > 0 ? n : -n) + ")";
    };
    auto x = pair ? pair->read(argument) : add(argument, shift);
    if (square)
      x = "sqr(" + x + ")";
    if (factor != "1")
      x = "(" + x + " * " + factor + ")";
    if (truncate)
      x = "int(" + x + ")";
    if (!reflected)
      return add(x, bias);
    if (bias > 0)
      return "(" + std::to_string(bias) + " - " + x + ")";
    return "(-" + add(x, -bias) + ")";
  }
};

std::string decimal_multiplier(std::int64_t n, std::size_t places) {
  auto digits = std::to_string(n);
  if (places > 0) {
    if (digits.size() <= places)
      digits.insert(0, places + 1 - digits.size(), '0');
    digits.insert(digits.size() - places, ".");
  }
  return digits;
}

// Solve y = bias +/- (f(x) +/- g(x)). The first row fixes the bias;
// every other row, including any holes in the reachable set, must agree.
// No host rounding, implicit truncation, or translated-zero convention.
void fit_projection_pairs(int first, const std::vector<int>& values, bool raw_max,
                          std::optional<ArithmeticMap>& best) {
  constexpr std::int64_t limit = 99999999;
  if (values.empty() || std::find(values.begin(), values.end(), 0) != values.end())
    return; // A literal zero also requires a proof of its physical sign.
  const auto last = first + static_cast<std::int64_t>(values.size()) - 1;
  std::vector<Projection> terms;
  // Prefer the expensive operand first on a commutative tie: the other
  // operand is then less likely to displace it from the calculator stack.
  for (int digit = 1; digit <= 9; ++digit) {
    if (raw_max && first >= 0)
      terms.push_back({Projection::RawMax, digit});
    if (digit > 1)
      terms.push_back({Projection::Scale, digit});
  }
  if (first >= -9999 && last <= 9999)
    terms.push_back({Projection::Square});
  terms.push_back({Projection::Identity});
  for (const auto& left : terms) {
    for (const auto& right : terms) {
      const int body = left.cells() + right.cells() + 1;
      if (best && body >= best->loaded_cells)
        continue;
      for (const bool subtract : {false, true}) {
        if (!subtract && left.cells() < right.cells())
          continue;
        for (const bool reflected : {false, true}) {
          std::int64_t bias = 0;
          bool valid = true;
          for (std::size_t i = 0; i < values.size(); ++i) {
            const auto x = first + static_cast<std::int64_t>(i);
            const auto a = left.evaluate(x);
            const auto b = right.evaluate(x);
            const auto value = subtract ? a - b : a + b;
            const auto offset = reflected ? values[i] + value : values[i] - value;
            if (i == 0)
              bias = offset;
            if (a < -limit || a > limit || b < -limit || b > limit ||
                value < -limit || value > limit || offset != bias || bias < -9 || bias > 9) {
              valid = false;
              break;
            }
          }
          if (!valid)
            continue;
          const int cells = body + (bias == 0 ? 0 : 2) + (reflected && bias <= 0 ? 1 : 0);
          if (!best || cells < best->loaded_cells ||
              (cells == best->loaded_cells && cells < best->cells))
            best = ArithmeticMap{0, false, "1", false, static_cast<int>(bias), reflected,
                                 cells, cells, ProjectionPair{left, right, subtract}};
        }
      }
    }
  }
}

std::optional<ArithmeticMap> fit_arithmetic(int first, const std::vector<int>& values, bool raw_max) {
  constexpr std::int64_t limit = 99999999;
  std::optional<ArithmeticMap> best;
  const bool zero = std::find(values.begin(), values.end(), 0) != values.end();
  for (const bool square : {false, true}) {
    for (int shift = -9; shift <= 9; ++shift) {
      // Only nonnegative products: truncation is floor. Check the
      // addition and square *before* using the decimal product bound.
      std::vector<std::int64_t> inputs;
      for (std::size_t i = 0; i < values.size(); ++i) {
        const auto x = first + static_cast<std::int64_t>(i) + shift;
        if (square ? (x < -9999 || x > 9999) : (x < 0 || x > limit))
          break;
        inputs.push_back(square ? x * x : x);
      }
      if (inputs.size() != values.size())
        continue;
      for (const bool reflected : {false, true}) {
        for (int bias = -9; bias <= 9; ++bias) {
          // A returned literal zero must be canonical. Only cancellation
          // of equal positive values is certified for this spelling.
          if (zero && (reflected ? bias <= 0 : bias >= 0))
            continue;
          std::int64_t scale = 1;
          for (std::size_t places = 0; places <= 7; ++places, scale *= 10) {
            // For a fixed scale S, every row imposes
            // y*S <= input*M < (y+1)*S. Intersect the integer intervals
            // for M, also requiring input*M to fit the ROM mantissa.
            std::int64_t lo = 1, hi = limit;
            for (std::size_t i = 0; i < inputs.size(); ++i) {
              const auto x = inputs[i];
              const auto y = reflected ? bias - values[i] : values[i] - bias;
              if (y < 0 || (x == 0 && y != 0)) {
                hi = 0;
                break;
              }
              if (x == 0)
                continue;
              lo = std::max(lo, (y * scale + x - 1) / x);
              hi = std::min(hi, std::min(limit, (y + 1) * scale - 1) / x);
              if (lo > hi)
                break;
            }
            if (lo > hi)
              continue;
            const auto factor = decimal_multiplier(lo, places);
            const int output = (bias == 0 ? 0 : 2) + (reflected && bias <= 0 ? 1 : 0);
            const int fixed = 1 + (shift == 0 ? 0 : 2) + (square ? 1 : 0) +
                              (places == 0 ? 0 : 1) + output;
            const int loaded = fixed + (factor == "1" ? 0 : 2);
            const int cells = fixed + (factor == "1" ? 0 : 1 + static_cast<int>(factor.size()));
            if (!best || loaded < best->loaded_cells ||
                (loaded == best->loaded_cells && cells < best->cells))
              best = ArithmeticMap{shift, square, factor, places != 0, bias, reflected, cells, loaded};
            // More fractional places cannot make this translation cheaper.
            break;
          }
        }
      }
    }
  }
  fit_projection_pairs(first, values, raw_max, best);
  return best;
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

std::optional<std::vector<int>> enumerate(const DecisionTree& tree,
                                          const FlowSensitiveCallDomainProof& proof) {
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
  return values;
}

std::optional<DecimalTable> pack(const DecisionTree& tree, int first,
                                 const std::vector<int>& values) {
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

// Only direct scalar arguments can be reread by a second projection.
// An unmatched site leaves the entire function unmodified.
template <typename Encoding>
void find_sites(std::vector<V2Statement>& block, const std::string& name, const Encoding& table,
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

int fold_finite_return_tables(V2Program& program, bool frames, FrameFieldDomains& fields,
                              FiniteReturnPlan* alternatives) {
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
  // Both representations preserve every scalar result. Keep the proofs
  // from before substitution: the general interval analyzer need not
  // reverse-engineer integer ranges from a lowered decimal expression.
  const bool search = alternatives && !trees.empty() &&
      std::none_of(program.rules.begin(), program.rules.end(), [](const auto& rule) {
        return rule.name == "sqr" || rule.name == "int";
      });
  const bool raw_max = search && std::none_of(program.rules.begin(), program.rules.end(),
      [](const auto& rule) { return rule.name == "max0"; });
  if (search)
    alternatives->input_sites = prove_scalar_site_domains(program, pure_results);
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
    const auto values = enumerate(tree, proof);
    if (!values)
      continue;
    const auto first = static_cast<int>(proof.domain.minimum);
    const auto table = pack(tree, first, *values);
    const auto arithmetic = search ? fit_arithmetic(first, *values, raw_max) : std::nullopt;
    // Compare both literal-entry cost and a fully preloaded estimate.
    // The ordinary candidate remains available for final layout selection.
    const bool use_arithmetic = arithmetic && (!table ||
        (arithmetic->cells <= table->cells &&
         arithmetic->loaded_cells < 7 + (first == 0 ? 0 : 2) +
                                        (table->width == 1 ? 0 : 2) +
                                        (table->bias == 0 ? 0 : 2)));
    if (!use_arithmetic && !table)
      continue;
    const int cost = use_arithmetic ? arithmetic->cells : table->cells;
    if (cost * static_cast<long long>(proof.call_sites) >= tree.cells + 2LL * proof.call_sites)
      continue;
    std::vector<std::pair<std::string*, std::string>> rewrites;
    const auto collect = [&](const auto& encoding) {
      find_sites(program.body, target.callee, encoding, rewrites);
      for (auto& rule : program.rules)
        find_sites(rule.body, target.callee, encoding, rewrites);
    };
    if (use_arithmetic)
      collect(*arithmetic);
    else
      collect(*table);
    if (rewrites.size() != static_cast<std::size_t>(proof.call_sites))
      continue;
    for (auto& [expr, replacement] : rewrites)
      *expr = std::move(replacement);
    if (use_arithmetic)
      ++alternatives->synthesized;
    else
      ++applied;
  }
  return applied;
}

} // namespace mkpro::core
