#pragma once

#include "mkpro/core/parser.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mkpro::core::detail {

// An ordinary nonnegative integer with a lower bound and independent upper
// bounds for each decimal digit. For example {0, 407} excludes 399. Missing
// bindings are top, not zero. Keep intermediate results exact on the MK-61.
struct DecimalEnvelope {
  int low = 0;
  int digits = -1;

  bool operator==(const DecimalEnvelope&) const = default;
  explicit operator bool() const { return digits >= 0; }

  static constexpr int limit = 99999999;

  static bool decimal_scale(int n) {
    if (n <= 0)
      return false;
    while (n % 10 == 0)
      n /= 10;
    return n == 1;
  }

  static DecimalEnvelope interval(int high) {
    if (high < 0 || high > limit)
      return {};
    int place = 1;
    while (high / place >= 10)
      place *= 10;
    return {0, high / place * place + place - 1};
  }

  static DecimalEnvelope join(DecimalEnvelope a, DecimalEnvelope b) {
    if (!a || !b)
      return {};
    int digits = 0;
    for (int p = 1; p <= std::max(a.digits, b.digits); p *= 10)
      digits += p * std::max(a.digits / p % 10, b.digits / p % 10);
    return {std::min(a.low, b.low), digits};
  }

  static DecimalEnvelope binary(const std::string& op, DecimalEnvelope a, DecimalEnvelope b) {
    if (!a || !b)
      return {};
    if (op == "+" && a.digits <= limit - b.digits) {
      for (int p = 1; p <= std::min(a.digits, b.digits); p *= 10) {
        if (a.digits / p % 10 + b.digits / p % 10 >= 10)
          return interval(a.digits + b.digits);
      }
      return {a.low + b.low, a.digits + b.digits};
    }
    const auto scale = [](DecimalEnvelope x) {
      return x.low == x.digits && decimal_scale(x.digits);
    };
    if (op == "*" && !scale(b))
      std::swap(a, b);
    if (!scale(b))
      return {};
    if (op == "*" && a.digits <= limit / b.digits)
      return {a.low * b.digits, a.digits * b.digits};
    if (op == "%")
      return {0, a.digits % b.digits};
    return {};
  }
};

// Closed decimal intervals for ordinary scalar producers. Keep one full
// mantissa below 1; whole-number endpoints alone cannot distinguish
// trunc(2 * .9999999) from trunc(2 * .99999999) after ROM rounding.
struct GuardInterval {
  static constexpr std::int64_t unit = 100000000;
  static constexpr std::int64_t limit = unit * 9999999;
  std::int64_t low;
  std::int64_t high;
  bool integral;

  bool operator==(const GuardInterval&) const = default;

  static std::int64_t quantum(std::int64_t value) {
    std::int64_t step = 1;
    for (auto magnitude = std::abs(value); magnitude >= unit; magnitude /= 10)
      step *= 10;
    return step;
  }

  static std::optional<GuardInterval> rounded(std::int64_t low, std::int64_t high,
                                              bool integral) {
    if (low < -limit || high > limit)
      return std::nullopt;
    const auto upper = [](std::int64_t x) {
      const auto step = quantum(x);
      return (x > 0 ? x + step - 1 : x) / step * step;
    };
    return GuardInterval{-upper(-low), upper(high), integral};
  }
};


struct DecimalValue {
  DecimalEnvelope digits;
  std::optional<GuardInterval> range;

  bool operator==(const DecimalValue&) const = default;

  static DecimalValue from(DecimalEnvelope d, std::optional<GuardInterval> r = std::nullopt) {
    constexpr auto unit = GuardInterval::unit;
    if (!d && r && r->integral && r->low >= 0) {
      const auto lo = static_cast<int>(r->low / unit);
      const auto hi = static_cast<int>(r->high / unit);
      d = {lo, lo == hi ? hi : DecimalEnvelope::interval(hi).digits};
    }
    if (d && d.digits <= GuardInterval::limit / unit &&
        (!r || r->low < d.low * unit || r->high > d.digits * unit))
      r = GuardInterval{d.low * unit, d.digits * unit, true};
    return {d, r};
  }

  static DecimalValue join(const DecimalValue& a, const DecimalValue& b) {
    std::optional<GuardInterval> range;
    if (a.range && b.range)
      range = GuardInterval{std::min(a.range->low, b.range->low),
                            std::max(a.range->high, b.range->high),
                            a.range->integral && b.range->integral};
    return from(DecimalEnvelope::join(a.digits, b.digits), range);
  }

  static std::optional<GuardInterval> arithmetic(const std::string& op,
                                                  GuardInterval a, GuardInterval b) {
    if (op == "+")
      return GuardInterval::rounded(a.low + b.low, a.high + b.high, a.integral && b.integral);
    if (op == "-")
      return GuardInterval::rounded(a.low - b.high, a.high - b.low, a.integral && b.integral);
    if (op != "*")
      return std::nullopt;
    const auto scale = [](const GuardInterval& x) {
      return x.integral && x.low == x.high && std::abs(x.low) <= 100 * GuardInterval::unit;
    };
    if (!scale(a))
      std::swap(a, b);
    if (!scale(a))
      return std::nullopt;
    const auto k = a.low / GuardInterval::unit;
    return GuardInterval::rounded(k * (k < 0 ? b.high : b.low),
                                  k * (k < 0 ? b.low : b.high), b.integral);
  }

  static DecimalValue binary(const std::string& op, const DecimalValue& a, const DecimalValue& b) {
    const auto digits = DecimalEnvelope::binary(op, a.digits, b.digits);
    return from(digits, a.range && b.range ? arithmetic(op, *a.range, *b.range) : std::nullopt);
  }
};

// Source semantics only. A call has its own bindings and a copy of the
// caller's scalar store. Return edges merge their values AND stores; only
// fallthrough edges participate in subsequent statements and loop backedges.
class DecimalEnvelopes {
 public:
  using Bound = DecimalEnvelope;
  using Value = DecimalValue;
  using Literal = std::function<std::optional<double>(const Expression&)>;

  DecimalEnvelopes(const V2Program& program, Literal literal)
      : program_(program), literal_(std::move(literal)) {}

  std::map<std::string, int> prove() {
    if (!analyze(false))
      return {};
    std::map<std::string, int> result;
    for (const auto& [name, fact] : invariant_)
      if (fact.digits)
        result.emplace(name, fact.digits.digits);
    return result;
  }

  std::optional<GuardInterval> guard(const Expression& expression) {
    if (!analyze(true))
      return std::nullopt;
    Frame entry{invariant_, {}};
    const auto result = evaluate(expression, entry, 0);
    return valid_ ? result.range : std::nullopt;
  }

 private:
  using Env = std::map<std::string, Value>;
  struct Frame {
    Env globals;
    Env locals;

    Value& slot(const std::string& name) {
      return locals.contains(name) || !globals.contains(name) ? locals[name] : globals[name];
    }
    bool operator==(const Frame&) const = default;
  };
  struct Exit {
    Env globals;
    Value result;
  };

  const V2Program& program_;
  Literal literal_;
  Env invariant_;
  int remaining_ = 4096;
  bool valid_ = true;

  bool analyze(bool widen_seed) {
    Frame frame;
    for (const auto& field : program_.state) {
      if (field.bank)
        return false;
      auto& seed = frame.globals[field.name];
      if (!field.initial || field.initial_stack)
        continue;
      const auto init = parse_expression(*field.initial, field.line);
      if (calls_rule(init))
        return false;
      Frame empty;
      seed = value(init, empty);
      // A guard proof should also cover fractional seeds in the original
      // signed unit interval, not just a single integral starting point.
      if (widen_seed && seed.range) {
        const auto radius = std::max({GuardInterval::unit, std::abs(seed.range->low),
                                      std::abs(seed.range->high)});
        seed = Value::from({}, GuardInterval{seed.range->low < 0 ? -radius : 0, radius, false});
      }
    }
    invariant_ = frame.globals;
    std::optional<Exit> exits;
    walk(program_.body, frame, exits, 0);
    for (const auto& fn : program_.rules)
      for (const auto& param : fn.params)
        invariant_.erase(param);
    return valid_ && !exits;
  }

  static void merge(Env& into, const Env& other, bool widen = false) {
    for (auto& [name, fact] : into) {
      const auto it = other.find(name);
      const auto joined = it == other.end() ? Value{} : Value::join(fact, it->second);
      fact = widen && joined != fact ? Value{} : joined;
    }
  }

  static void merge(Frame& into, const Frame& other, bool widen = false) {
    merge(into.globals, other.globals, widen);
    merge(into.locals, other.locals, widen);
  }

  const V2Rule* rule(const std::string& name) const {
    for (const auto& r : program_.rules)
      if (r.name == name)
        return &r;
    return nullptr;
  }

  bool calls_rule(const Expression& e) const {
    return (e.kind == "call" && rule(e.callee)) || (e.left && calls_rule(*e.left)) ||
           (e.right && calls_rule(*e.right)) || (e.expr && calls_rule(*e.expr)) ||
           (e.index && calls_rule(*e.index)) ||
           std::any_of(e.args.begin(), e.args.end(), [&](const auto& a) { return calls_rule(a); });
  }


  Value value(const Expression& e, Frame& env) const {
    constexpr auto unit = GuardInterval::unit;
    if (e.kind == "identifier")
      return env.slot(e.name);
    if (e.kind == "binary" && e.left && e.right) {
      const auto a = value(*e.left, env);
      return Value::binary(e.op, a, value(*e.right, env));
    }
    if (e.kind == "unary" && e.op == "-" && e.expr)
      return Value::binary("-", Value::from({0, 0}), value(*e.expr, env));
    if (e.kind == "number") {
      const auto n = literal_(e);
      if (n && *n >= 0 && *n <= Bound::limit && *n == static_cast<int>(*n))
        return Value::from({static_cast<int>(*n), static_cast<int>(*n)});
      return {};
    }
    if (e.kind != "call")
      return {};
    if (e.args.empty()) {
      if (e.callee == "random")
        return Value::from({}, GuardInterval{0, unit, false});
      if (e.callee == "pi")
        return Value::from({}, GuardInterval{3 * unit, 4 * unit, false});
      return {};
    }
    const auto& arg = e.args.front();
    const auto operand = value(arg, env);
    if (e.args.size() == 1) {
      if (e.callee == "int" || e.callee == "trunc") {
        if (arg.kind == "call" && arg.callee == "lg" && arg.args.size() == 1) {
          const auto n = value(arg.args.front(), env).digits;
          // Avoid a rounded-up decade boundary on the eight-digit machine.
          if (n && n.low > 0 && n.digits < 1000000)
            return Value::from({0, static_cast<int>(std::to_string(n.digits).size()) - 1});
        }
        if (operand.digits)
          return operand;
        if (operand.range)
          return Value::from({}, GuardInterval{operand.range->low / unit * unit,
                                                operand.range->high / unit * unit, true});
      }
      if (e.callee == "frac" && operand.range) {
        const auto& r = *operand.range;
        if (r.integral)
          return Value::from({0, 0});
        const auto nearest = r.low > 0 ? r.low : std::min<std::int64_t>(0, r.high);
        const auto tail = unit - GuardInterval::quantum(nearest);
        return Value::from({}, GuardInterval{r.low < 0 ? -tail : 0, r.high > 0 ? tail : 0, false});
      }
      if (e.callee == "abs" && operand.range) {
        const auto& r = *operand.range;
        return Value::from({}, GuardInterval{std::max<std::int64_t>({0, r.low, -r.high}),
                                             std::max(-r.low, r.high), r.integral});
      }
      return {};
    }
    const bool read = e.callee == "digit_at" && e.args.size() == 2;
    const bool write = e.callee == "digit_set" && e.args.size() == 3;
    if (!read && !write)
      return {};
    const auto n = operand.digits;
    const auto index = value(e.args[1], env).digits;
    const auto replacement = write ? value(e.args[2], env).digits : Bound{0, 0};
    if (!n || !index || index.low < 1 || index.digits > 8 ||
        !replacement || replacement.digits > 9)
      return {};
    int digits = write ? n.digits : 0;
    int place = 1;
    for (int i = 1; i <= index.digits; ++i, place *= 10) {
      if (i < index.low)
        continue;
      const int before = n.digits / place % 10;
      if (write)
        digits += place * std::max(0, replacement.digits - before);
      else
        digits = std::max(digits, before);
    }
    return Value::from({0, digits});
  }


  bool split(const V2Statement& st, Frame& yes, Frame& no) const {
    if (!st.predicate || !st.body.empty() || st.predicate->kind != "v2_compare")
      return false;
    const auto& pred = *st.predicate;
    auto a = parse_expression(pred.left, st.line);
    auto b = parse_expression(pred.right, st.line);
    if (calls_rule(a) || calls_rule(b))
      return false;
    if (b.kind == "identifier")
      std::swap(a, b);
    if (a.kind == "identifier" && literal_(b) == 0 &&
        (pred.op == "==" || pred.op == "!=")) {
      auto& nonzero = ((pred.op == "!=") != st.negated) ? yes : no;
      auto& fact = nonzero.slot(a.name);
      if (fact.digits && fact.digits.digits > 0) {
        fact.digits.low = std::max(fact.digits.low, 1);
        fact = Value::from(fact.digits, fact.range);
      }
    }
    return true;
  }

  Value invoke(const V2Rule& fn, const std::vector<Expression>& args,
               Frame& caller, int depth, bool need_value) {
    if (depth >= 32 || args.size() != fn.params.size()) {
      valid_ = false;
      return {};
    }
    Frame callee{caller.globals, {}};
    for (std::size_t i = 0; i < args.size(); ++i) {
      // Do not assume an order for effects in argument expressions.
      if (calls_rule(args[i])) {
        valid_ = false;
        return {};
      }
      callee.locals.emplace(fn.params[i], value(args[i], caller));
    }
    std::optional<Exit> exits;
    const bool falls_through = walk(fn.body, callee, exits, depth + 1);
    if (!valid_ || (need_value && (falls_through || !exits))) {
      valid_ = false;
      return {};
    }
    if (exits) {
      if (falls_through)
        merge(exits->globals, callee.globals);
      caller.globals = std::move(exits->globals);
      return exits->result;
    }
    caller.globals = std::move(callee.globals);
    return {};
  }

  Value evaluate(const Expression& e, Frame& env, int depth) {
    if (e.kind == "call") {
      if (const auto* fn = rule(e.callee))
        return invoke(*fn, e.args, env, depth, true);
    }
    if (calls_rule(e)) {
      valid_ = false;
      return {};
    }
    return value(e, env);
  }

  bool assign(const V2Statement& st, Frame& env, int depth) {
    if (!st.target || !st.expr)
      return false;
    const auto target = parse_expression(*st.target, st.line);
    if (target.kind != "identifier")
      return false;
    const auto e = parse_expression(*st.expr, st.line);
    const auto before = env.slot(target.name);
    auto fact = evaluate(e, env, depth);
    if (st.kind == "v2_update") {
      if (!st.op || st.op->size() != 2 || st.op->back() != '=' || calls_rule(e))
        return false;
      fact = Value::binary(st.op->substr(0, 1), before, fact);
    }
    env.slot(target.name) = fact;
    if (!env.locals.contains(target.name)) {
      auto& all = invariant_.at(target.name);
      all = Value::join(all, fact);
    }
    return valid_;
  }

  // True denotes an edge to the next statement. Unsupported constructs
  // invalidate the proof, rather than looking like an early return.
  bool walk(const std::vector<V2Statement>& body, Frame& env,
            std::optional<Exit>& exits, int depth) {
    if (depth > 32)
      valid_ = false;
    for (const auto& st : body) {
      if (!valid_ || --remaining_ < 0) {
        valid_ = false;
        return false;
      }
      if (st.kind == "v2_assign" || st.kind == "v2_update") {
        valid_ = assign(st, env, depth);
      } else if (st.kind == "v2_invoke" && st.name) {
        const auto* fn = rule(*st.name);
        if (!fn) {
          valid_ = false;
          return false;
        }
        std::vector<Expression> args;
        for (const auto& arg : st.args)
          args.push_back(parse_expression(arg, st.line));
        invoke(*fn, args, env, depth, false);
      } else if (st.kind == "v2_return") {
        if (!st.expr) {
          valid_ = false;
          return false;
        }
        const auto result = evaluate(parse_expression(*st.expr, st.line), env, depth);
        if (!exits) {
          exits = Exit{env.globals, result};
        } else {
          merge(exits->globals, env.globals);
          exits->result = Value::join(exits->result, result);
        }
        return false;
      } else if (st.kind == "v2_if") {
        Frame other = env;
        if (!split(st, env, other)) {
          valid_ = false;
          return false;
        }
        const bool yes = walk(st.then_body, env, exits, depth + 1);
        const bool no = walk(st.else_body, other, exits, depth + 1);
        if (!yes && !no)
          return false;
        if (!yes)
          env = std::move(other);
        else if (no)
          merge(env, other);
      } else if (st.kind == "v2_loop") {
        // Widen only growing components, then check the backedge again.
        // Unbounded counters must not exhaust the proof for other fields.
        for (int iteration = 0; valid_; ++iteration) {
          Frame back = env;
          if (!walk(st.body, back, exits, depth + 1))
            return false;
          Frame next = env;
          merge(next, back, iteration >= 8);
          if (next == env)
            break;
          env = std::move(next);
        }
      } else if (st.kind == "v2_stop" || st.kind == "v2_show" || st.kind == "v2_preview") {
        if (st.expr && calls_rule(parse_expression(*st.expr, st.line)))
          valid_ = false;
        if (st.items)
          for (const auto& item : *st.items)
            if (item.expr && calls_rule(*item.expr))
              valid_ = false;
      } else {
        valid_ = false;
      }
    }
    return valid_;
  }
};

}  // namespace mkpro::core::detail
