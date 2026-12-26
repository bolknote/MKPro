#include "finite_display.hpp"

#include "mkpro/core/parser.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace mkpro::core::finite_display {
namespace {

// Bound *work*, never the set of inputs used as a proof. In particular a
// suspended or truncated trace cannot turn into a terminal observation.
constexpr std::size_t kMaxNodes = 512;
constexpr std::size_t kMaxEvents = 8192;
constexpr std::size_t kMaxWork = 500000;
struct Unsupported {};
void need(bool valid) {
  if (!valid) throw Unsupported{};
}

int exact(std::int64_t value) {
  need(value >= -99999999 && value <= 99999999);
  return static_cast<int>(value);
}

int arithmetic(const std::string& op, std::int64_t a, std::int64_t b) {
  if (op == "+") return exact(a + b);
  if (op == "-") return exact(a - b);
  if (op == "*") return exact(a * b);
  throw Unsupported{};
}

using Block = std::vector<V2Statement>;
using Env = std::map<std::string, int>;

struct Instruction {
  const V2Statement* statement;
  std::size_t next;
  std::size_t alternate;
};

struct State {
  Env values;
  std::size_t pc;
};

struct Event {
  int word;
  bool terminal;
  int low;
  int high;
  std::string target;
};

// Specialize a closed integer transducer. No spelling, addresses, rule
// boundaries or ordering of independent assignments enter the relation.
class Explorer {
  const V2Program& program_;
  Observations trace_;
  std::map<std::string, const V2StateField*> fields_;
  std::map<std::string, const V2Rule*> rules_;
  std::map<std::string, Expression> expressions_;
  std::vector<Instruction> graph_;
  std::size_t work_ = 0;
  std::size_t events_ = 0;
  static constexpr std::size_t end = kMaxNodes;

  std::size_t block(const Block& statements, std::size_t next, unsigned depth) {
    need(depth < 32 && ++work_ <= kMaxWork);
    for (auto it = statements.rbegin(); it != statements.rend(); ++it) {
      need(++work_ <= kMaxWork);
      const auto& s = *it;
      if (s.kind == "v2_invoke") {
        need(s.name && s.args.empty() && rules_.contains(*s.name));
        next = block(rules_.at(*s.name)->body, next, depth + 1U);
        continue;
      }
      const auto pc = graph_.size();
      need(pc < kMaxNodes);
      graph_.push_back({&s, next, next});
      if (s.is_if()) {
        const auto yes = block(s.then_body, next, depth + 1U);
        const auto no = block(s.else_body, next, depth + 1U);
        graph_[pc] = {&s, yes, no};
      } else if (s.kind == "v2_while" || s.kind == "v2_logical_while") {
        const auto body = block(s.has_logical_condition() ? s.then_body : s.body, pc, depth + 1U);
        graph_[pc] = {&s, body, next};
      } else {
        need(s.kind == "v2_assign" || s.kind == "v2_update" ||
             s.kind == "v2_show" || s.kind == "v2_stop");
      }
      next = pc;
    }
    return next;
  }

  const Expression& expression(const std::string& text) {
    auto entry = expressions_.find(text);
    if (entry == expressions_.end())
      entry = expressions_.emplace(text, parse_expression(text)).first;
    return entry->second;
  }

  int eval(const Expression& e, const Env& values) {
    need(++work_ <= kMaxWork);
    if (e.kind == "identifier") {
      const auto it = values.find(e.name);
      need(it != values.end());
      return it->second;
    }
    if (e.kind == "number") {
      const auto& token = e.raw.empty() ? e.text : e.raw;
      int value = 0;
      const auto* last = token.data() + token.size();
      const auto parsed = std::from_chars(token.data(), last, value);
      need(parsed.ec == std::errc{} && parsed.ptr == last);
      return exact(value);
    }
    if (e.kind == "unary" && e.op == "-" && e.expr)
      return -eval(*e.expr, values);
    if (e.kind == "binary" && e.left && e.right)
      return arithmetic(e.op, eval(*e.left, values), eval(*e.right, values));
    throw Unsupported{};
  }

  bool condition(const V2Statement& s, const Env& values) {
    if (s.has_logical_condition()) {
      need(s.body.size() == 1);
      return condition(s.body.front(), values) != s.negated;
    }
    if (s.kind == "v2_condition" && s.op) {
      need((*s.op == "&&" || *s.op == "||") && !s.body.empty());
      const bool all = *s.op == "&&";
      for (const auto& part : s.body)
        if (condition(part, values) != all) return (!all) != s.negated;
      return all != s.negated;
    }
    need(s.predicate && s.predicate->kind == "v2_compare" &&
         (s.kind != "v2_condition" || s.body.empty()));
    const auto& p = *s.predicate;
    const int left = eval(expression(p.left), values);
    const int right = eval(expression(p.right), values);
    // Exact integer differences only, never host floating-point comparisons.
    (void)exact(static_cast<std::int64_t>(left) - right);
    if (p.op == "==") return (left == right) != s.negated;
    if (p.op == "!=") return (left != right) != s.negated;
    if (p.op == ">") return (left > right) != s.negated;
    if (p.op == "<") return (left < right) != s.negated;
    if (p.op == ">=") return (left >= right) != s.negated;
    if (p.op == "<=") return (left <= right) != s.negated;
    throw Unsupported{};
  }

  void assign(Env& values, const std::string& name, int value) const {
    const auto found = fields_.find(name);
    need(found != fields_.end());
    const auto& field = *found->second;
    need((!field.min || value >= *field.min) && (!field.max || value <= *field.max));
    values[name] = value;
  }

  int display(const V2Statement& s, const Env& values) {
    need(s.items && !s.items->empty() && s.items->size() <= 4U);
    const int width = static_cast<int>(s.items->size());
    if (!trace_.width) trace_.width = width;
    need(trace_.width == width);
    int word = 0;
    for (const auto& part : *s.items) {
      need(part.kind == "source" && !part.expr && !part.pad && part.width.value_or(1) == 1 &&
           values.contains(part.name));
      const int digit = values.at(part.name);
      need(digit >= 0 && digit <= 9 && (word != 0 || digit != 0));
      word = word * 10 + digit;
    }
    return word;
  }

  Event advance(State& state) {
    while (state.pc != end) {
      need(++work_ <= kMaxWork);
      const auto& ins = graph_.at(state.pc);
      const auto& s = *ins.statement;
      state.pc = ins.next;
      if (s.is_if() || s.kind == "v2_while" || s.kind == "v2_logical_while") {
        if (!condition(s, state.values)) state.pc = ins.alternate;
      } else if (s.kind == "v2_assign" || s.kind == "v2_update") {
        need(s.target && s.expr);
        int rhs = eval(expression(*s.expr), state.values);
        if (s.kind == "v2_update") {
          need(s.op && s.op->size() == 2 && s.op->back() == '=' && state.values.contains(*s.target));
          rhs = arithmetic(s.op->substr(0, 1), state.values.at(*s.target), rhs);
        }
        assign(state.values, *s.target, rhs);
      } else {
        const int word = display(s, state.values);
        if (s.kind == "v2_stop") return {word, true, 0, 0, {}};
        need(state.pc != end);
        const auto& next = graph_.at(state.pc);
        const auto& read = *next.statement;
        need(read.kind == "v2_assign" && read.expr && read.target);
        const auto& input = expression(*read.expr);
        need(input.kind == "call" && input.callee == "entered" && input.args.size() == 2U &&
             input.args[0].kind == "number" && input.args[1].kind == "number");
        const int lo = eval(input.args.front(), state.values);
        const int hi = eval(input.args.back(), state.values);
        need(lo >= 1 && hi >= lo && hi <= trace_.width);
        state.pc = next.next;
        return {word, false, lo, hi, *read.target};
      }
    }
    throw Unsupported{};
  }

  void visit(const State& state, const Event& event, std::size_t depth) {
    if (event.terminal) return;
    // At least one word per distinct stage has to fit in the register file.
    need(depth < 15U);
    if (depth == trace_.stages.size()) trace_.stages.emplace_back();
    for (int input = event.low; input <= event.high; ++input) {
      need(++events_ <= kMaxEvents);
      State child = state;
      assign(child.values, event.target, input);
      const auto out = advance(child);
      trace_.stages[depth].push_back({event.word, input, out.word, out.terminal});
      visit(child, out, depth + 1U);
    }
  }

public:
  explicit Explorer(const V2Program& program) : program_(program) {}

  Observations run() {
    need(!program_.expected_mode && program_.boards.empty() && program_.worlds.empty() &&
         !program_.setup_input_domains.empty() && program_.setup_input_domains.size() <= 4U);
    for (const auto& rule : program_.rules)
      need(rule.params.empty() && rule.name != "entered" && rules_.emplace(rule.name, &rule).second);
    const auto& domain = program_.setup_input_domains.front().values;
    need(domain.size() == 2U && domain.front() >= 0 && domain.front() < domain.back() &&
         domain.back() <= 9);
    trace_.input_digits = domain;
    const auto count = program_.setup_input_domains.size();
    trace_.inputs.resize(count);
    constexpr std::string_view stack = "XYZT";
    Env initial;
    for (const auto& c : program_.consts) {
      const int value = eval(expression(c.expr), initial);
      need(initial.emplace(c.name, value).second);
    }
    for (const auto& field : program_.state) {
      need(!field.bank && !field.domain && !field.count &&
           (field.type == "counter" || field.type == "packed") &&
           !initial.contains(field.name) && fields_.emplace(field.name, &field).second);
      if (field.initial_stack) {
        const auto slot = stack.find(*field.initial_stack);
        need(field.initial_stack->size() == 1U && slot < count && trace_.inputs[slot].name.empty());
        const auto it = std::find_if(program_.setup_input_domains.begin(),
                                     program_.setup_input_domains.end(),
                                     [&](const auto& d) { return d.stack == *field.initial_stack; });
        need(it != program_.setup_input_domains.end() && it->values == domain);
        trace_.inputs[slot] = {field.name, *field.initial_stack, field.min, field.max, domain};
      } else if (field.initial) {
        const auto& e = expression(*field.initial);
        need(e.kind == "number");
        assign(initial, field.name, eval(e, initial));
      }
    }
    const auto entry = block(program_.body, end, 0);
    for (unsigned bits = 0; bits < (1U << count); ++bits) {
      State state{initial, entry};
      Slots slots{};
      for (std::size_t slot = 0; slot < count; ++slot) {
        slots[slot] = domain[(bits >> slot) & 1U];
        assign(state.values, trace_.inputs[slot].name, slots[slot]);
      }
      const auto opening = advance(state);
      trace_.openings.push_back({slots, opening.word});
      visit(state, opening, 0);
    }
    need(!trace_.stages.empty());
    return std::move(trace_);
  }
};

} // namespace

std::optional<Observations> observe(const V2Program& program) {
  try {
    return Explorer(program).run();
  } catch (const Unsupported&) {
    return std::nullopt;
  } catch (const ParseError&) {
    return std::nullopt;
  }
}

} // namespace mkpro::core::finite_display
