#include "mkpro/core/guarded_tuple_witness.hpp"

#include "mkpro/core/parser.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <set>
#include <utility>

namespace mkpro::core {
namespace {

using Block = std::vector<V2Statement>;
using Names = std::set<std::string>;
struct Shape {
  std::string board, mask, snapshot;
  V2Statement *checked = nullptr, *unchecked = nullptr;
  Block* work = nullptr;
  V2Statement* first = nullptr;
  std::vector<std::size_t> updates;
};

bool call(const Expression& e, const char* op, std::size_t n) {
  return e.kind == "call" && e.callee == op && e.args.size() == n;
}
std::string id(const Expression& e) {
  return e.kind == "identifier" ? e.name : "";
}
bool scalar(const V2Program& p, const std::string& name) {
  return std::ranges::any_of(p.state, [&](const auto& f) { return f.name == name && !f.bank; });
}
bool union_of(const V2Statement& s, const std::string& board, const std::string& mask) {
  if (s.kind != "v2_assign" || s.target != board || !s.expr)
    return false;
  const auto e = parse_expression(*s.expr);
  return call(e, "bit_or", 2) && id(e.args[0]) == board && id(e.args[1]) == mask;
}
bool literal(const std::string& text) {
  const auto e = parse_expression(text);
  return e.kind == "number" ||
         (e.kind == "unary" && e.op == "-" && e.expr && e.expr->kind == "number");
}
// Separate the snapshot/checked entry from a second, unchecked update followed
// by the same continuation. No numerical value, loop size or user name is a key.
std::optional<Shape> find_shape(Block& b, const V2Program& p) {
  for (std::size_t i = 2; i < b.size(); ++i) {
    auto& check = b[i];
    const auto& save = b[i - 2];
    auto& put = b[i - 1];
    if (check.kind != "v2_if" || !check.predicate || save.kind != "v2_assign" || !save.target ||
        !save.expr || !put.target || !put.expr || check.negated)
      continue;
    const auto& pred = *check.predicate;
    const auto board = *put.target, snap = *save.target;
    if (pred.kind != "v2_compare" || (pred.op != "==" && pred.op != "!=") ||
        !((pred.left == snap && pred.right == board) ||
          (pred.right == snap && pred.left == board)) ||
        id(parse_expression(*save.expr)) != board || snap == board || !scalar(p, board) ||
        !scalar(p, snap))
      continue;
    const auto e = parse_expression(*put.expr);
    if (!call(e, "bit_or", 2))
      continue;
    const auto mask = id(e.args[1]);
    if (!scalar(p, mask) || mask == snap || mask == board || !union_of(put, board, mask))
      continue;
    auto& work = pred.op == "==" ? check.else_body : check.then_body;
    if (work.size() < 3 || work[0].kind != "v2_invoke" || !work[0].name ||
        work[0].args.size() != 1 || !literal(work[0].args[0]))
      continue;
    std::vector<std::size_t> updates;
    for (std::size_t j = 1; j + 1 < work.size(); ++j) {
      auto& second = work[j + 1];
      if (union_of(work[j], board, mask) && second.kind == "v2_invoke" &&
          second.name == work[0].name && second.args.size() == 1 && literal(second.args[0]))
        updates.push_back(j);
    }
    if (!updates.empty()) {
      const auto j = updates.front();
      return Shape{board, mask, snap, &check, &work[j], &work, &work[0], std::move(updates)};
    }
  }
  for (auto& s : b)
    for (auto* children : {&s.body, &s.then_body, &s.else_body})
      if (auto shape = find_shape(*children, p))
        return shape;
  return {};
}

// A deliberately small, fail-closed interpreter for a bounded scan. It tracks
// *relations* between the two saved coordinates, not their independent ranges.
// The numeric domain is used only for small integer counters, first selection
// and terminal miss guards; it does not implement floating-point constant folding.
struct Range {
  double lo, hi;
};
using Number = std::optional<Range>;
Number exact(int n) {
  return Range{static_cast<double>(n), static_cast<double>(n)};
}
Number hull(Number a, Number b) {
  if (!a || !b)
    return {};
  return Range{std::min(a->lo, b->lo), std::max(a->hi, b->hi)};
}
bool inside(Number x, double lo, double hi) {
  return x && x->lo >= lo && x->hi <= hi;
}
bool integer(Number n) {
  return inside(n, -1000000., 1000000.) && n->lo == n->hi && std::trunc(n->lo) == n->lo;
}
Number arithmetic(const std::string& op, Number a, Number b) {
  if (!a || !b)
    return {};
  double lo, hi;
  if (op == "+") {
    lo = a->lo + b->lo;
    hi = a->hi + b->hi;
  } else if (op == "-") {
    lo = a->lo - b->hi;
    hi = a->hi - b->lo;
  } else if (op == "*" || op == "/") {
    if (op == "/" && b->lo <= 0 && b->hi >= 0)
      return {};
    auto rhs = op == "/" ? Range{1 / b->hi, 1 / b->lo} : *b;
    const std::array v{a->lo * rhs.lo, a->lo * rhs.hi, a->hi * rhs.lo, a->hi * rhs.hi};
    lo = std::ranges::min(v);
    hi = std::ranges::max(v);
  } else
    return {};
  if (!std::isfinite(lo) || !std::isfinite(hi) || std::max(std::abs(lo), std::abs(hi)) > 1e85)
    return {};
  if (integer(a) && integer(b) && op != "/" && lo == hi && std::abs(lo) <= 1000000.)
    return Range{lo, hi};
  // Outward slack covers MK-61's eight displayed digits and internal rounding.
  return Range{lo - std::max(1., std::abs(lo)) * 1e-6, hi + std::max(1., std::abs(hi)) * 1e-6};
}
struct Tuple {
  enum class Mask { Cell, Bit } kind = Mask::Cell;
  std::array<Names, 2> components;
  Names masks;
  bool live() const {
    return !components[0].empty() && (kind == Mask::Bit || !components[1].empty());
  }
  void forget(const std::string& n) {
    for (auto& a : components)
      a.erase(n);
    masks.erase(n);
  }
  void copy(const std::string& to, const std::string& from) {
    if (to == from)
      return;
    forget(to);
    for (auto& a : components)
      if (a.contains(from))
        a.insert(to);
    if (masks.contains(from))
      masks.insert(to);
  }
  bool matches(const Expression& e) const {
    if (kind == Mask::Bit)
      return call(e, "bit_mask", 1) && components[0].contains(id(e.args[0]));
    return call(e, "cell_mask", 2) && components[0].contains(id(e.args[0])) &&
           components[1].contains(id(e.args[1]));
  }
};
struct State {
  std::map<std::string, Range> numbers;
  std::set<std::pair<std::string, std::string>> equal;
  Tuple admitted, saved;
  bool canonical = false;
};
using Paths = std::vector<State>;
template <class T> void intersect(T& a, const T& b) {
  std::erase_if(a, [&](const auto& v) { return !b.contains(v); });
}
void join_tuple(Tuple& a, const Tuple& b) {
  if (a.kind != b.kind) {
    a = {};
    return;
  }
  for (std::size_t i = 0; i < 2; ++i)
    intersect(a.components[i], b.components[i]);
  intersect(a.masks, b.masks);
}
void append(Paths& paths, State s) {
  // Keep the no-capture path distinct even when both coordinates have been
  // initialized. Independent component hulls are never evidence of a tuple.
  for (auto& a : paths) {
    if (a.canonical != s.canonical || a.saved.live() != s.saved.live() ||
        a.admitted.live() != s.admitted.live())
      continue;
    for (auto i = a.numbers.begin(); i != a.numbers.end();) {
      const auto j = s.numbers.find(i->first);
      if (j == s.numbers.end())
        i = a.numbers.erase(i);
      else {
        i->second = *hull(i->second, j->second);
        ++i;
      }
    }
    intersect(a.equal, s.equal);
    join_tuple(a.saved, s.saved);
    join_tuple(a.admitted, s.admitted);
    return;
  }
  paths.push_back(std::move(s));
}
struct Proof {
  const V2Program& p;
  const Shape& shape;
  bool ordinary;
  std::map<std::string, Expression> parsed;
  std::map<std::string, V2StateBankField> banks;
  Names active;
  std::size_t fuel = 40000;
  bool valid = true;
  std::set<const V2Statement*> entries, seen;
  explicit Proof(const V2Program& program, const Shape& candidate, bool decimal)
      : p(program), shape(candidate), ordinary(decimal) {
    for (auto i : candidate.updates)
      entries.insert(&(*candidate.work)[i]);
  }
  const Expression& expr(const std::string& text) {
    auto [it, fresh] = parsed.try_emplace(text);
    if (fresh)
      it->second = parse_expression(text);
    return it->second;
  }
  Number value(const Expression& e, const State& s) {
    if (e.kind == "number") {
      const auto n = std::stod(e.raw);
      if (std::isfinite(n) && std::trunc(n) == n && std::abs(n) <= 1e6)
        return Range{n, n};
      if (std::isfinite(n) && std::abs(n) <= 1e80)
        return Range{n - std::max(1., std::abs(n)) * 1e-6, n + std::max(1., std::abs(n)) * 1e-6};
      return {};
    }
    if (e.kind == "identifier") {
      auto it = s.numbers.find(e.name);
      return it == s.numbers.end() ? Number{} : it->second;
    }
    if (e.kind == "unary" && e.op == "-" && e.expr) {
      auto a = value(*e.expr, s);
      return a ? Number(Range{-a->hi, -a->lo}) : Number{};
    }
    if (e.kind == "binary" && e.left && e.right)
      return arithmetic(e.op, value(*e.left, s), value(*e.right, s));
    if (e.kind == "indexed" && e.index && banks.contains(e.base)) {
      auto bank = banks.at(e.base);
      auto n = value(*e.index, s);
      if (integer(n) && inside(n, bank.min, bank.max))
        return Range{-1e30, 1e30};
    }
    if (call(e, "entered", 0) && ordinary)
      return Range{-1e99, 1e99};
    if (call(e, "grid_norm", 1) && value(e.args[0], s))
      return Range{-8, 8};
    if (call(e, "packed_digit", 2) && inside(value(e.args[0], s), -1e30, 1e30) &&
        inside(value(e.args[1], s), -20, 20))
      return Range{-11, 11};
    if (call(e, "sqr", 1)) {
      auto a = value(e.args[0], s);
      if (!inside(a, -1e40, 1e40))
        return {};
      const auto m = std::max(std::abs(a->lo), std::abs(a->hi));
      return Range{0, 1. + m * m * 1.000001};
    }
    if (call(e, "max", 2))
      return hull(value(e.args[0], s), value(e.args[1], s));
    return {};
  }
  void put(State& s, const std::string& name, const Expression& e, Number n) {
    const bool masked = s.saved.matches(e);
    Names eq;
    if (call(e, "max", 2)) {
      auto a = value(e.args[0], s), b = value(e.args[1], s);
      // Kmax ranks zero above nonzero operands. Never infer the ordinary
      // maximum if either interval could contain zero.
      if (a && b && (a->lo > 0 || a->hi < 0) && (b->lo > 0 || b->hi < 0)) {
        const auto beats = [](const Range& x, const Range& y) {
          return x.lo > 0 && x.lo - y.hi > std::max({1., std::abs(x.lo), std::abs(y.hi)}) * 1e-6;
        };
        const int winner = beats(*a, *b) ? 0 : beats(*b, *a) ? 1 : -1;
        if (winner >= 0) {
          const auto& w = e.args[static_cast<std::size_t>(winner)];
          n = value(w, s);
          if (!id(w).empty())
            eq.insert(id(w));
        }
      }
    }
    if (!id(e).empty())
      eq.insert(id(e));
    std::erase_if(s.equal, [&](const auto& v) { return v.first == name || v.second == name; });
    for (const auto& other : eq)
      if (other != name)
        s.equal.emplace(std::min(name, other), std::max(name, other));
    if (n)
      s.numbers[name] = *n;
    else
      s.numbers.erase(name);
    s.saved.copy(name, id(e));
    s.admitted.copy(name, id(e));
    if (masked)
      s.saved.masks.insert(name);
    if (name == shape.board) {
      s.admitted = {};
      s.saved = {};
      s.canonical = call(e, "bit_or", 2);
    }
  }
  std::optional<bool> compare(const V2Predicate& c, const State& s) {
    if (c.kind != "v2_compare")
      return {};
    auto a = value(expr(c.left), s), b = value(expr(c.right), s);
    if (!a || !b)
      return {};
    const bool identical =
        s.equal.contains({std::min(c.left, c.right), std::max(c.left, c.right)}) ||
        (a->lo == a->hi && a->lo == b->lo && b->lo == b->hi);
    const auto less = [](double x, double y) {
      return y - x > std::max({1., std::abs(x), std::abs(y)}) * 1e-6;
    };
    if (c.op == "==" || c.op == "!=") {
      if (identical)
        return c.op == "==";
      if (less(b->hi, a->lo) || less(a->hi, b->lo))
        return c.op == "!=";
    }
    if (c.op == "<") {
      if (less(a->hi, b->lo))
        return true;
      if (a->lo >= b->hi)
        return false;
    }
    if (c.op == ">=") {
      if (a->lo >= b->hi)
        return true;
      if (less(a->hi, b->lo))
        return false;
    }
    return {};
  }
  void admit(const V2Statement& st, State& s, bool then_arm) {
    const auto& c = *st.predicate;
    if (!s.canonical || c.kind != "v2_compare" || c.right != "0" ||
        (c.op != "==" && c.op != "!=") || ((then_arm != st.negated) != (c.op == "==")))
      return;
    const auto& f = expr(c.left);
    const Expression* index = nullptr;
    const Expression* row = nullptr;
    if ((call(f, "bit_has", 2) || call(f, "cell_has", 3)) && id(f.args[0]) == shape.board) {
      index = &f.args[1];
      if (f.args.size() == 3)
        row = &f.args[2];
    } else if (call(f, "frac", 1) && call(f.args[0], "bit_and", 2) &&
               id(f.args[0].args[0]) == shape.board) {
      const auto& mask = f.args[0].args[1];
      if (!call(mask, "bit_mask", 1) && !call(mask, "cell_mask", 2))
        return;
      index = &mask.args[0];
      if (mask.args.size() == 2)
        row = &mask.args[1];
    } else
      return;
    auto x = value(*index, s);
    if (!integer(x) || id(*index).empty())
      return;
    if (!row) {
      if (!inside(x, 0, 27))
        return;
      s.admitted = {};
      s.admitted.kind = Tuple::Mask::Bit;
      s.admitted.components[0].insert(id(*index));
      return;
    }
    auto y = value(*row, s);
    if (!integer(y) || !inside(x, 1, 7) || !inside(y, 1, 4) || id(*row).empty() ||
        id(*index) == id(*row))
      return;
    s.admitted = {};
    s.admitted.components[0].insert(id(*index));
    s.admitted.components[1].insert(id(*row));
  }
  bool known_pure(const Expression& e) {
    if (e.kind == "number" || e.kind == "identifier")
      return true;
    if (e.kind == "indexed")
      return e.index && banks.contains(e.base) && known_pure(*e.index);
    if (e.kind == "unary")
      return e.expr && known_pure(*e.expr);
    if (e.kind == "binary")
      return e.left && e.right && known_pure(*e.left) && known_pure(*e.right);
    static const Names pure{"frac",       "bit_and", "bit_or",   "cell_mask",
                            "grid_norm",  "sqr",     "max",      "packed_digit",
                            "packed_add", "bit_has", "cell_has", "bit_mask"};
    return e.kind == "call" && pure.contains(e.callee) &&
           std::ranges::all_of(e.args, [&](const auto& a) { return known_pure(a); });
  }
  Paths run(const Block& b, Paths in) {
    for (std::size_t i = 0; i < b.size() && valid && !in.empty(); ++i) {
      const auto& st = b[i];
      Paths next;
      for (auto s : in) {
        if (fuel == 0) {
          valid = false;
          return {};
        }
        --fuel;
        if (entries.contains(&st)) {
          if (!s.canonical || !s.saved.live() || !s.saved.masks.contains(shape.mask)) {
            valid = false;
            return {};
          }
          seen.insert(&st);
        }
        if (st.kind == "v2_assign" && st.expr && st.target) {
          const auto& t = expr(*st.target);
          const auto& e = expr(*st.expr);
          if (!known_pure(e) && !call(e, "entered", 0)) {
            valid = false;
            return {};
          }
          if (t.kind == "indexed") {
            if (!banks.contains(t.base) || !t.index || !call(e, "packed_add", 3) ||
                e.args[0].kind != "indexed" || e.args[0].base != t.base || !e.args[0].index ||
                expression_to_json(*t.index) != expression_to_json(*e.args[0].index)) {
              valid = false;
              return {};
            }
            const auto n = value(*t.index, s);
            const auto& bank = banks.at(t.base);
            // An ordinary bank word in [-1e30,1e30] stays there: a change
            // below 1e12 is smaller than one internal mantissa ulp at either
            // endpoint. In particular this invariant doesn't accumulate a
            // fresh arbitrary error bound on every turn of an unbounded loop.
            if (!integer(n) || !inside(n, bank.min, bank.max) ||
                !inside(value(e.args[1], s), -9, 9) || !inside(value(e.args[2], s), -100, 100)) {
              valid = false;
              return {};
            }
          } else if (id(t).empty() || banks.contains(id(t))) {
            valid = false;
            return {};
          } else {
            if (call(e, "entered", 0)) {
              std::size_t j = i;
              while (j && b[j - 1].kind == "v2_assign" && b[j - 1].expr &&
                     call(expr(*b[j - 1].expr), "entered", 0))
                --j;
              if (!j || b[j - 1].kind != "v2_show") {
                valid = false;
                return {};
              }
              s.admitted = {};
              s.saved = {};
            }
            put(s, id(t), e, value(e, s));
            if (s.admitted.kind == Tuple::Mask::Bit && !id(e).empty() &&
                s.admitted.components[0].contains(id(e)))
              s.saved = s.admitted;
            // Atomic parallel capture: reject partial/crossed coordinates
            // rather than joining unrelated per-register facts.
            if (i > 0 && s.admitted.live() && b[i - 1].kind == "v2_assign" && b[i - 1].target &&
                b[i - 1].expr && id(e) != "" && *b[i - 1].target != *st.target) {
              auto a = id(expr(*b[i - 1].expr));
              const auto& d = *b[i - 1].target;
              for (std::size_t k = 0; k < 2; ++k)
                if (s.admitted.components[k].contains(a) && s.admitted.components[k].contains(d) &&
                    s.admitted.components[1 - k].contains(id(e))) {
                  s.saved = s.admitted;
                }
            }
          }
        } else if (st.kind == "v2_update" && st.target && st.expr && st.op &&
                   (*st.op == "+=" || *st.op == "-=") && scalar(p, *st.target) &&
                   known_pure(expr(*st.expr))) {
          auto n =
              arithmetic(st.op->substr(0, 1), value(expr(*st.target), s), value(expr(*st.expr), s));
          put(s, *st.target, Expression{}, n);
        } else if (st.kind == "v2_invoke" && st.name) {
          auto r = std::ranges::find(p.rules, *st.name, &V2Rule::name);
          if (r == p.rules.end() || r->params.size() != st.args.size() ||
              !active.insert(*st.name).second) {
            valid = false;
            return {};
          }
          std::vector<Number> ns;
          for (const auto& arg : st.args) {
            if (!known_pure(expr(arg))) {
              valid = false;
              return {};
            }
            ns.push_back(value(expr(arg), s));
          }
          for (std::size_t j = 0; j < ns.size(); ++j)
            put(s, r->params[j], Expression{}, ns[j]);
          auto out = run(r->body, {std::move(s)});
          active.erase(*st.name);
          for (auto& path : out)
            append(next, std::move(path));
          continue;
        } else if (st.kind == "v2_if" && st.predicate) {
          if (!known_pure(expr(st.predicate->left)) || !known_pure(expr(st.predicate->right))) {
            valid = false;
            return {};
          }
          auto v = compare(*st.predicate, s);
          for (bool arm : {true, false})
            if (!v || (*v != st.negated) == arm) {
              State fork = s;
              admit(st, fork, arm);
              auto out = run(arm ? st.then_body : st.else_body, {std::move(fork)});
              for (auto& path : out)
                append(next, std::move(path));
            }
          continue;
        } else if (st.kind == "v2_while" && st.predicate && st.predicate->kind == "v2_compare") {
          Paths head{std::move(s)};
          for (unsigned j = 0; !head.empty() && valid; ++j) {
            if (j >= 65) {
              valid = false;
              return {};
            }
            Paths go;
            for (auto& path : head) {
              auto v = compare(*st.predicate, path);
              if (!v) {
                valid = false;
                return {};
              }
              if (*v != st.negated)
                append(go, std::move(path));
              else
                append(next, std::move(path));
            }
            head = run(st.body, std::move(go));
          }
          continue;
        } else if (st.kind == "v2_loop") {
          if (!active.empty() || &b != &p.body) {
            valid = false;
            return {};
          }
          // Prove an arbitrary turn, not merely the initialized first turn.
          State header;
          for (const auto& c : p.consts)
            if (s.numbers.contains(c.name))
              header.numbers[c.name] = s.numbers.at(c.name);
          (void)run(st.body, {std::move(header)});
          continue;
        } else if (st.kind == "v2_stop") {
          if (!st.target || !known_pure(expr(*st.target)))
            valid = false;
          continue;
        } else if (st.kind == "v2_preview" && st.expr && known_pure(expr(*st.expr))) {
        } else if (st.kind == "v2_show" && st.items) {
          for (const auto& item : *st.items)
            if ((item.kind != "source" && item.kind != "literal") ||
                (item.expr && !known_pure(*item.expr))) {
              valid = false;
              return {};
            }
          s.saved = {};
          s.admitted = {};
        } else {
          valid = false;
          return {};
        }
        append(next, std::move(s));
      }
      in = std::move(next);
    }
    return in;
  }
  bool prove() {
    State start;
    for (const auto& c : p.consts)
      if (auto n = value(expr(c.expr), start))
        start.numbers[c.name] = *n;
    for (const auto& f : p.state) {
      Number n;
      if (f.initial_stack)
        for (const auto& domain : p.setup_input_domains)
          if (domain.stack == *f.initial_stack)
            for (int x : domain.values)
              n = n ? hull(n, exact(x)) : exact(x);
      if (f.initial)
        n = value(expr(*f.initial), start);
      if (f.bank) {
        if (!inside(n, -1e30, 1e30))
          return false;
        banks.emplace(f.name, *f.bank);
      } else if (n)
        start.numbers[f.name] = *n;
    }
    (void)run(p.body, {std::move(start)});
    return valid && seen == entries;
  }
};

// Moving the snapshot into the common worker creates one extra write at the
// unchecked entry. It must be completely private; the continuation must also
// preserve both values compared by the checked caller after the worker.
bool references(const Expression& e, const std::string& name) {
  if (id(e) == name || e.base == name)
    return true;
  for (const auto& sub : {e.index, e.expr, e.left, e.right})
    if (sub && references(*sub, name))
      return true;
  return std::ranges::any_of(e.args, [&](const auto& a) { return references(a, name); });
}
bool private_snapshot(const Block& b, const Shape& shape) {
  const auto reads = [&](const std::string& s) {
    return !s.empty() && references(parse_expression(s), shape.snapshot);
  };
  for (const auto& st : b) {
    if ((st.expr && reads(*st.expr)) ||
        (st.target && st.kind != "v2_assign" && reads(*st.target)) ||
        (st.target && st.kind == "v2_assign" && *st.target != shape.snapshot &&
         reads(*st.target)) ||
        std::ranges::any_of(st.args, reads))
      return false;
    if (&st != shape.checked && st.predicate &&
        (reads(st.predicate->left) || reads(st.predicate->right)))
      return false;
    if (st.items)
      for (const auto& item : *st.items)
        if (item.name == shape.snapshot || (item.expr && references(*item.expr, shape.snapshot)))
          return false;
    if (!st.cases.empty() || st.otherwise || !st.lines.empty() || !st.inputs.empty() ||
        !st.outputs.empty())
      return false;
    for (const auto* sub : {&st.body, &st.then_body, &st.else_body})
      if (!private_snapshot(*sub, shape))
        return false;
  }
  return true;
}
bool preserves_comparison(const Block& b, const V2Program& p, const Shape& shape, Names& active) {
  for (const auto& st : b) {
    if (st.kind == "v2_invoke" && st.name) {
      auto r = std::ranges::find(p.rules, *st.name, &V2Rule::name);
      if (r == p.rules.end() || !active.insert(r->name).second ||
          !preserves_comparison(r->body, p, shape, active))
        return false;
      active.erase(r->name);
    } else if (st.kind == "v2_assign" || st.kind == "v2_update") {
      if (!st.target || *st.target == shape.board || *st.target == shape.snapshot)
        return false;
    } else if (st.kind != "v2_if")
      return false;
    for (const auto* sub : {&st.body, &st.then_body, &st.else_body})
      if (!preserves_comparison(*sub, p, shape, active))
        return false;
  }
  return true;
}
bool terminates(const Block& b, const V2Program& p, Names& active) {
  if (b.empty())
    return false;
  const auto& last = b.back();
  if (last.kind == "v2_stop")
    return true;
  if (last.kind == "v2_if")
    return terminates(last.then_body, p, active) && terminates(last.else_body, p, active);
  if (last.kind != "v2_invoke" || !last.name || !active.insert(*last.name).second)
    return false;
  const auto r = std::ranges::find(p.rules, *last.name, &V2Rule::name);
  const bool result = r != p.rules.end() && terminates(r->body, p, active);
  active.erase(*last.name);
  return result;
}
} // namespace

bool factor_witnessed_bitmap_processors(V2Program& p, bool ordinary_keyboard) {
  try {
    auto shape = find_shape(p.body, p);
    if (!shape)
      return false;
    auto marker = std::ranges::find(p.rules, *shape->first->name, &V2Rule::name);
    if (marker == p.rules.end() || marker->params.size() != 1)
      return false;
    Names names;
    for (const auto& board : p.boards)
      names.insert(board.name);
    for (const auto& world : p.worlds) {
      names.insert(world.name);
      if (world.position)
        names.insert(world.position->name);
    }
    for (const auto& f : p.state)
      names.insert(f.name);
    for (const auto& c : p.consts)
      names.insert(c.name);
    for (const auto& r : p.rules) {
      names.insert(r.name);
      for (const auto& param : r.params) {
        // Shadowed fields and parameter aliases need a scoped value proof.
        if (names.contains(param))
          return false;
        names.insert(param);
      }
      if (!private_snapshot(r.body, *shape))
        return false;
    }
    if (!private_snapshot(p.body, *shape))
      return false;
    Names active{marker->name};
    if (!preserves_comparison(marker->body, p, *shape, active) ||
        !Proof(p, *shape, ordinary_keyboard).prove())
      return false;

    std::string helper = "__admitted_update";
    while (names.contains(helper))
      helper += "_";
    V2Rule worker;
    worker.name = helper;
    worker.params = marker->params;
    worker.line = shape->first->line;
    V2Statement snapshot;
    snapshot.kind = "v2_assign";
    snapshot.target = shape->snapshot;
    snapshot.expr = shape->board;
    snapshot.line = worker.line;
    // Clone the continuation body into the shared worker, substituting its
    // formal by using the same lexical parameter. The old procedure remains
    // available to other callers; ordinary dead-procedure elimination removes
    // it if these were its only calls.
    V2Statement check;
    check.kind = "v2_if";
    check.line = worker.line;
    check.predicate = V2Predicate{
        .kind = "v2_compare", .left = shape->snapshot, .op = "!=", .right = shape->board};
    const auto& reject = shape->checked->predicate->op == "==" ? shape->checked->then_body
                                                               : shape->checked->else_body;
    Names terminal_calls;
    const bool terminal = terminates(reject, p, terminal_calls);
    worker.body = {std::move(snapshot), *shape->unchecked};
    if (terminal) {
      check.predicate->op = "==";
      check.then_body = reject;
      worker.body.push_back(std::move(check));
      worker.body.insert(worker.body.end(), marker->body.begin(), marker->body.end());
    } else {
      check.then_body = marker->body;
      worker.body.push_back(std::move(check));
    }
    // Make all edits using statement identity, not line numbers (macros and
    // generated statements need not have unique source locations).
    auto first_call = *shape->first;
    first_call.name = helper;
    for (auto j = shape->updates.rbegin(); j != shape->updates.rend(); ++j) {
      (*shape->work)[*j + 1].name = helper;
      shape->work->erase(shape->work->begin() + static_cast<std::ptrdiff_t>(*j));
    }
    shape->work->erase(shape->work->begin());
    const auto splice = [&](Block& b, const auto& self) -> bool {
      for (std::size_t i = 0; i < b.size(); ++i) {
        if (&b[i] == shape->checked) {
          b[i - 2] = std::move(first_call);
          if (terminal) {
            Block tail = std::move(*shape->work);
            auto at = b.erase(b.begin() + static_cast<std::ptrdiff_t>(i - 1),
                              b.begin() + static_cast<std::ptrdiff_t>(i + 1));
            b.insert(at, std::make_move_iterator(tail.begin()),
                     std::make_move_iterator(tail.end()));
          } else
            b.erase(b.begin() + static_cast<std::ptrdiff_t>(i - 1));
          return true;
        }
        for (auto* sub : {&b[i].body, &b[i].then_body, &b[i].else_body})
          if (self(*sub, self))
            return true;
      }
      return false;
    };
    (void)splice(p.body, splice);
    p.rules.push_back(std::move(worker));
    return true;
  } catch (const ParseError&) {
    return false;
  } catch (const std::invalid_argument&) {
    return false;
  } catch (const std::out_of_range&) {
    return false;
  }
}
} // namespace mkpro::core
