#pragma once

#include "mkpro/core/parser.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core::detail {

inline std::optional<bool> integer_relation(int a, const std::string& op, int b) {
  if (op == "==") return a == b;
  if (op == "!=") return a != b;
  if (op == "<") return a < b;
  if (op == ">") return a > b;
  if (op == "<=") return a <= b;
  if (op == ">=") return a >= b;
  return std::nullopt;
}

// A finite proof, not sample execution. Check every operand in the
// digitwise over-approximation at each argument the new code will pass.
// Only total, closed integer expressions are admissible: no state reads,
// calls to other rules, rounding, side effects or resumable errors.
class FiniteUpdateProof {
 public:
  using Args = std::array<int, 2>;

  explicit FiniteUpdateProof(const V2Rule& fn) : fn_(fn) {
    if (fn.params.size() == 2)
      root_ = block(fn.body, missing);
  }

  bool check(std::size_t state, int envelope, int argument, bool identity) const {
    if (!valid_ || root_ == missing || state >= 2 || envelope < 0 || envelope > 99999999)
      return false;
    int count = 1;
    for (int n = envelope; n; n /= 10) {
      count *= 1 + n % 10;
      if (count > 4096)
        return false;
    }
    for (int i = 0; i < count; ++i) {
      int input = 0;
      int place = 1;
      int index = i;
      for (int n = envelope; n; n /= 10, place *= 10) {
        const int radix = 1 + n % 10;
        input += index % radix * place;
        index /= radix;
      }
      Args args{};
      args[state] = input;
      args[1 - state] = argument;
      const auto result = execute(args);
      if (!result || (identity && *result != input))
        return false;
    }
    return true;
  }

 private:
  static constexpr std::size_t missing = static_cast<std::size_t>(-1);
  struct Node {
    Expression left;
    Expression right;
    std::string op;
    std::size_t yes = missing;
    std::size_t no = missing;
  };
  const V2Rule& fn_;
  std::vector<Node> nodes_;
  bool valid_ = true;
  std::size_t root_ = missing;

  std::size_t block(const std::vector<V2Statement>& body, std::size_t next) {
    for (auto it = body.rbegin(); it != body.rend(); ++it) {
      const auto& st = *it;
      Node node;
      if (st.kind == "v2_return" && st.expr) {
        node.left = parse_expression(*st.expr, st.line);
      } else if (st.kind == "v2_if" && st.predicate &&
                 st.predicate->kind == "v2_compare" && st.body.empty()) {
        node.op = st.predicate->op;
        node.left = parse_expression(st.predicate->left, st.line);
        node.right = parse_expression(st.predicate->right, st.line);
        node.yes = block(st.then_body, next);
        node.no = block(st.else_body, next);
        if (st.negated)
          std::swap(node.yes, node.no);
      } else {
        valid_ = false;
        return missing;
      }
      next = nodes_.size();
      nodes_.push_back(std::move(node));
    }
    return next;
  }

  static std::optional<int> exact(std::int64_t n) {
    if (n < -99999999 || n > 99999999)
      return std::nullopt;
    return static_cast<int>(n);
  }

  std::optional<int> eval(const Expression& e, const Args& args) const {
    if (e.kind == "identifier") {
      for (std::size_t i = 0; i < args.size(); ++i)
        if (fn_.params[i] == e.name)
          return args[i];
      return std::nullopt;
    }
    if (e.kind == "number") {
      int n = 0;
      const auto end = e.raw.data() + e.raw.size();
      const auto parsed = std::from_chars(e.raw.data(), end, n);
      if (parsed.ec == std::errc{} && parsed.ptr == end)
        return exact(n);
      return std::nullopt;
    }
    if (e.kind == "unary" && e.op == "-" && e.expr) {
      if (const auto a = eval(*e.expr, args))
        return -*a;
    }
    if (e.kind == "binary" && e.left && e.right) {
      const auto a = eval(*e.left, args);
      const auto b = eval(*e.right, args);
      if (!a || !b)
        return std::nullopt;
      if (e.op == "+") return exact(*a + *b);
      if (e.op == "-") return exact(*a - *b);
      if (e.op == "*") return exact(static_cast<std::int64_t>(*a) * *b);
    }
    if (e.kind != "call" || e.args.empty())
      return std::nullopt;
    const auto& first = e.args.front();
    if (e.args.size() == 1 && (e.callee == "int" || e.callee == "trunc") &&
        first.kind == "call" && first.callee == "lg" && first.args.size() == 1) {
      const auto n = eval(first.args.front(), args);
      // The same domain as the decimal envelope: keep a full guard digit
      // between the largest admissible integer and the next decade.
      if (!n || *n <= 0 || *n >= 1000000)
        return std::nullopt;
      int order = 0;
      for (int v = *n; v >= 10; v /= 10)
        ++order;
      return order;
    }
    const auto a = eval(first, args);
    if (!a)
      return std::nullopt;
    if (e.args.size() == 1) {
      if (e.callee == "abs") return std::abs(*a);
      if (e.callee == "int" || e.callee == "trunc") return a;
    }
    const bool read = e.callee == "digit_at" && e.args.size() == 2;
    const bool write = e.callee == "digit_set" && e.args.size() == 3;
    if ((!read && !write) || *a < 0)
      return std::nullopt;
    const auto index = eval(e.args[1], args);
    if (!index || *index < 1 || *index > 8)
      return std::nullopt;
    int place = 1;
    for (int i = 1; i < *index; ++i)
      place *= 10;
    const int old = *a / place % 10;
    if (read)
      return old;
    const auto digit = eval(e.args[2], args);
    if (!digit || *digit < 0 || *digit > 9)
      return std::nullopt;
    return exact(*a + (*digit - old) * place);
  }

  std::optional<int> execute(const Args& args) const {
    auto pc = root_;
    while (pc != missing) {
      const auto& node = nodes_[pc];
      const auto a = eval(node.left, args);
      if (!a || node.op.empty())
        return a;
      const auto b = eval(node.right, args);
      if (!b)
        return std::nullopt;
      const auto test = integer_relation(*a, node.op, *b);
      if (!test)
        return std::nullopt;
      pc = *test ? node.yes : node.no;
    }
    return std::nullopt;
  }
};

// Pointwise arithmetic on the three signs of the guard. Missing edges can
// only be filled by a proved identity. Calculations may reuse a previous
// argument instead of keeping the sign live across every call.
using SignValues = std::array<int, 3>;
using SignInputs = std::array<std::optional<int>, 3>;

enum class ArgumentOp { Input, Add, Subtract, Complement, Scale, Absolute, Constant };
struct ArgumentRecipe {
  ArgumentOp op;
  int digit;
  SignValues values;
  int cells(bool load) const {
    if (op == ArgumentOp::Constant) return 1;
    if (op == ArgumentOp::Input) return load ? 1 : 0;
    if (op == ArgumentOp::Absolute) return load ? 2 : 1;
    if (op == ArgumentOp::Complement) return 3;
    return load ? 3 : 2;
  }
};

inline std::vector<ArgumentRecipe> argument_recipes(const SignValues& input) {
  std::vector<ArgumentRecipe> result;
  const auto add = [&](ArgumentOp op, int digit, auto transform) {
    SignValues out{};
    for (std::size_t i = 0; i < out.size(); ++i)
      out[i] = transform(input[i]);
    result.push_back({op, digit, out});
  };
  add(ArgumentOp::Input, 0, [](int x) { return x; });
  add(ArgumentOp::Absolute, 0, [](int x) { return std::abs(x); });
  for (int d = 0; d <= 9; ++d) {
    add(ArgumentOp::Add, d, [d](int x) { return x + d; });
    add(ArgumentOp::Subtract, d, [d](int x) { return x - d; });
    add(ArgumentOp::Complement, d, [d](int x) { return d - x; });
    add(ArgumentOp::Scale, d, [d](int x) { return x * d; });
    add(ArgumentOp::Constant, d, [d](int) { return d; });
  }
  return result;
}

struct SignedUpdate {
  std::string target;
  const V2Rule* rule = nullptr;
  std::size_t state_arg = 0;
  int line = 0;
  SignInputs inputs{};
};

struct SignedSchedule {
  int cells = 0;
  std::vector<std::pair<std::size_t, ArgumentRecipe>> order;
};

inline SignedSchedule schedule_signed_updates(const std::vector<SignedUpdate>& updates,
                                              const std::map<std::string, int>& bounds) {
  std::vector<FiniteUpdateProof> proofs;
  for (const auto& action : updates) {
    if (!bounds.contains(action.target))
      return {};
    proofs.emplace_back(*action.rule);
  }
  std::vector<std::map<std::pair<int, bool>, bool>> proved(updates.size());
  const auto accepts = [&](std::size_t which, const ArgumentRecipe& recipe) {
    const auto& action = updates[which];
    for (std::size_t i = 0; i < action.inputs.size(); ++i)
      if (action.inputs[i] && *action.inputs[i] != recipe.values[i])
        return false;
    for (std::size_t i = 0; i < action.inputs.size(); ++i) {
      const int arg = recipe.values[i];
      const bool identity = !action.inputs[i];
      auto [it, fresh] = proved[which].try_emplace({arg, identity}, false);
      if (fresh)
        it->second = proofs[which].check(action.state_arg, bounds.at(action.target), arg, identity);
      if (!it->second)
        return false;
    }
    return true;
  };
  SignedSchedule best;
  const auto seeds = argument_recipes({-1, 0, 1});
  for (std::size_t first = 0; first < updates.size(); ++first) {
    for (const auto& seed : seeds) {
      if (!accepts(first, seed))
        continue;
      SignedSchedule candidate;
      candidate.order.emplace_back(first, seed);
      candidate.cells = seed.cells(false);
      const auto successors = argument_recipes(seed.values);
      for (std::size_t i = 0; i < updates.size(); ++i) {
        if (i == first)
          continue;
        const ArgumentRecipe* cheapest = nullptr;
        for (const auto& next : successors) {
          if ((!cheapest || next.cells(true) < cheapest->cells(true)) && accepts(i, next))
            cheapest = &next;
        }
        if (!cheapest)
          break;
        candidate.order.emplace_back(i, *cheapest);
        candidate.cells += cheapest->cells(true);
      }
      if (candidate.order.size() == updates.size() &&
          (best.order.empty() || candidate.cells < best.cells))
        best = std::move(candidate);
    }
  }
  return best;
}

}  // namespace mkpro::core::detail
